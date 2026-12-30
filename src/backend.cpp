#include "backend.h"

#include <algorithm>
#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextFrameFormat>
#include <QTextTable>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include "faparser.h"

namespace {

QString sanitizeFilename(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw)
        out += (c.isLetterOrNumber() || c == '-' || c == '_') ? c : QChar('_');
    return out;
}

// Renders invoice HTML onto a QPrinter at consistent 96-DPI logical coordinates
// scaled cleanly to the printer's native DPI, with bottom-right "1 z 2" page numbering.
void printInvoiceDocument(QPrinter *printer, const QString &html, const QString &language) {
    if (!printer)
        return;
    const bool pl = language.startsWith(QStringLiteral("pl"));

    // Reference 96-DPI paint device guarantees identical layout across Linux/Windows HiDPI & offscreen.
    QImage refDevice(1, 1, QImage::Format_ARGB32);
    refDevice.setDotsPerMeterX(qRound(96.0 / 0.0254));
    refDevice.setDotsPerMeterY(qRound(96.0 / 0.0254));

    QTextDocument doc;
    doc.documentLayout()->setPaintDevice(&refDevice);
    doc.setDocumentMargin(0);
    doc.setHtml(html);

    const QRectF pagePx = printer->pageRect(QPrinter::DevicePixel);
    const double scaleX = printer->logicalDpiX() / 96.0;
    const double scaleY = printer->logicalDpiY() / 96.0;
    const double logicalW = pagePx.width() / scaleX;
    const double logicalH = pagePx.height() / scaleY;
    const double footerH = 22.0;
    const double bodyH = std::max(100.0, logicalH - footerH);

    doc.setPageSize(QSizeF(logicalW, bodyH));

    // Keep compact top-level section tables intact across page boundaries (prevent mid-section splits),
    // and remove any thin divider immediately preceding a section pushed to the top of a new page.
    for (int pass = 0; pass < 10; ++pass) {
        bool adjusted = false;
        const QList<QTextFrame *> frames = doc.rootFrame()->childFrames();
        for (int i = 0; i < frames.size(); ++i) {
            QTextFrame *frame = frames[i];
            const QRectF r = doc.documentLayout()->frameBoundingRect(frame);
            const int topPage = static_cast<int>(r.top() / bodyH);
            const double yOnPage = r.top() - topPage * bodyH;
            // Remove any thin divider line landing at the very top of page 2+.
            if (r.height() <= 16.0 && topPage > 0 && yOnPage < 18.0) {
                QTextCursor c(frame->firstCursorPosition());
                c.movePosition(QTextCursor::PreviousCharacter);
                c.setPosition(frame->lastPosition() + 1, QTextCursor::KeepAnchor);
                c.removeSelectedText();
                adjusted = true;
                break;
            }
            if (r.height() <= 16.0 || r.height() > bodyH * 0.90)
                continue;
            const int botPage = static_cast<int>((r.bottom() - 1.0) / bodyH);
            if (botPage > topPage) {
                QTextFrameFormat fmt = frame->frameFormat();
                if (!(fmt.pageBreakPolicy() & QTextFormat::PageBreak_AlwaysBefore)) {
                    fmt.setPageBreakPolicy(fmt.pageBreakPolicy() | QTextFormat::PageBreak_AlwaysBefore);
                    frame->setFrameFormat(fmt);
                    if (i > 0) {
                        QTextFrame *prev = frames[i - 1];
                        const QRectF prevRect = doc.documentLayout()->frameBoundingRect(prev);
                        if (prevRect.height() <= 16.0) {
                            QTextCursor c(prev->firstCursorPosition());
                            c.movePosition(QTextCursor::PreviousCharacter);
                            c.setPosition(prev->lastPosition() + 1, QTextCursor::KeepAnchor);
                            c.removeSelectedText();
                        }
                    }
                    adjusted = true;
                    break;
                }
            }
        }
        if (!adjusted)
            break;
    }

    const int pages = std::max(1, doc.pageCount());

    QPainter painter(printer);
    if (!painter.isActive())
        return;
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);

    QFont footerFont(QStringLiteral("DejaVu Sans"));
    footerFont.setPixelSize(10);

    for (int page = 0; page < pages; ++page) {
        if (page > 0)
            printer->newPage();

        painter.save();
        painter.scale(scaleX, scaleY);

        painter.save();
        painter.setClipRect(QRectF(0.0, 0.0, logicalW, bodyH));
        painter.translate(0.0, -page * bodyH);
        doc.drawContents(&painter, QRectF(0.0, page * bodyH, logicalW, bodyH));
        painter.restore();

        // Draw "1 z 2" / "1 of 2" page indicator matching official KSeF PDF footer.
        painter.setFont(footerFont);
        painter.setPen(QColor(0x44, 0x44, 0x44));
        const QString pageText = pl ? QStringLiteral("%1 z %2").arg(page + 1).arg(pages)
                                    : QStringLiteral("%1 of %2").arg(page + 1).arg(pages);
        painter.drawText(QRectF(0.0, bodyH + 5.0, logicalW, footerH - 5.0),
                         Qt::AlignRight | Qt::AlignVCenter, pageText);

        painter.restore();
    }
    painter.end();
}

} // namespace

Backend::Backend(const QString &vaultPath, const QString &masterSecret, bool loadDemoIfEmpty, QObject *parent)
    : QObject(parent), m_vault(vaultPath, masterSecret), m_client(this) {
    connect(&m_client, &KsefClient::accountSynced, this,
            [this](const QString &accountId, const QVector<KsefInvoice> &fetched, const QString &) {
        for (KsefAccount &a : m_accounts) {
            if (a.id == accountId) {
                a.lastSync = QDateTime::currentDateTime();
                a.lastError.clear();
                a.status = a.isExpired() ? QStringLiteral("expired")
                         : a.isExpiringSoon() ? QStringLiteral("expiring")
                         : QStringLiteral("connected");
                break;
            }
        }
        // Upsert invoices by KSeF number, preserving local workflow status and already-fetched XML details.
        for (const KsefInvoice &incoming : fetched) {
            bool found = false;
            for (KsefInvoice &existing : m_invoices) {
                if (existing.ksefNumber == incoming.ksefNumber) {
                    const QString savedStatus = existing.status;
                    const QString savedXml = existing.rawXml;
                    const QVector<InvoiceLine> savedLines = existing.lines;
                    const QVector<AdditionalNote> savedNotes = existing.additionalNotes;
                    const QString savedDue = existing.dueDate;
                    const QString savedBank = existing.bankAccount;
                    const QString savedUpoRef = existing.upoReference;
                    const QString savedUpoXml = existing.upoXml;
                    const QString savedBuyer = existing.buyerName;
                    existing = incoming;
                    existing.status = savedStatus;
                    if (existing.rawXml.isEmpty() && !savedXml.isEmpty()) {
                        existing.rawXml = savedXml;
                        existing.lines = savedLines;
                        existing.additionalNotes = savedNotes;
                        if (existing.dueDate.isEmpty()) existing.dueDate = savedDue;
                        if (existing.bankAccount.isEmpty()) existing.bankAccount = savedBank;
                        if (existing.buyerName.isEmpty() && !savedBuyer.isEmpty()) existing.buyerName = savedBuyer;
                    }
                    if (existing.upoReference.isEmpty()) existing.upoReference = savedUpoRef;
                    if (existing.upoXml.isEmpty()) existing.upoXml = savedUpoXml;
                    found = true;
                    break;
                }
            }
            if (!found)
                m_invoices.prepend(incoming);
        }
        if (m_pendingSyncs > 0)
            --m_pendingSyncs;
        if (m_syncTotal > 0)
            ++m_syncCompleted;
        persist();
        ensureValidSelection();
        if (!m_syncQueue.isEmpty()) {
            scheduleNextQueuedSync();
        } else if (m_pendingSyncs == 0) {
            const int count = m_syncTotal > 0 ? m_syncTotal : static_cast<int>(m_accounts.size());
            m_syncTotal = 0;
            m_syncCompleted = 0;
            setEvent(QStringLiteral("sync_done"), QString::number(count));
            fetchSelectedInvoiceXml();
        }
        emit syncingChanged();
        emit stateChanged();
        emit selectionChanged();
    });

    connect(&m_client, &KsefClient::invoiceXmlFetched, this,
            [this](const QString &, const QString &ksefNumber, const QString &rawXml) {
        if (m_fetchingXmlKsef == ksefNumber)
            m_fetchingXmlKsef.clear();
        for (KsefInvoice &inv : m_invoices) {
            if (inv.ksefNumber == ksefNumber) {
                const QString savedStatus = inv.status;
                const QString savedDirection = inv.direction;
                const QString savedAccountId = inv.accountId;
                const QString savedAccountName = inv.accountName;
                const QString savedAccountNip = inv.accountNip;
                const QString savedUpoTs = inv.upoTimestamp;
                const QString savedUpoHash = inv.upoHash.isEmpty() ? Vault::sha256Hex(rawXml.toUtf8()) : inv.upoHash;
                const QString savedUpoRef = inv.upoReference;
                const QString savedUpoXml = inv.upoXml;
                if (FaParser::parseFaXml(rawXml, &inv)) {
                    inv.rawXml = FaParser::prettyPrintXml(rawXml);
                } else {
                    inv.rawXml = rawXml;
                }
                inv.ksefNumber = ksefNumber;
                inv.status = savedStatus;
                inv.direction = savedDirection;
                inv.accountId = savedAccountId;
                inv.accountName = savedAccountName;
                inv.accountNip = savedAccountNip;
                if (inv.upoTimestamp.isEmpty()) inv.upoTimestamp = savedUpoTs;
                if (inv.upoHash.isEmpty()) inv.upoHash = savedUpoHash;
                if (inv.upoReference.isEmpty()) inv.upoReference = savedUpoRef;
                if (inv.upoXml.isEmpty()) inv.upoXml = savedUpoXml;
                break;
            }
        }
        persist();
        clearError();
        emit stateChanged();
        emit selectionChanged();
    });

    connect(&m_client, &KsefClient::invoiceXmlFailed, this,
            [this](const QString &, const QString &ksefNumber, const QString &error) {
        if (m_fetchingXmlKsef == ksefNumber)
            m_fetchingXmlKsef.clear();
        m_lastErrorMessage = ksefNumber + QStringLiteral(": ") + error;
        emit errorChanged();
        emit selectionChanged();
    });

    connect(&m_client, &KsefClient::accountSyncFailed, this,
            [this](const QString &accountId, const QString &error) {
        QString accountName = accountId;
        for (KsefAccount &a : m_accounts) {
            if (a.id == accountId) {
                a.status = QStringLiteral("error");
                a.lastError = error;
                accountName = a.name;
                break;
            }
        }
        if (m_pendingSyncs > 0)
            --m_pendingSyncs;
        if (m_syncTotal > 0)
            ++m_syncCompleted;
        persist();
        m_lastErrorMessage = accountName + QStringLiteral(": ") + error;
        setEvent(QStringLiteral("sync_error"), error);
        if (!m_syncQueue.isEmpty()) {
            scheduleNextQueuedSync();
        } else if (m_pendingSyncs == 0) {
            m_syncTotal = 0;
            m_syncCompleted = 0;
        }
        emit errorChanged();
        emit syncingChanged();
        emit stateChanged();
    });

    connect(&m_client, &KsefClient::rateLimited, this, [this](int waitMs) {
        const QDateTime until = QDateTime::currentDateTimeUtc().addMSecs(waitMs);
        if (!m_rateLimitUntil.isValid() || until > m_rateLimitUntil)
            m_rateLimitUntil = until;
    });

    connect(&m_client, &KsefClient::updateCheckCompleted, this,
            [this](bool available, const QString &latestVersion, const QString &downloadUrl, const QString &error) {
        m_updateChecking = false;
        if (!error.isEmpty()) {
            m_lastErrorMessage = QStringLiteral("Update check failed: ") + error;
            emit errorChanged();
        } else {
            m_updateAvailable = available;
            m_latestVersion = latestVersion;
            m_updateDownloadUrl = downloadUrl;
            setEvent(available ? QStringLiteral("update_available") : QStringLiteral("up_to_date"), latestVersion);
        }
        emit updateChanged();
    });

    connect(&m_client, &KsefClient::authorizedNipsDiscovered, this,
            [this](const QString &environment, const QVector<KsefAccount> &discovered) {
        if (m_pendingSyncs > 0)
            --m_pendingSyncs;
        int added = 0;
        for (const KsefAccount &d : discovered) {
            bool exists = false;
            for (const KsefAccount &existing : m_accounts) {
                if (existing.nip == d.nip && existing.environment == environment) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                KsefAccount acc = d;
                acc.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                acc.expiryDate = m_masterCert.expiryDate.isValid() ? m_masterCert.expiryDate
                                                                   : QDate::currentDate().addYears(2);
                m_accounts.push_back(acc);
                ++added;
            }
        }
        persist();
        clearError();
        setEvent(QStringLiteral("nips_discovered"), QString::number(added));
        emit syncingChanged();
        emit stateChanged();
    });

    connect(&m_client, &KsefClient::discoveryFailed, this, [this](const QString &error) {
        if (m_pendingSyncs > 0)
            --m_pendingSyncs;
        m_lastErrorMessage = error;
        emit errorChanged();
        emit syncingChanged();
    });

    m_vault.load(&m_masterCert, &m_accounts, &m_invoices, &m_onboardingCompleted);
    if (m_accounts.isEmpty() && loadDemoIfEmpty) {
        KsefClient::buildDemoWorkspace(&m_masterCert, &m_accounts, &m_invoices);
        persist();
    }
    ensureValidSelection();
}

QVariantMap Backend::masterCert() const {
    return {
        {"configured", m_masterCert.configured},
        {"label", m_masterCert.label},
        {"ownerNip", m_masterCert.ownerNip},
        {"expiryDate", m_masterCert.expiryDate.isValid() ? m_masterCert.expiryDate.toString(Qt::ISODate) : QString()},
        {"daysUntilExpiry", m_masterCert.daysUntilExpiry()},
        {"expired", m_masterCert.isExpired()},
        {"expiringSoon", m_masterCert.isExpiringSoon()},
        {"fingerprint", m_masterCert.fingerprintSha256},
    };
}

QVariantList Backend::accounts() const {
    QVariantList list;
    list.reserve(m_accounts.size());
    const QString needle = m_accountSearchQuery.trimmed().toLower();
    for (const KsefAccount &a : m_accounts) {
        if (!needle.isEmpty()) {
            const bool match = a.name.toLower().contains(needle) || a.nip.contains(needle);
            if (!match)
                continue;
        }
        int total = 0;
        int unread = 0;
        for (const KsefInvoice &inv : m_invoices) {
            if (inv.accountId == a.id) {
                ++total;
                if (inv.status == QStringLiteral("new"))
                    ++unread;
            }
        }
        list.push_back(QVariantMap{
            {"id", a.id},
            {"name", a.name},
            {"nip", a.nip},
            {"authMode", a.authMode},
            {"environment", a.environment},
            {"expiryDate", a.expiryDate.isValid() ? a.expiryDate.toString(Qt::ISODate) : QString()},
            {"daysUntilExpiry", a.daysUntilExpiry()},
            {"expired", a.isExpired()},
            {"expiringSoon", a.isExpiringSoon()},
            {"status", a.status},
            {"lastSync", a.lastSync.isValid() ? a.lastSync.toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString()},
            {"lastError", a.lastError},
            {"invoiceCount", total},
            {"unreadCount", unread},
        });
    }
    return list;
}

QVariantList Backend::filteredInvoices() const {
    QVector<const KsefInvoice *> matched;
    const QString needle = m_searchQuery.trimmed().toLower();
    for (const KsefInvoice &inv : m_invoices) {
        if (!m_selectedAccountId.isEmpty() && inv.accountId != m_selectedAccountId)
            continue;
        if (m_directionFilter != QStringLiteral("all") && inv.direction != m_directionFilter)
            continue;
        if (m_statusFilter != QStringLiteral("all") && inv.status != m_statusFilter)
            continue;
        if (!needle.isEmpty()) {
            const bool match = inv.invoiceNumber.toLower().contains(needle)
                               || inv.sellerName.toLower().contains(needle)
                               || inv.buyerName.toLower().contains(needle)
                               || inv.accountName.toLower().contains(needle)
                               || inv.ksefNumber.toLower().contains(needle)
                               || inv.sellerNip.contains(needle)
                               || inv.accountNip.contains(needle);
            if (!match)
                continue;
        }
        matched.push_back(&inv);
    }

    // Sort merged invoices newest-first by issue date (then KSeF number for stability).
    std::sort(matched.begin(), matched.end(), [](const KsefInvoice *a, const KsefInvoice *b) {
        if (a->issueDate != b->issueDate)
            return a->issueDate > b->issueDate;
        return a->ksefNumber > b->ksefNumber;
    });

    QVariantList list;
    list.reserve(matched.size());
    for (const KsefInvoice *inv : matched) {
        list.push_back(QVariantMap{
            {"ksefNumber", inv->ksefNumber},
            {"accountId", inv->accountId},
            {"accountName", inv->accountName},
            {"accountNip", inv->accountNip},
            {"invoiceNumber", inv->invoiceNumber},
            {"issueDate", inv->issueDate},
            {"dueDate", inv->dueDate},
            {"sellerName", inv->sellerName},
            {"sellerNip", inv->sellerNip},
            {"buyerName", inv->buyerName},
            {"buyerNip", inv->buyerNip},
            {"netAmount", inv->netAmount},
            {"vatAmount", inv->vatAmount},
            {"grossAmount", inv->grossAmount},
            {"currency", inv->currency},
            {"direction", inv->direction},
            {"status", inv->status},
        });
    }
    return list;
}

QVariantMap Backend::selectedInvoice() const {
    const KsefInvoice *inv = findInvoice(m_selectedKsefNumber);
    if (!inv)
        return {};
    QVariantList lines;
    for (const InvoiceLine &l : inv->lines) {
        lines.push_back(QVariantMap{
            {"number", l.number},
            {"name", l.name},
            {"unit", l.unit},
            {"quantity", l.quantity},
            {"unitNetPrice", l.unitNetPrice},
            {"netAmount", l.netAmount},
            {"vatRate", l.vatRate},
        });
    }
    QVariantList notes;
    QVector<AdditionalNote> resolvedNotes = inv->additionalNotes;
    if (resolvedNotes.isEmpty() && !inv->rawXml.isEmpty()) {
        KsefInvoice tmp;
        if (FaParser::parseFaXml(inv->rawXml, &tmp))
            resolvedNotes = tmp.additionalNotes;
    }
    for (const AdditionalNote &n : resolvedNotes) {
        notes.push_back(QVariantMap{
            {"lineNumber", n.lineNumber},
            {"key", n.key},
            {"value", n.value},
        });
    }
    return {
        {"ksefNumber", inv->ksefNumber},
        {"accountId", inv->accountId},
        {"accountName", inv->accountName},
        {"accountNip", inv->accountNip},
        {"invoiceNumber", inv->invoiceNumber},
        {"issueDate", inv->issueDate},
        {"dueDate", inv->dueDate},
        {"sellerName", inv->sellerName},
        {"sellerNip", inv->sellerNip},
        {"buyerName", inv->buyerName},
        {"buyerNip", inv->buyerNip},
        {"netAmount", inv->netAmount},
        {"vatAmount", inv->vatAmount},
        {"grossAmount", inv->grossAmount},
        {"currency", inv->currency},
        {"bankAccount", inv->bankAccount},
        {"direction", inv->direction},
        {"status", inv->status},
        {"rawXml", inv->rawXml},
        {"upoReference", inv->upoReference},
        {"upoTimestamp", inv->upoTimestamp},
        {"upoHash", inv->upoHash},
        {"upoXml", inv->upoXml},
        {"lines", lines},
        {"additionalNotes", notes},
    };
}

void Backend::setSelectedAccountId(const QString &accountId) {
    if (m_selectedAccountId == accountId)
        return;
    m_selectedAccountId = accountId;
    ensureValidSelection();
    emit stateChanged();
    emit selectionChanged();
    fetchSelectedInvoiceXml();
}

void Backend::setSelectedKsefNumber(const QString &ksefNumber) {
    if (m_selectedKsefNumber == ksefNumber)
        return;
    m_selectedKsefNumber = ksefNumber;
    emit selectionChanged();
    fetchSelectedInvoiceXml();
}

void Backend::fetchSelectedInvoiceXml() {
    const KsefInvoice *inv = findInvoice(m_selectedKsefNumber);
    if (!inv || !inv->rawXml.isEmpty() || m_fetchingXmlKsef == inv->ksefNumber)
        return;
    for (const KsefAccount &a : m_accounts) {
        if (a.id == inv->accountId) {
            if (a.environment == QStringLiteral("demo"))
                return;
            m_fetchingXmlKsef = inv->ksefNumber;
            emit selectionChanged();
            const QString secret = (a.authMode == QStringLiteral("master_cert"))
                                       ? m_vault.decryptSecret(m_masterCert.encryptedKeyPem)
                                       : m_vault.decryptSecret(a.encryptedToken);
            const QString keyPass = (a.authMode == QStringLiteral("master_cert"))
                                        ? m_vault.decryptSecret(m_masterCert.encryptedKeyPassphrase)
                                        : QString();
            m_client.fetchInvoiceXml(a, m_masterCert, secret, keyPass, inv->ksefNumber);
            return;
        }
    }
}

void Backend::setSearchQuery(const QString &query) {
    if (m_searchQuery == query)
        return;
    m_searchQuery = query;
    ensureValidSelection();
    emit stateChanged();
    emit selectionChanged();
}

void Backend::setAccountSearchQuery(const QString &query) {
    if (m_accountSearchQuery == query)
        return;
    m_accountSearchQuery = query;
    emit stateChanged();
}

void Backend::setDirectionFilter(const QString &direction) {
    if (m_directionFilter == direction)
        return;
    m_directionFilter = direction;
    ensureValidSelection();
    emit stateChanged();
    emit selectionChanged();
}

void Backend::setStatusFilter(const QString &status) {
    if (m_statusFilter == status)
        return;
    m_statusFilter = status;
    ensureValidSelection();
    emit stateChanged();
    emit selectionChanged();
}

int Backend::expiringCount() const {
    int count = 0;
    if (m_masterCert.configured && (m_masterCert.isExpired() || m_masterCert.isExpiringSoon()))
        ++count;
    for (const KsefAccount &a : m_accounts) {
        if (a.isExpired() || a.isExpiringSoon())
            ++count;
    }
    return count;
}

int Backend::unreadInvoices() const {
    int count = 0;
    for (const KsefInvoice &inv : m_invoices) {
        if (inv.status == QStringLiteral("new"))
            ++count;
    }
    return count;
}

double Backend::unpaidGrossTotal() const {
    double sum = 0.0;
    for (const KsefInvoice &inv : m_invoices) {
        if (inv.direction == QStringLiteral("cost") && inv.status != QStringLiteral("paid"))
            sum += inv.grossAmount;
    }
    return sum;
}

bool Backend::validateNip(const QString &nip) const {
    return Vault::validateNip(nip);
}

QString Backend::addAccount(const QString &name, const QString &nip, const QString &authMode,
                            const QString &environment, const QString &ksefToken,
                            const QString &expiryIso) {
    const QString trimmedName = name.trimmed();
    const QString cleanNip = Vault::normalizeNip(nip);
    if (trimmedName.isEmpty()) {
        m_lastErrorMessage = QStringLiteral("Property / Entity name is required");
        emit errorChanged();
        return {};
    }
    if (!Vault::validateNip(cleanNip)) {
        m_lastErrorMessage = QStringLiteral("Invalid Polish NIP checksum: ") + nip;
        emit errorChanged();
        return {};
    }
    clearError();

    KsefAccount acc;
    acc.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    acc.name = trimmedName;
    acc.nip = cleanNip;
    acc.authMode = (authMode == QStringLiteral("ksef_token")) ? QStringLiteral("ksef_token")
                                                              : QStringLiteral("master_cert");
#if KSEF_ENABLE_TEST_SERVER
    acc.environment = (environment == QStringLiteral("test") || environment == QStringLiteral("prod"))
                          ? environment
                          : QStringLiteral("demo");
#else
    acc.environment = (environment == QStringLiteral("demo")) ? QStringLiteral("demo") : QStringLiteral("prod");
#endif
    if (acc.authMode == QStringLiteral("ksef_token") && !ksefToken.trimmed().isEmpty())
        acc.encryptedToken = m_vault.encryptSecret(ksefToken.trimmed());

    acc.expiryDate = QDate::fromString(expiryIso, Qt::ISODate);
    if (!acc.expiryDate.isValid()) {
        acc.expiryDate = (acc.authMode == QStringLiteral("master_cert") && m_masterCert.expiryDate.isValid())
                             ? m_masterCert.expiryDate
                             : QDate::currentDate().addDays(90);
    }
    acc.status = acc.isExpired() ? QStringLiteral("expired")
               : acc.isExpiringSoon() ? QStringLiteral("expiring")
               : QStringLiteral("idle");

    m_accounts.push_back(acc);
    persist();
    setEvent(QStringLiteral("account_added"), acc.name);
    emit stateChanged();
    return acc.id;
}

bool Backend::renameAccount(const QString &accountId, const QString &newName) {
    const QString trimmed = newName.trimmed();
    if (trimmed.isEmpty()) {
        m_lastErrorMessage = QStringLiteral("Property / Entity name is required");
        emit errorChanged();
        return false;
    }
    bool updated = false;
    for (KsefAccount &a : m_accounts) {
        if (a.id == accountId) {
            a.name = trimmed;
            updated = true;
            break;
        }
    }
    if (!updated)
        return false;

    for (KsefInvoice &inv : m_invoices) {
        if (inv.accountId == accountId)
            inv.accountName = trimmed;
    }
    clearError();
    persist();
    setEvent(QStringLiteral("account_renamed"), trimmed);
    emit stateChanged();
    emit selectionChanged();
    return true;
}

bool Backend::removeAccount(const QString &accountId) {
    bool removed = false;
    for (int i = 0; i < m_accounts.size(); ++i) {
        if (m_accounts[i].id == accountId) {
            m_accounts.removeAt(i);
            removed = true;
            break;
        }
    }
    if (!removed)
        return false;

    m_invoices.removeIf([&](const KsefInvoice &inv) { return inv.accountId == accountId; });
    if (m_selectedAccountId == accountId)
        m_selectedAccountId.clear();
    persist();
    ensureValidSelection();
    emit stateChanged();
    emit selectionChanged();
    return true;
}

bool Backend::configureMasterCert(const QString &label, const QString &ownerNip,
                                  const QString &certPemOrPath, const QString &privateKeyPemOrPath,
                                  const QString &keyPassphrase, const QString &expiryIso) {
    const QString cleanNip = Vault::normalizeNip(ownerNip);
    if (label.trimmed().isEmpty()) {
        m_lastErrorMessage = QStringLiteral("Certificate label is required");
        emit errorChanged();
        return false;
    }
    if (!Vault::validateNip(cleanNip)) {
        m_lastErrorMessage = QStringLiteral("Invalid property manager NIP checksum: ") + ownerNip;
        emit errorChanged();
        return false;
    }

    auto resolvePemOrFile = [](const QString &input) -> QString {
        QString trimmed = input.trimmed();
        if (trimmed.isEmpty() || trimmed.contains(QStringLiteral("-----BEGIN")))
            return trimmed;
        if (trimmed.startsWith(QStringLiteral("file://")))
            trimmed = QUrl(trimmed).toLocalFile();
        if ((trimmed.startsWith('"') && trimmed.endsWith('"'))
            || (trimmed.startsWith('\'') && trimmed.endsWith('\''))) {
            trimmed = trimmed.mid(1, trimmed.size() - 2);
        }
        QFile f(trimmed);
        if (f.exists() && f.open(QIODevice::ReadOnly))
            return QString::fromUtf8(f.readAll()).trimmed();
        return trimmed;
    };

    const QString certPem = resolvePemOrFile(certPemOrPath);
    const QString privateKeyPem = resolvePemOrFile(privateKeyPemOrPath);

    QString verifiedFingerprint;
    QDate verifiedExpiry;
    if (!certPem.isEmpty() || !privateKeyPem.isEmpty()) {
        QString verifyErr;
        if (!Vault::verifyCertificateAndKey(certPem.toUtf8(), privateKeyPem.toUtf8(),
                                            keyPassphrase, &verifiedFingerprint, &verifiedExpiry, &verifyErr)) {
            m_lastErrorMessage = verifyErr;
            emit errorChanged();
            return false;
        }
    }

    clearError();
    m_masterCert.configured = true;
    m_masterCert.label = label.trimmed();
    m_masterCert.ownerNip = cleanNip;
    m_masterCert.certPem = certPem;
    if (!privateKeyPem.isEmpty())
        m_masterCert.encryptedKeyPem = m_vault.encryptSecret(privateKeyPem);
    if (!keyPassphrase.isEmpty())
        m_masterCert.encryptedKeyPassphrase = m_vault.encryptSecret(keyPassphrase);
    else if (!privateKeyPem.isEmpty())
        m_masterCert.encryptedKeyPassphrase.clear();

    m_masterCert.expiryDate = QDate::fromString(expiryIso, Qt::ISODate);
    if (!m_masterCert.expiryDate.isValid())
        m_masterCert.expiryDate = verifiedExpiry.isValid() ? verifiedExpiry : QDate::currentDate().addYears(2);
    m_masterCert.fingerprintSha256 = !verifiedFingerprint.isEmpty()
                                         ? verifiedFingerprint
                                         : Vault::sha256Hex((m_masterCert.certPem.isEmpty() ? cleanNip : m_masterCert.certPem).toUtf8())
                                               .left(32).toUpper();

    persist();
    setEvent(QStringLiteral("cert_saved"), m_masterCert.label);
    emit stateChanged();
    return true;
}

void Backend::clearError() {
    if (m_lastErrorMessage.isEmpty())
        return;
    m_lastErrorMessage.clear();
    emit errorChanged();
}

void Backend::checkForUpdates() {
    if (m_updateChecking)
        return;
    m_updateChecking = true;
    emit updateChanged();
    const QString ver = QCoreApplication::applicationVersion().isEmpty()
                            ? QStringLiteral("0.1.0-beta.2")
                            : QCoreApplication::applicationVersion();
    m_client.checkForUpdates(ver);
}

void Backend::openUpdateDownload() {
    const QString target = m_updateDownloadUrl.isEmpty()
                               ? QStringLiteral("https://github.com/Michal1Bogucki/stacja-ksef/releases")
                               : m_updateDownloadUrl;
    QDesktopServices::openUrl(QUrl(target));
}

void Backend::discoverNipsFromKsef(const QString &environment) {
    ++m_pendingSyncs;
    emit syncingChanged();
    const QString keyPem = m_vault.decryptSecret(m_masterCert.encryptedKeyPem);
    const QString keyPass = m_vault.decryptSecret(m_masterCert.encryptedKeyPassphrase);
    m_client.discoverAuthorizedNips(environment, m_masterCert, keyPem, keyPass);
}

void Backend::syncAllAccounts() {
    if (m_accounts.isEmpty() || syncing())
        return;
    m_syncQueue.clear();
    for (const KsefAccount &a : m_accounts)
        m_syncQueue.push_back(a.id);
    m_syncTotal = static_cast<int>(m_syncQueue.size());
    m_syncCompleted = 0;
    m_syncSchedulePending = false;
    emit syncingChanged();
    startNextQueuedSync();
}

void Backend::scheduleNextQueuedSync() {
    static constexpr int kMaxConcurrentSyncs = 4;
    static constexpr int kSyncStaggerMs = 150;

    if (m_syncQueue.isEmpty() || m_pendingSyncs >= kMaxConcurrentSyncs || m_syncSchedulePending)
        return;

    int delayMs = kSyncStaggerMs;
    const QString &nextId = m_syncQueue.first();
    for (const KsefAccount &a : m_accounts) {
        if (a.id == nextId) {
            if (a.environment == QStringLiteral("demo"))
                delayMs = 0;
            break;
        }
    }

    if (delayMs > 0 && m_rateLimitUntil.isValid()) {
        const qint64 remaining = QDateTime::currentDateTimeUtc().msecsTo(m_rateLimitUntil);
        if (remaining > delayMs)
            delayMs = static_cast<int>(remaining) + 100;
    }

    m_syncSchedulePending = true;
    QTimer::singleShot(delayMs, this, [this] {
        m_syncSchedulePending = false;
        startNextQueuedSync();
    });
}

void Backend::startNextQueuedSync() {
    static constexpr int kMaxConcurrentSyncs = 4;

    if (m_syncQueue.isEmpty() || m_pendingSyncs >= kMaxConcurrentSyncs)
        return;

    if (m_rateLimitUntil.isValid()) {
        const qint64 remaining = QDateTime::currentDateTimeUtc().msecsTo(m_rateLimitUntil);
        if (remaining > 0) {
            scheduleNextQueuedSync();
            return;
        }
    }

    const QString nextId = m_syncQueue.takeFirst();
    syncAccount(nextId);

    if (!m_syncQueue.isEmpty() && m_pendingSyncs < kMaxConcurrentSyncs)
        scheduleNextQueuedSync();
}

void Backend::syncAccount(const QString &accountId) {
    for (KsefAccount &a : m_accounts) {
        if (a.id == accountId) {
            a.status = QStringLiteral("syncing");
            ++m_pendingSyncs;
            emit syncingChanged();
            emit stateChanged();
            const QString secret = (a.authMode == QStringLiteral("master_cert"))
                                       ? m_vault.decryptSecret(m_masterCert.encryptedKeyPem)
                                       : m_vault.decryptSecret(a.encryptedToken);
            const QString keyPass = (a.authMode == QStringLiteral("master_cert"))
                                        ? m_vault.decryptSecret(m_masterCert.encryptedKeyPassphrase)
                                        : QString();
            m_client.syncAccount(a, m_masterCert, secret, keyPass);
            return;
        }
    }
}

void Backend::setInvoiceStatus(const QString &ksefNumber, const QString &status) {
    if (status != QStringLiteral("new") && status != QStringLiteral("approved") && status != QStringLiteral("paid"))
        return;
    for (KsefInvoice &inv : m_invoices) {
        if (inv.ksefNumber == ksefNumber) {
            inv.status = status;
            persist();
            emit stateChanged();
            emit selectionChanged();
            return;
        }
    }
}

QString Backend::exportInvoiceHtml(const QString &ksefNumber, const QString &language, const QString &directory) {
    const KsefInvoice *inv = findInvoice(ksefNumber);
    if (!inv)
        return {};
    const QString html = FaParser::renderInvoiceHtml(*inv, language);
    const QString file = sanitizeFilename(inv->invoiceNumber) + QStringLiteral(".html");
    const QString saved = writeExportFile(directory, file, html.toUtf8());
    if (!saved.isEmpty())
        setEvent(QStringLiteral("exported"), saved);
    return saved;
}

QString Backend::exportInvoicePdf(const QString &ksefNumber, const QString &language,
                                  const QString &targetFileOrDir) {
    const KsefInvoice *inv = findInvoice(ksefNumber);
    if (!inv)
        return {};

    QString outPath = targetFileOrDir.trimmed();
    if (outPath.startsWith(QStringLiteral("file://")))
        outPath = QUrl(outPath).toLocalFile();

    const QString defaultFile = sanitizeFilename(inv->invoiceNumber) + QStringLiteral(".pdf");
    if (outPath.isEmpty()) {
        QString dl = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (dl.isEmpty())
            dl = QDir::homePath();
        QDir().mkpath(dl);
        outPath = dl + QStringLiteral("/") + defaultFile;
    } else if (QFileInfo(outPath).isDir() || !outPath.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
        QDir().mkpath(outPath);
        outPath = outPath + QStringLiteral("/") + defaultFile;
    } else {
        QDir().mkpath(QFileInfo(outPath).absolutePath());
    }

    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(outPath);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setPageOrientation(QPageLayout::Portrait);
    printer.setPageMargins(QMarginsF(12, 12, 12, 10), QPageLayout::Millimeter);

    printInvoiceDocument(&printer, FaParser::renderInvoicePrintHtml(*inv, language), language);

    if (!QFileInfo::exists(outPath) || QFileInfo(outPath).size() == 0) {
        m_lastErrorMessage = QStringLiteral("Failed to write PDF file: ") + outPath;
        emit errorChanged();
        return {};
    }

    clearError();
    setEvent(QStringLiteral("exported"), outPath);
    return outPath;
}

bool Backend::printInvoice(const QString &ksefNumber, const QString &language) {
    const KsefInvoice *inv = findInvoice(ksefNumber);
    if (!inv)
        return false;

    QPrinter printer(QPrinter::HighResolution);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setPageOrientation(QPageLayout::Portrait);
    printer.setPageMargins(QMarginsF(12, 12, 12, 10), QPageLayout::Millimeter);
    printer.setDocName(inv->invoiceNumber);

    QPrintDialog dialog(&printer);
    dialog.setWindowTitle(inv->invoiceNumber);
    if (dialog.exec() != QDialog::Accepted)
        return false;

    printInvoiceDocument(&printer, FaParser::renderInvoicePrintHtml(*inv, language), language);
    clearError();
    setEvent(QStringLiteral("printed"), inv->invoiceNumber);
    return true;
}

QString Backend::exportInvoiceXml(const QString &ksefNumber, const QString &directory) {
    const KsefInvoice *inv = findInvoice(ksefNumber);
    if (!inv || inv->rawXml.isEmpty())
        return {};
    const QString file = sanitizeFilename(inv->ksefNumber) + QStringLiteral(".xml");
    const QString saved = writeExportFile(directory, file, inv->rawXml.toUtf8());
    if (!saved.isEmpty())
        setEvent(QStringLiteral("exported"), saved);
    return saved;
}

QString Backend::exportUpoXml(const QString &ksefNumber, const QString &directory) {
    const KsefInvoice *inv = findInvoice(ksefNumber);
    if (!inv || inv->upoXml.isEmpty())
        return {};
    const QString file = sanitizeFilename(inv->ksefNumber) + QStringLiteral("_UPO.xml");
    const QString saved = writeExportFile(directory, file, inv->upoXml.toUtf8());
    if (!saved.isEmpty())
        setEvent(QStringLiteral("exported"), saved);
    return saved;
}

void Backend::loadDemoWorkspace() {
    m_selectedAccountId.clear();
    m_searchQuery.clear();
    m_directionFilter = QStringLiteral("all");
    m_statusFilter = QStringLiteral("all");
    KsefClient::buildDemoWorkspace(&m_masterCert, &m_accounts, &m_invoices);
    persist();
    ensureValidSelection();
    setEvent(QStringLiteral("demo_loaded"));
    emit stateChanged();
    emit selectionChanged();
}

void Backend::startFreshWorkspace() {
    m_masterCert = MasterCertificate{};
    m_accounts.clear();
    m_invoices.clear();
    m_selectedAccountId.clear();
    m_selectedKsefNumber.clear();
    m_searchQuery.clear();
    m_directionFilter = QStringLiteral("all");
    m_statusFilter = QStringLiteral("all");
    persist();
    emit stateChanged();
    emit selectionChanged();
}

void Backend::completeOnboarding() {
    if (m_onboardingCompleted)
        return;
    m_onboardingCompleted = true;
    persist();
    emit onboardingChanged();
}

void Backend::persist() {
    m_vault.save(m_masterCert, m_accounts, m_invoices, m_onboardingCompleted);
}

void Backend::ensureValidSelection() {
    const QVariantList visible = filteredInvoices();
    for (const QVariant &v : visible) {
        if (v.toMap().value("ksefNumber").toString() == m_selectedKsefNumber)
            return;
    }
    m_selectedKsefNumber = visible.isEmpty() ? QString() : visible.first().toMap().value("ksefNumber").toString();
}

void Backend::setEvent(const QString &code, const QString &arg) {
    m_lastEventCode = code;
    m_lastEventArg = arg;
    emit eventChanged();
}

QString Backend::writeExportFile(const QString &directory, const QString &filename, const QByteArray &data) {
    QString targetDir = directory;
    if (targetDir.isEmpty()) {
        targetDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (targetDir.isEmpty())
            targetDir = QDir::homePath();
    }
    QDir().mkpath(targetDir);
    const QString fullPath = targetDir + QStringLiteral("/") + filename;
    QSaveFile file(fullPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        return {};
    return fullPath;
}

const KsefInvoice *Backend::findInvoice(const QString &ksefNumber) const {
    for (const KsefInvoice &inv : m_invoices) {
        if (inv.ksefNumber == ksefNumber)
            return &inv;
    }
    return nullptr;
}
