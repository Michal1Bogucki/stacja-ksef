#include "ksefclient.h"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTimer>

#include "faparser.h"

namespace {

bool parseGrantedNips(const QByteArray &body, QHash<QString, QString> *foundByNip) {
    if (!foundByNip)
        return false;
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const QJsonArray arr = root.contains("permissions") ? root.value("permissions").toArray()
                                                        : root.value("grants").toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        const QString status = o.value("permissionState").toString(o.value("status").toString());
        if (!status.isEmpty() && status.compare(QStringLiteral("Active"), Qt::CaseInsensitive) != 0)
            continue;
        const QString permType = o.value("permissionScope").toString(o.value("permissionType").toString());
        if (!permType.isEmpty()
            && !permType.contains(QStringLiteral("InvoiceRead"), Qt::CaseInsensitive)
            && !permType.contains(QStringLiteral("InvoiceWrite"), Qt::CaseInsensitive)
            && !permType.contains(QStringLiteral("CredentialsManage"), Qt::CaseInsensitive)
            && !permType.contains(QStringLiteral("Owner"), Qt::CaseInsensitive)
            && !permType.contains(QStringLiteral("SubunitManage"), Qt::CaseInsensitive)) {
            continue;
        }
        QString nip;
        for (const char *field : {"contextIdentifier", "targetIdentifier", "entityIdentifier", "authorIdentifier"}) {
            const QJsonObject idObj = o.value(QLatin1String(field)).toObject();
            const QString idType = idObj.value("type").toString();
            const QString val = idObj.value("value").toString();
            if (!val.isEmpty() && (idType.isEmpty() || idType.compare(QStringLiteral("Nip"), Qt::CaseInsensitive) == 0)) {
                const QString candidate = Vault::normalizeNip(val);
                if (Vault::validateNip(candidate)) {
                    nip = candidate;
                    break;
                }
            }
        }
        if (nip.isEmpty())
            continue;
        QString desc = o.value("description").toString().trimmed();
        if (desc.isEmpty())
            desc = QStringLiteral("Podmiot NIP ") + nip;
        if (!foundByNip->contains(nip))
            foundByNip->insert(nip, desc);
    }
    return root.value("hasMore").toBool(false);
}

int retryAfterMs(QNetworkReply *reply, int attempt) {
    const int jitter = static_cast<int>(QRandomGenerator::global()->bounded(150, 450));
    const QByteArray hdr = reply->rawHeader("Retry-After").trimmed();
    bool ok = false;
    const int secs = hdr.toInt(&ok);
    if (ok && secs > 0)
        return std::min(secs, 60) * 1000 + jitter;
    return std::min(2000 * (1 << attempt), 24000) + jitter;
}

QString extractKsefError(QNetworkReply *reply) {
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray raw = reply->readAll().trimmed();
    QString detail;
    if (!raw.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            const QString title = obj.value("title").toString();
            const QString msg = obj.value("detail").toString();
            if (!title.isEmpty() || !msg.isEmpty())
                detail = title + (!title.isEmpty() && !msg.isEmpty() ? QStringLiteral(": ") : QString()) + msg;
            if (detail.isEmpty()) {
                const QJsonArray list = obj.value("exception").toObject().value("exceptionDetailList").toArray();
                if (!list.isEmpty())
                    detail = list.first().toObject().value("exceptionDescription").toString();
            }
        }
        if (detail.isEmpty())
            detail = QString::fromUtf8(raw.left(280));
    }
    QString prefix = httpStatus > 0 ? QStringLiteral("HTTP %1 — ").arg(httpStatus) : QString();
    return prefix + (detail.isEmpty() ? reply->errorString() : detail);
}

QString makeSampleFaXml(const QString &sellerName, const QString &sellerNip,
                        const QString &buyerName, const QString &buyerNip,
                        const QString &invoiceNo, const QString &issueDate, const QString &dueDate,
                        const QString &bankAccount, const QString &itemName, const QString &unit,
                        double qty, double unitNet, const QString &vatRate) {
    const double net = qty * unitNet;
    const double vatPct = vatRate.toDouble() / 100.0;
    const double vat = net * vatPct;
    const double gross = net + vat;
    return QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Faktura xmlns=\"http://crd.gov.pl/wzor/2023/06/29/12648/\">\n"
        "  <Naglowek>\n"
        "    <KodFormularza kodSystemowy=\"FA (2)\" wersjaSchemy=\"1-0E\">FA</KodFormularza>\n"
        "    <WariantFormularza>2</WariantFormularza>\n"
        "    <DataWytworzeniaFa>%1T09:15:00Z</DataWytworzeniaFa>\n"
        "    <SystemInfo>KSeF Station Demo</SystemInfo>\n"
        "  </Naglowek>\n"
        "  <Podmiot1>\n"
        "    <DaneIdentyfikacyjne><NIP>%2</NIP><Nazwa>%3</Nazwa></DaneIdentyfikacyjne>\n"
        "  </Podmiot1>\n"
        "  <Podmiot2>\n"
        "    <DaneIdentyfikacyjne><NIP>%4</NIP><Nazwa>%5</Nazwa></DaneIdentyfikacyjne>\n"
        "  </Podmiot2>\n"
        "  <Fa>\n"
        "    <KodWaluty>PLN</KodWaluty>\n"
        "    <P_1>%1</P_1>\n"
        "    <P_2>%6</P_2>\n"
        "    <P_13_1>%7</P_13_1>\n"
        "    <P_14_1>%8</P_14_1>\n"
        "    <P_15>%9</P_15>\n"
        "    <FaWiersz>\n"
        "      <NrWierszaFa>1</NrWierszaFa>\n"
        "      <P_7>%10</P_7>\n"
        "      <P_8A>%11</P_8A>\n"
        "      <P_8B>%12</P_8B>\n"
        "      <P_9A>%13</P_9A>\n"
        "      <P_11>%7</P_11>\n"
        "      <P_12>%14</P_12>\n"
        "    </FaWiersz>\n"
        "    <Platnosc>\n"
        "      <TerminPlatnosci><Termin>%15</Termin></TerminPlatnosci>\n"
        "      <RachunekBankowy><NrRB>%16</NrRB></RachunekBankowy>\n"
        "    </Platnosc>\n"
        "  </Fa>\n"
        "</Faktura>\n")
        .arg(issueDate, sellerNip, sellerName.toHtmlEscaped(), buyerNip, buyerName.toHtmlEscaped(),
             invoiceNo.toHtmlEscaped(),
             QString::number(net, 'f', 2), QString::number(vat, 'f', 2), QString::number(gross, 'f', 2),
             itemName.toHtmlEscaped(), unit.toHtmlEscaped(),
             QString::number(qty, 'f', 2), QString::number(unitNet, 'f', 2), vatRate,
             dueDate, bankAccount);
}

QString makeSampleUpoXml(const QString &ksefNumber, const QString &sessionRef,
                         const QString &timestamp, const QString &hashHex) {
    return QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Potwierdzenie xmlns=\"http://ksef.mf.gov.pl/schema/gtw/svc/online/types/2021/10/01/0001\">\n"
        "  <NazwaPodmiotuPrzyjmujacego>Ministerstwo Finansów - Krajowy System e-Faktur</NazwaPodmiotuPrzyjmujacego>\n"
        "  <NumerReferencyjnySesji>%1</NumerReferencyjnySesji>\n"
        "  <Dokument>\n"
        "    <NumerKSeFDokumentu>%2</NumerKSeFDokumentu>\n"
        "    <DataPrzeslaniaDokumentu>%3</DataPrzeslaniaDokumentu>\n"
        "    <SkrotDokumentu>%4</SkrotDokumentu>\n"
        "  </Dokument>\n"
        "</Potwierdzenie>\n")
        .arg(sessionRef, ksefNumber, timestamp, hashHex);
}

KsefInvoice makeDemoInvoice(const KsefAccount &acc, const QString &ksefNum, const QString &invoiceNo,
                            const QString &sellerName, const QString &sellerNip,
                            const QString &issueDate, const QString &dueDate, const QString &bankAccount,
                            const QString &itemName, const QString &unit, double qty, double unitNet,
                            const QString &vatRate, const QString &direction, const QString &status) {
    const QString buyerName = (direction == QStringLiteral("cost")) ? acc.name : sellerName;
    const QString buyerNip = (direction == QStringLiteral("cost")) ? acc.nip : sellerNip;
    const QString actualSellerName = (direction == QStringLiteral("cost")) ? sellerName : acc.name;
    const QString actualSellerNip = (direction == QStringLiteral("cost")) ? sellerNip : acc.nip;

    const QString faXml = makeSampleFaXml(actualSellerName, actualSellerNip, buyerName, buyerNip,
                                          invoiceNo, issueDate, dueDate, bankAccount,
                                          itemName, unit, qty, unitNet, vatRate);
    KsefInvoice inv;
    inv.ksefNumber = ksefNum;
    inv.accountId = acc.id;
    inv.accountName = acc.name;
    inv.accountNip = acc.nip;
    inv.direction = direction;
    inv.status = status;
    FaParser::parseFaXml(faXml, &inv);

    const QString hashHex = Vault::sha256Hex(faXml.toUtf8());
    const QString sessionRef = QStringLiteral("20261229-SE-") + hashHex.left(12).toUpper();
    const QString upoXml = makeSampleUpoXml(ksefNum, sessionRef, issueDate + QStringLiteral("T09:16:12Z"), hashHex);
    FaParser::parseUpoXml(upoXml, &inv);
    return inv;
}

} // namespace

KsefClient::KsefClient(QObject *parent) : QObject(parent) {}

QString KsefClient::baseUrlForEnvironment(const QString &environment) {
    if (environment == QStringLiteral("prod"))
        return QStringLiteral("https://api.ksef.mf.gov.pl/v2");
#if KSEF_ENABLE_TEST_SERVER
    if (environment == QStringLiteral("test"))
        return QStringLiteral("https://api-test.ksef.mf.gov.pl/v2");
#endif
    return {};
}

void KsefClient::buildDemoWorkspace(MasterCertificate *cert, QVector<KsefAccount> *accounts,
                                    QVector<KsefInvoice> *invoices) {
    const QDate today = QDate::currentDate();
    if (cert) {
        cert->configured = true;
        cert->label = QStringLiteral("Zarządca Nieruchomości DomPlus Sp. z o.o. (Typ 1)");
        cert->ownerNip = QStringLiteral("5213017228");
        cert->expiryDate = today.addDays(412);
        cert->fingerprintSha256 = QStringLiteral("A8:4C:91:F0:33:E2:77:B1:19:0D:C4:55:2E:8F:10:6A");
    }

    QVector<KsefAccount> demoAccounts = {
        {QStringLiteral("wm-sloneczna"), QStringLiteral("WM ul. Słoneczna 12, Warszawa"),
         QStringLiteral("5261040828"), QStringLiteral("master_cert"), QStringLiteral("demo"),
         {}, today.addDays(412), QStringLiteral("connected"), QDateTime::currentDateTime().addSecs(-900), {}},
        {QStringLiteral("wm-parkowa"), QStringLiteral("WM Parkowa 4/6, Kraków"),
         QStringLiteral("6762484560"), QStringLiteral("master_cert"), QStringLiteral("demo"),
         {}, today.addDays(412), QStringLiteral("connected"), QDateTime::currentDateTime().addSecs(-900), {}},
        {QStringLiteral("wm-nadbrzezna"), QStringLiteral("WM Nadbrzeżna 18, Gdańsk"),
         QStringLiteral("5833162278"), QStringLiteral("ksef_token"), QStringLiteral("demo"),
         QStringLiteral("demo-token-nadbrzezna"), today.addDays(11), QStringLiteral("expiring"),
         QDateTime::currentDateTime().addSecs(-3600), {}},
        {QStringLiteral("wm-zielone"), QStringLiteral("WM Zielone Wzgórze 7, Wrocław"),
         QStringLiteral("8971789626"), QStringLiteral("master_cert"), QStringLiteral("demo"),
         {}, today.addDays(412), QStringLiteral("connected"), QDateTime::currentDateTime().addSecs(-1200), {}},
        {QStringLiteral("wm-lipowa"), QStringLiteral("WM Lipowa 22, Poznań"),
         QStringLiteral("7792451206"), QStringLiteral("ksef_token"), QStringLiteral("demo"),
         QStringLiteral("demo-token-lipowa"), today.addDays(185), QStringLiteral("connected"),
         QDateTime::currentDateTime().addSecs(-1800), {}},
    };

    QVector<KsefInvoice> demoInvoices = {
        makeDemoInvoice(demoAccounts[0], QStringLiteral("5261040828-20261228-9A1B2C-01"),
                        QStringLiteral("FV/2026/12/4821"), QStringLiteral("Veolia Energia Warszawa S.A."),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-28"), QStringLiteral("2027-01-11"),
                        QStringLiteral("PL61109010140000071219812874"),
                        QStringLiteral("Dostawa ciepła sieciowego - grudzień 2026"), QStringLiteral("GJ"),
                        42.5, 118.40, QStringLiteral("23"), QStringLiteral("cost"), QStringLiteral("new")),
        makeDemoInvoice(demoAccounts[0], QStringLiteral("5261040828-20261222-7C4E11-02"),
                        QStringLiteral("FV/2026/12/1190"), QStringLiteral("MPWiK m.st. Warszawy S.A."),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-22"), QStringLiteral("2027-01-05"),
                        QStringLiteral("PL18102010260000140202658911"),
                        QStringLiteral("Dostawa wody i odprowadzanie ścieków"), QStringLiteral("m3"),
                        310.0, 11.95, QStringLiteral("8"), QStringLiteral("cost"), QStringLiteral("approved")),
        makeDemoInvoice(demoAccounts[1], QStringLiteral("6762484560-20261227-3F8A90-01"),
                        QStringLiteral("TAURON/12/2026/8831"), QStringLiteral("TAURON Sprzedaż Sp. z o.o."),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-27"), QStringLiteral("2027-01-10"),
                        QStringLiteral("PL82124062921111001050123456"),
                        QStringLiteral("Energia elektryczna - części wspólne"), QStringLiteral("kWh"),
                        1840.0, 0.89, QStringLiteral("23"), QStringLiteral("cost"), QStringLiteral("new")),
        makeDemoInvoice(demoAccounts[1], QStringLiteral("6762484560-20261215-5D2B19-02"),
                        QStringLiteral("OTIS/2026/12/0412"), QStringLiteral("OTIS Sp. z o.o. Konserwacja Dźwigów"),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-15"), QStringLiteral("2026-12-29"),
                        QStringLiteral("PL44114010100000543210001001"),
                        QStringLiteral("Miesięczna konserwacja 2 wind osobowych"), QStringLiteral("usł."),
                        2.0, 690.00, QStringLiteral("23"), QStringLiteral("cost"), QStringLiteral("paid")),
        makeDemoInvoice(demoAccounts[2], QStringLiteral("5833162278-20261226-1E7C44-01"),
                        QStringLiteral("REM/GD/2026/12/774"), QStringLiteral("REMONDIS Gdańsk Sp. z o.o."),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-26"), QStringLiteral("2027-01-09"),
                        QStringLiteral("PL91105017641000002298765432"),
                        QStringLiteral("Wywóz odpadów komunalnych i gabarytów"), QStringLiteral("usł."),
                        1.0, 2450.00, QStringLiteral("8"), QStringLiteral("cost"), QStringLiteral("new")),
        makeDemoInvoice(demoAccounts[3], QStringLiteral("8971789626-20261224-8B6D20-01"),
                        QStringLiteral("CZD/2026/12/318"), QStringLiteral("Czysty Dom Usługi Porządkowe"),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-24"), QStringLiteral("2027-01-07"),
                        QStringLiteral("PL33109023980000000144221100"),
                        QStringLiteral("Sprzątanie klatek schodowych i odśnieżanie"), QStringLiteral("usł."),
                        1.0, 3200.00, QStringLiteral("23"), QStringLiteral("cost"), QStringLiteral("approved")),
        makeDemoInvoice(demoAccounts[4], QStringLiteral("7792451206-20261220-4A9F77-01"),
                        QStringLiteral("WM/NAJEM/2026/12/01"), QStringLiteral("Kwiaciarnia Zielony Zakątek Sp. j."),
                        QStringLiteral("5252344078"), QStringLiteral("2026-12-20"), QStringLiteral("2027-01-03"),
                        QStringLiteral("PL27102040270000190211223344"),
                        QStringLiteral("Czynsz najmu lokalu użytkowego na parterze"), QStringLiteral("m-c"),
                        1.0, 4100.00, QStringLiteral("23"), QStringLiteral("sales"), QStringLiteral("new")),
    };

    if (accounts) *accounts = demoAccounts;
    if (invoices) *invoices = demoInvoices;
}

void KsefClient::syncAccount(const KsefAccount &account, const MasterCertificate &masterCert,
                             const QString &decryptedSecret, const QString &decryptedKeyPassphrase) {
    if (account.environment == QStringLiteral("demo")) {
        // Simulates automatic background authentication & incremental sync.
        QTimer::singleShot(80, this, [this, account] {
            MasterCertificate dummyCert;
            QVector<KsefAccount> demoAccs;
            QVector<KsefInvoice> allDemoInvoices;
            buildDemoWorkspace(&dummyCert, &demoAccs, &allDemoInvoices);

            QVector<KsefInvoice> matched;
            for (const KsefInvoice &inv : allDemoInvoices) {
                if (inv.accountId == account.id || inv.accountNip == account.nip)
                    matched.push_back(inv);
            }
            if (matched.isEmpty()) {
                // Newly added demo property receives one sample incoming invoice.
                const QString ksefNum = account.nip + QStringLiteral("-20261229-DEMO01-01");
                matched.push_back(makeDemoInvoice(
                    account, ksefNum, QStringLiteral("FV/2026/12/DEMO1"),
                    QStringLiteral("Enea Energia Sp. z o.o."), QStringLiteral("5252344078"),
                    QStringLiteral("2026-12-29"), QStringLiteral("2027-01-12"),
                    QStringLiteral("PL55102010260000110209988776"),
                    QStringLiteral("Energia elektryczna - części wspólne"), QStringLiteral("kWh"),
                    920.0, 0.91, QStringLiteral("23"), QStringLiteral("cost"), QStringLiteral("new")));
            }
            emit accountSynced(account.id, matched, QStringLiteral("OK (Demo KSeF 2.0)"));
        });
        return;
    }

    ensureAuthenticated(
        account, masterCert, decryptedSecret, decryptedKeyPassphrase,
        [this, account](const QString &accessToken) {
            queryInvoices(account, accessToken);
        },
        [this, account](const QString &error) {
            emit accountSyncFailed(account.id, error);
        });
}

void KsefClient::fetchInvoiceXml(const KsefAccount &account, const MasterCertificate &masterCert,
                                 const QString &decryptedSecret, const QString &decryptedKeyPassphrase,
                                 const QString &ksefNumber) {
    if (account.environment == QStringLiteral("demo") || ksefNumber.isEmpty())
        return;

    ensureAuthenticated(
        account, masterCert, decryptedSecret, decryptedKeyPassphrase,
        [this, account, ksefNumber](const QString &accessToken) {
            downloadInvoiceXmlWithToken(account, accessToken, ksefNumber);
        },
        [this, account, ksefNumber](const QString &error) {
            emit invoiceXmlFailed(account.id, ksefNumber, error);
        });
}

void KsefClient::ensureAuthenticated(const KsefAccount &account, const MasterCertificate &masterCert,
                                     const QString &decryptedSecret, const QString &decryptedKeyPassphrase,
                                     std::function<void(const QString &)> onToken,
                                     std::function<void(const QString &)> onError, int retryAttempt) {
    const auto it = m_tokens.constFind(account.id);
    if (it != m_tokens.constEnd() && !it->accessToken.isEmpty()
        && it->expiresAt > QDateTime::currentDateTimeUtc().addSecs(60)) {
        onToken(it->accessToken);
        return;
    }

    const QString base = baseUrlForEnvironment(account.environment);
    if (base.isEmpty()) {
        onError(QStringLiteral("Unsupported environment: ") + account.environment);
        return;
    }

    // Step 1: POST /v2/auth/challenge
    QNetworkRequest req(QUrl(base + QStringLiteral("/auth/challenge")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.post(req, QByteArrayLiteral("{}"));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, account, masterCert, decryptedSecret, decryptedKeyPassphrase, onToken, onError, retryAttempt] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(reply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, masterCert, decryptedSecret, decryptedKeyPassphrase, onToken, onError, retryAttempt] {
                    ensureAuthenticated(account, masterCert, decryptedSecret, decryptedKeyPassphrase, onToken, onError, retryAttempt + 1);
                });
                return;
            }
            onError(extractKsefError(reply));
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const QString challenge = obj.value("challenge").toString();
        const QString timestamp = obj.value("timestamp").toString();
        if (challenge.isEmpty()) {
            onError(QStringLiteral("KSeF challenge missing in response"));
            return;
        }

        if (account.authMode == QStringLiteral("master_cert"))
            authenticateWithXades(account, masterCert, decryptedSecret, decryptedKeyPassphrase, challenge, onToken, onError);
        else
            authenticateWithToken(account, decryptedSecret, challenge, timestamp, onToken, onError);
    });
}

void KsefClient::discoverAuthorizedNips(const QString &environment, const MasterCertificate &masterCert,
                                        const QString &decryptedKeyPem, const QString &decryptedKeyPassphrase) {
    const QString base = baseUrlForEnvironment(environment);
    if (base.isEmpty()) {
        emit discoveryFailed(QStringLiteral("Select KSeF Test or Production environment to pull authorized NIPs"));
        return;
    }
    if (!masterCert.configured || masterCert.ownerNip.isEmpty() || masterCert.certPem.isEmpty()
        || decryptedKeyPem.isEmpty()) {
        emit discoveryFailed(QStringLiteral("Configure Master Certificate Type 1 (X.509 PEM + Private Key) first"));
        return;
    }

    QNetworkRequest req(QUrl(base + QStringLiteral("/auth/challenge")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.post(req, QByteArrayLiteral("{}"));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, environment, base, masterCert, decryptedKeyPem, decryptedKeyPassphrase] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit discoveryFailed(extractKsefError(reply));
            return;
        }
        const QString challenge = QJsonDocument::fromJson(reply->readAll()).object().value("challenge").toString();
        if (challenge.isEmpty()) {
            emit discoveryFailed(QStringLiteral("KSeF challenge missing in response"));
            return;
        }
        QString signError;
        const QByteArray signedXml = Vault::buildAndSignAuthRequest(
            challenge, masterCert.ownerNip, masterCert.certPem.toUtf8(),
            decryptedKeyPem.toUtf8(), decryptedKeyPassphrase, &signError);
        if (signedXml.isEmpty()) {
            emit discoveryFailed(signError);
            return;
        }

        QNetworkRequest authReq(QUrl(base + QStringLiteral("/auth/xades-signature")));
        authReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/xml"));
        authReq.setRawHeader("X-Error-Format", "problem-details");
        QNetworkReply *authReply = m_network.post(authReq, signedXml);
        connect(authReply, &QNetworkReply::finished, this, [this, authReply, environment] {
            authReply->deleteLater();
            if (authReply->error() != QNetworkReply::NoError) {
                emit discoveryFailed(extractKsefError(authReply));
                return;
            }
            const QJsonObject obj = QJsonDocument::fromJson(authReply->readAll()).object();
            const QString ref = obj.value("referenceNumber").toString();
            const QString authToken = obj.value("authenticationToken").toObject().value("token").toString();
            if (ref.isEmpty() || authToken.isEmpty()) {
                emit discoveryFailed(QStringLiteral("Invalid XAdES authentication response"));
                return;
            }
            pollDiscoveryAuthAndQuery(environment, ref, authToken, 0);
        });
    });
}

void KsefClient::pollDiscoveryAuthAndQuery(const QString &environment, const QString &referenceNumber,
                                           const QString &authToken, int attempt) {
    if (attempt > 10) {
        emit discoveryFailed(QStringLiteral("Authentication timed out"));
        return;
    }
    const QString base = baseUrlForEnvironment(environment);
    QNetworkRequest req(QUrl(base + QStringLiteral("/auth/") + referenceNumber));
    req.setRawHeader("Authorization", ("Bearer " + authToken).toUtf8());
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, environment, referenceNumber, authToken, attempt, base] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit discoveryFailed(extractKsefError(reply));
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const int code = obj.value("status").toObject().value("code").toInt();
        if (code == 100) {
            QTimer::singleShot(500, this, [this, environment, referenceNumber, authToken, attempt] {
                pollDiscoveryAuthAndQuery(environment, referenceNumber, authToken, attempt + 1);
            });
            return;
        }
        if (code != 200) {
            emit discoveryFailed(obj.value("status").toObject().value("description").toString(
                QStringLiteral("Authentication rejected")));
            return;
        }

        QNetworkRequest redeemReq(QUrl(base + QStringLiteral("/auth/token/redeem")));
        redeemReq.setRawHeader("Authorization", ("Bearer " + authToken).toUtf8());
        redeemReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        QNetworkReply *redeemReply = m_network.post(redeemReq, QByteArrayLiteral("{}"));
        connect(redeemReply, &QNetworkReply::finished, this, [this, redeemReply, environment] {
            redeemReply->deleteLater();
            if (redeemReply->error() != QNetworkReply::NoError) {
                emit discoveryFailed(extractKsefError(redeemReply));
                return;
            }
            const QString accessToken = QJsonDocument::fromJson(redeemReply->readAll())
                                            .object().value("accessToken").toObject().value("token").toString();
            if (accessToken.isEmpty()) {
                emit discoveryFailed(QStringLiteral("Missing JWT accessToken"));
                return;
            }
            queryGrantedNips(environment, accessToken);
        });
    });
}

void KsefClient::queryGrantedNips(const QString &environment, const QString &accessToken) {
    const QStringList endpoints = {
        QStringLiteral("/permissions/query/entities/grants"),
        QStringLiteral("/permissions/query/personal/grants"),
    };
    fetchGrantPages(environment, accessToken, endpoints, 0, 0, {}, 0);
}

void KsefClient::fetchGrantPages(const QString &environment, const QString &accessToken,
                                 const QStringList &endpoints, int endpointIdx, int pageOffset,
                                 const QHash<QString, QString> &accumulated, int retryAttempt) {
    if (endpointIdx >= endpoints.size()) {
        QVector<KsefAccount> discovered;
        discovered.reserve(accumulated.size());
        for (auto it = accumulated.constBegin(); it != accumulated.constEnd(); ++it) {
            KsefAccount a;
            a.nip = it.key();
            a.name = it.value();
            a.authMode = QStringLiteral("master_cert");
            a.environment = environment;
            a.status = QStringLiteral("connected");
            discovered.push_back(a);
        }
        emit authorizedNipsDiscovered(environment, discovered);
        return;
    }

    const QString base = baseUrlForEnvironment(environment);
    const QString url = QStringLiteral("%1%2?pageSize=100&pageOffset=%3")
                            .arg(base, endpoints[endpointIdx])
                            .arg(pageOffset);
    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("Authorization", ("Bearer " + accessToken).toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("X-Error-Format", "problem-details");

    const QByteArray payload = QJsonDocument(QJsonObject{{"permissionState", "Active"}}).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_network.post(req, payload);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, environment, accessToken, endpoints, endpointIdx, pageOffset, accumulated, retryAttempt]() mutable {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(reply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, environment, accessToken, endpoints, endpointIdx, pageOffset, accumulated, retryAttempt] {
                    fetchGrantPages(environment, accessToken, endpoints, endpointIdx, pageOffset, accumulated, retryAttempt + 1);
                });
                return;
            }
            // If this endpoint failed but we have another endpoint or already found NIPs, continue cleanly.
            if (endpointIdx + 1 < endpoints.size()) {
                QTimer::singleShot(150, this, [this, environment, accessToken, endpoints, endpointIdx, accumulated] {
                    fetchGrantPages(environment, accessToken, endpoints, endpointIdx + 1, 0, accumulated, 0);
                });
                return;
            }
            if (accumulated.isEmpty()) {
                emit discoveryFailed(extractKsefError(reply));
                return;
            }
            fetchGrantPages(environment, accessToken, endpoints, endpoints.size(), 0, accumulated, 0);
            return;
        }

        QHash<QString, QString> merged = accumulated;
        const bool hasMore = parseGrantedNips(reply->readAll(), &merged);
        if (hasMore && pageOffset < 49) {
            QTimer::singleShot(150, this, [this, environment, accessToken, endpoints, endpointIdx, pageOffset, merged] {
                fetchGrantPages(environment, accessToken, endpoints, endpointIdx, pageOffset + 1, merged, 0);
            });
        } else {
            QTimer::singleShot(150, this, [this, environment, accessToken, endpoints, endpointIdx, merged] {
                fetchGrantPages(environment, accessToken, endpoints, endpointIdx + 1, 0, merged, 0);
            });
        }
    });
}

void KsefClient::checkForUpdates(const QString &currentVersion) {
    QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/repos/Michal1Bogucki/stacja-ksef/releases?per_page=5")));
    req.setRawHeader("User-Agent", "Stacja-KSeF-Updater");
    req.setRawHeader("Accept", "application/vnd.github+json");

    QNetworkReply *reply = m_network.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, currentVersion] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit updateCheckCompleted(false, {}, {}, extractKsefError(reply));
            return;
        }
        const QJsonArray releases = QJsonDocument::fromJson(reply->readAll()).array();
        if (releases.isEmpty()) {
            emit updateCheckCompleted(false, currentVersion, {}, {});
            return;
        }
        const QJsonObject latest = releases.first().toObject();
        QString latestTag = latest.value("tag_name").toString().trimmed();
        QString latestVer = latestTag.startsWith('v') ? latestTag.mid(1) : latestTag;
        QString curVer = currentVersion.startsWith('v') ? currentVersion.mid(1) : currentVersion;
        QString downloadUrl = latest.value("html_url").toString();
#ifdef Q_OS_WIN
        for (const QJsonValue &av : latest.value("assets").toArray()) {
            const QJsonObject asset = av.toObject();
            if (asset.value("name").toString().endsWith(QStringLiteral(".exe"))) {
                downloadUrl = asset.value("browser_download_url").toString();
                break;
            }
        }
#endif
        const bool newer = !latestVer.isEmpty() && latestVer != curVer;
        emit updateCheckCompleted(newer, latestTag, downloadUrl, {});
    });
}

void KsefClient::authenticateWithXades(const KsefAccount &account, const MasterCertificate &masterCert,
                                       const QString &decryptedKeyPem, const QString &decryptedKeyPassphrase,
                                       const QString &challenge,
                                       std::function<void(const QString &)> onToken,
                                       std::function<void(const QString &)> onError, int retryAttempt) {
    if (!masterCert.configured || masterCert.certPem.isEmpty() || decryptedKeyPem.isEmpty()) {
        onError(QStringLiteral("Master Certificate Type 1 is not configured"));
        return;
    }

    QString signError;
    const QByteArray signedXml = Vault::buildAndSignAuthRequest(
        challenge, account.nip, masterCert.certPem.toUtf8(), decryptedKeyPem.toUtf8(),
        decryptedKeyPassphrase, &signError);
    if (signedXml.isEmpty()) {
        onError(signError);
        return;
    }

    const QString base = baseUrlForEnvironment(account.environment);
    QNetworkRequest req(QUrl(base + QStringLiteral("/auth/xades-signature")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/xml"));
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.post(req, signedXml);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, account, masterCert, decryptedKeyPem, decryptedKeyPassphrase, challenge, onToken, onError, retryAttempt] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(reply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, masterCert, decryptedKeyPem, decryptedKeyPassphrase, onToken, onError, retryAttempt] {
                    // Request a fresh challenge in case the previous one expired during backoff.
                    ensureAuthenticated(account, masterCert, decryptedKeyPem, decryptedKeyPassphrase, onToken, onError, retryAttempt + 1);
                });
                return;
            }
            onError(extractKsefError(reply));
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const QString ref = obj.value("referenceNumber").toString();
        const QString authToken = obj.value("authenticationToken").toObject().value("token").toString();
        if (ref.isEmpty() || authToken.isEmpty()) {
            onError(QStringLiteral("Invalid XAdES authentication response"));
            return;
        }
        pollAuthAndRedeem(account, ref, authToken, 0, onToken, onError);
    });
}

void KsefClient::authenticateWithToken(const KsefAccount &account, const QString &decryptedToken,
                                       const QString &challenge, const QString &timestamp,
                                       std::function<void(const QString &)> onToken,
                                       std::function<void(const QString &)> onError, int retryAttempt) {
    if (decryptedToken.isEmpty()) {
        onError(QStringLiteral("KSeF token is missing for this account"));
        return;
    }

    const QString base = baseUrlForEnvironment(account.environment);
    QNetworkRequest keyReq(QUrl(base + QStringLiteral("/security/public-key-certificates")));
    keyReq.setRawHeader("X-Error-Format", "problem-details");
    QNetworkReply *keyReply = m_network.get(keyReq);
    connect(keyReply, &QNetworkReply::finished, this,
            [this, keyReply, account, decryptedToken, challenge, timestamp, base, onToken, onError, retryAttempt] {
        keyReply->deleteLater();
        if (keyReply->error() != QNetworkReply::NoError) {
            const int httpStatus = keyReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(keyReply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, decryptedToken, challenge, timestamp, onToken, onError, retryAttempt] {
                    authenticateWithToken(account, decryptedToken, challenge, timestamp, onToken, onError, retryAttempt + 1);
                });
                return;
            }
            onError(extractKsefError(keyReply));
            return;
        }
        const QJsonArray certs = QJsonDocument::fromJson(keyReply->readAll()).array();
        QByteArray pubPem;
        for (const QJsonValue &v : certs) {
            const QJsonObject o = v.toObject();
            const QString certB64 = o.value("certificate").toString();
            if (!certB64.isEmpty()) {
                pubPem = "-----BEGIN CERTIFICATE-----\n" + certB64.toLatin1() + "\n-----END CERTIFICATE-----\n";
                break;
            }
        }
        if (pubPem.isEmpty()) {
            onError(QStringLiteral("No KSeF public key returned"));
            return;
        }

        const QByteArray tokenPayload = (decryptedToken + QStringLiteral("|") + timestamp).toUtf8();
        QString encErr;
        const QString encryptedToken = Vault::encryptRsaOaepSha256(tokenPayload, pubPem, &encErr);
        if (encryptedToken.isEmpty()) {
            onError(encErr);
            return;
        }

        QJsonObject body;
        body["challenge"] = challenge;
        body["contextIdentifier"] = QJsonObject{{"type", "Nip"}, {"value", account.nip}};
        body["encryptedToken"] = encryptedToken;

        QNetworkRequest req(QUrl(base + QStringLiteral("/auth/ksef-token")));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("X-Error-Format", "problem-details");

        QNetworkReply *reply = m_network.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, account, decryptedToken, onToken, onError, retryAttempt] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (httpStatus == 429 && retryAttempt < 4) {
                    const int waitMs = retryAfterMs(reply, retryAttempt);
                    emit rateLimited(waitMs);
                    QTimer::singleShot(waitMs, this, [this, account, decryptedToken, onToken, onError, retryAttempt] {
                        ensureAuthenticated(account, MasterCertificate{}, decryptedToken, {}, onToken, onError, retryAttempt + 1);
                    });
                    return;
                }
                onError(extractKsefError(reply));
                return;
            }
            const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
            const QString ref = obj.value("referenceNumber").toString();
            const QString authToken = obj.value("authenticationToken").toObject().value("token").toString();
            if (ref.isEmpty() || authToken.isEmpty()) {
                onError(QStringLiteral("Invalid KSeF token auth response"));
                return;
            }
            pollAuthAndRedeem(account, ref, authToken, 0, onToken, onError);
        });
    });
}

void KsefClient::pollAuthAndRedeem(const KsefAccount &account, const QString &referenceNumber,
                                   const QString &authToken, int attempt,
                                   std::function<void(const QString &)> onToken,
                                   std::function<void(const QString &)> onError, int retryAttempt) {
    if (attempt > 20) {
        onError(QStringLiteral("Authentication timed out"));
        return;
    }
    const QString base = baseUrlForEnvironment(account.environment);
    QNetworkRequest req(QUrl(base + QStringLiteral("/auth/") + referenceNumber));
    req.setRawHeader("Authorization", ("Bearer " + authToken).toUtf8());
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, account, referenceNumber, authToken, attempt, base, onToken, onError, retryAttempt] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(reply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, referenceNumber, authToken, attempt, onToken, onError, retryAttempt] {
                    pollAuthAndRedeem(account, referenceNumber, authToken, attempt, onToken, onError, retryAttempt + 1);
                });
                return;
            }
            onError(extractKsefError(reply));
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const int code = obj.value("status").toObject().value("code").toInt();
        if (code == 100) {
            QTimer::singleShot(250, this, [this, account, referenceNumber, authToken, attempt, onToken, onError] {
                pollAuthAndRedeem(account, referenceNumber, authToken, attempt + 1, onToken, onError, 0);
            });
            return;
        }
        if (code != 200) {
            onError(obj.value("status").toObject().value("description").toString(
                QStringLiteral("Authentication rejected")));
            return;
        }

        QNetworkRequest redeemReq(QUrl(base + QStringLiteral("/auth/token/redeem")));
        redeemReq.setRawHeader("Authorization", ("Bearer " + authToken).toUtf8());
        redeemReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        QNetworkReply *redeemReply = m_network.post(redeemReq, QByteArrayLiteral("{}"));
        connect(redeemReply, &QNetworkReply::finished, this,
                [this, redeemReply, account, referenceNumber, authToken, attempt, onToken, onError, retryAttempt] {
            redeemReply->deleteLater();
            if (redeemReply->error() != QNetworkReply::NoError) {
                const int httpStatus = redeemReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (httpStatus == 429 && retryAttempt < 4) {
                    const int waitMs = retryAfterMs(redeemReply, retryAttempt);
                    emit rateLimited(waitMs);
                    QTimer::singleShot(waitMs, this, [this, account, referenceNumber, authToken, attempt, onToken, onError, retryAttempt] {
                        pollAuthAndRedeem(account, referenceNumber, authToken, attempt, onToken, onError, retryAttempt + 1);
                    });
                    return;
                }
                onError(extractKsefError(redeemReply));
                return;
            }
            const QJsonObject tokens = QJsonDocument::fromJson(redeemReply->readAll()).object();
            const QJsonObject accessObj = tokens.value("accessToken").toObject();
            const QString accessToken = accessObj.value("token").toString();
            if (accessToken.isEmpty()) {
                onError(QStringLiteral("Missing JWT accessToken"));
                return;
            }
            QDateTime expires = QDateTime::fromString(accessObj.value("validUntil").toString(), Qt::ISODate);
            if (!expires.isValid())
                expires = QDateTime::currentDateTimeUtc().addSecs(600);
            m_tokens.insert(account.id, {accessToken, expires});
            onToken(accessToken);
        });
    });
}

void KsefClient::queryInvoices(const KsefAccount &account, const QString &accessToken, int retryAttempt) {
    const QString base = baseUrlForEnvironment(account.environment);
    const QJsonObject dateRange{
        {"dateType", "PermanentStorage"},
        {"from", QDateTime::currentDateTimeUtc().addDays(-90).toString(Qt::ISODate)},
        {"to", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
    };

    auto parseList = [](const QByteArray &data, const KsefAccount &acc, const QString &direction,
                        QVector<KsefInvoice> *out) {
        const QJsonArray list = QJsonDocument::fromJson(data).object().value("invoices").toArray();
        for (const QJsonValue &v : list) {
            const QJsonObject o = v.toObject();
            KsefInvoice inv;
            inv.ksefNumber = o.value("ksefNumber").toString();
            inv.accountId = acc.id;
            inv.accountName = acc.name;
            inv.accountNip = acc.nip;
            inv.invoiceNumber = o.value("invoiceNumber").toString();
            inv.issueDate = o.value("issueDate").toString().left(10);
            const QJsonObject seller = o.value("seller").toObject();
            const QJsonObject buyer = o.value("buyer").toObject();
            inv.sellerName = seller.value("name").toString();
            inv.sellerNip = seller.value("nip").toString(seller.value("identifier").toObject().value("value").toString());
            inv.buyerName = buyer.value("name").toString();
            inv.buyerNip = buyer.value("nip").toString(buyer.value("identifier").toObject().value("value").toString());
            if (inv.buyerName.isEmpty())
                inv.buyerName = (direction == QStringLiteral("cost")) ? acc.name : QString();
            if (inv.buyerNip.isEmpty())
                inv.buyerNip = (direction == QStringLiteral("cost")) ? acc.nip : QString();
            inv.netAmount = o.value("netAmount").toDouble();
            inv.vatAmount = o.value("vatAmount").toDouble();
            inv.grossAmount = o.value("grossAmount").toDouble();
            inv.currency = o.value("currency").toString("PLN");
            inv.upoTimestamp = o.value("invoicingDate").toString(o.value("permanentStorageDate").toString());
            inv.upoHash = o.value("invoiceHash").toString();
            inv.direction = direction;
            inv.status = QStringLiteral("new");
            if (!inv.ksefNumber.isEmpty())
                out->push_back(inv);
        }
    };

    // Query Subject2 (cost invoices) first, then Subject1 (sales invoices) after a short 100ms gap.
    QJsonObject costBody{{"subjectType", "Subject2"}, {"dateRange", dateRange}};
    QNetworkRequest req(QUrl(base + QStringLiteral("/invoices/query/metadata?pageSize=250&pageOffset=0")));
    req.setRawHeader("Authorization", ("Bearer " + accessToken).toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.post(req, QJsonDocument(costBody).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, account, accessToken, dateRange, parseList, retryAttempt] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(reply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, accessToken, retryAttempt] {
                    queryInvoices(account, accessToken, retryAttempt + 1);
                });
                return;
            }
            emit accountSyncFailed(account.id, extractKsefError(reply));
            return;
        }
        QVector<KsefInvoice> fetched;
        parseList(reply->readAll(), account, QStringLiteral("cost"), &fetched);

        QTimer::singleShot(100, this, [this, account, accessToken, dateRange, fetched] {
            querySalesInvoices(account, accessToken, dateRange, fetched, 0);
        });
    });
}

void KsefClient::querySalesInvoices(const KsefAccount &account, const QString &accessToken,
                                    const QJsonObject &dateRange, const QVector<KsefInvoice> &costInvoices,
                                    int retryAttempt) {
    const QString base = baseUrlForEnvironment(account.environment);
    QJsonObject salesBody{{"subjectType", "Subject1"}, {"dateRange", dateRange}};
    QNetworkRequest sReq(QUrl(base + QStringLiteral("/invoices/query/metadata?pageSize=250&pageOffset=0")));
    sReq.setRawHeader("Authorization", ("Bearer " + accessToken).toUtf8());
    sReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    sReq.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *sReply = m_network.post(sReq, QJsonDocument(salesBody).toJson(QJsonDocument::Compact));
    connect(sReply, &QNetworkReply::finished, this,
            [this, sReply, account, accessToken, dateRange, costInvoices, retryAttempt] {
        sReply->deleteLater();
        if (sReply->error() != QNetworkReply::NoError) {
            const int httpStatus = sReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(sReply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, accessToken, dateRange, costInvoices, retryAttempt] {
                    querySalesInvoices(account, accessToken, dateRange, costInvoices, retryAttempt + 1);
                });
                return;
            }
            emit accountSynced(account.id, costInvoices, QStringLiteral("OK (KSeF 2.0 API)"));
            return;
        }
        QVector<KsefInvoice> fetched = costInvoices;
        const QJsonArray list = QJsonDocument::fromJson(sReply->readAll()).object().value("invoices").toArray();
        for (const QJsonValue &v : list) {
            const QJsonObject o = v.toObject();
            KsefInvoice inv;
            inv.ksefNumber = o.value("ksefNumber").toString();
            inv.accountId = account.id;
            inv.accountName = account.name;
            inv.accountNip = account.nip;
            inv.invoiceNumber = o.value("invoiceNumber").toString();
            inv.issueDate = o.value("issueDate").toString().left(10);
            const QJsonObject seller = o.value("seller").toObject();
            const QJsonObject buyer = o.value("buyer").toObject();
            inv.sellerName = seller.value("name").toString();
            inv.sellerNip = seller.value("nip").toString(seller.value("identifier").toObject().value("value").toString());
            inv.buyerName = buyer.value("name").toString();
            inv.buyerNip = buyer.value("nip").toString(buyer.value("identifier").toObject().value("value").toString());
            inv.netAmount = o.value("netAmount").toDouble();
            inv.vatAmount = o.value("vatAmount").toDouble();
            inv.grossAmount = o.value("grossAmount").toDouble();
            inv.currency = o.value("currency").toString("PLN");
            inv.upoTimestamp = o.value("invoicingDate").toString(o.value("permanentStorageDate").toString());
            inv.upoHash = o.value("invoiceHash").toString();
            inv.direction = QStringLiteral("sales");
            inv.status = QStringLiteral("new");
            if (!inv.ksefNumber.isEmpty())
                fetched.push_back(inv);
        }
        emit accountSynced(account.id, fetched, QStringLiteral("OK (KSeF 2.0 API)"));
    });
}

void KsefClient::downloadInvoiceXmlWithToken(const KsefAccount &account, const QString &accessToken,
                                             const QString &ksefNumber, int retryAttempt) {
    const QString base = baseUrlForEnvironment(account.environment);
    QNetworkRequest req(QUrl(base + QStringLiteral("/invoices/ksef/") + ksefNumber));
    req.setRawHeader("Authorization", ("Bearer " + accessToken).toUtf8());
    req.setRawHeader("Accept", "application/xml");
    req.setRawHeader("X-Error-Format", "problem-details");

    QNetworkReply *reply = m_network.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, account, accessToken, ksefNumber, retryAttempt] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (httpStatus == 401) {
                m_tokens.remove(account.id);
            } else if (httpStatus == 429 && retryAttempt < 4) {
                const int waitMs = retryAfterMs(reply, retryAttempt);
                emit rateLimited(waitMs);
                QTimer::singleShot(waitMs, this, [this, account, accessToken, ksefNumber, retryAttempt] {
                    downloadInvoiceXmlWithToken(account, accessToken, ksefNumber, retryAttempt + 1);
                });
                return;
            }
            emit invoiceXmlFailed(account.id, ksefNumber, extractKsefError(reply));
            return;
        }
        const QString xml = QString::fromUtf8(reply->readAll());
        if (xml.trimmed().isEmpty()) {
            emit invoiceXmlFailed(account.id, ksefNumber, QStringLiteral("Empty invoice XML returned by KSeF"));
            return;
        }
        emit invoiceXmlFetched(account.id, ksefNumber, xml);
    });
}
