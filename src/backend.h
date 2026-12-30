#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include "ksefclient.h"
#include "vault.h"

// Multi-account KSeF 2.0 management backend exposed to QML.
// Owns the encrypted vault, managed property accounts (wspólnoty),
// unified invoice inbox, Master Certificate Type 1 config, and async sync.
class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(QVariantMap masterCert READ masterCert NOTIFY stateChanged)
    Q_PROPERTY(QVariantList accounts READ accounts NOTIFY stateChanged)
    Q_PROPERTY(QVariantList filteredInvoices READ filteredInvoices NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap selectedInvoice READ selectedInvoice NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedAccountId READ selectedAccountId WRITE setSelectedAccountId NOTIFY stateChanged)
    Q_PROPERTY(QString selectedKsefNumber READ selectedKsefNumber WRITE setSelectedKsefNumber NOTIFY selectionChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY stateChanged)
    Q_PROPERTY(QString accountSearchQuery READ accountSearchQuery WRITE setAccountSearchQuery NOTIFY stateChanged)
    Q_PROPERTY(QString directionFilter READ directionFilter WRITE setDirectionFilter NOTIFY stateChanged)
    Q_PROPERTY(QString statusFilter READ statusFilter WRITE setStatusFilter NOTIFY stateChanged)
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncingChanged)
    Q_PROPERTY(int syncCompletedCount READ syncCompletedCount NOTIFY syncingChanged)
    Q_PROPERTY(int syncTotalCount READ syncTotalCount NOTIFY syncingChanged)
    Q_PROPERTY(bool loadingInvoiceXml READ loadingInvoiceXml NOTIFY selectionChanged)
    Q_PROPERTY(int totalAccounts READ totalAccounts NOTIFY stateChanged)
    Q_PROPERTY(int expiringCount READ expiringCount NOTIFY stateChanged)
    Q_PROPERTY(int totalInvoices READ totalInvoices NOTIFY stateChanged)
    Q_PROPERTY(int unreadInvoices READ unreadInvoices NOTIFY stateChanged)
    Q_PROPERTY(double unpaidGrossTotal READ unpaidGrossTotal NOTIFY stateChanged)
    Q_PROPERTY(QString lastEventCode READ lastEventCode NOTIFY eventChanged)
    Q_PROPERTY(QString lastEventArg READ lastEventArg NOTIFY eventChanged)
    Q_PROPERTY(QString lastErrorMessage READ lastErrorMessage NOTIFY errorChanged)
    Q_PROPERTY(bool onboardingCompleted READ onboardingCompleted NOTIFY onboardingChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY updateChanged)
    Q_PROPERTY(bool updateChecking READ updateChecking NOTIFY updateChanged)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY updateChanged)
    Q_PROPERTY(QString updateDownloadUrl READ updateDownloadUrl NOTIFY updateChanged)
    Q_PROPERTY(bool testServerEnabled READ testServerEnabled CONSTANT)

public:
    explicit Backend(const QString &vaultPath = {}, const QString &masterSecret = {},
                     bool loadDemoIfEmpty = true, QObject *parent = nullptr);

    QVariantMap masterCert() const;
    QVariantList accounts() const;
    QVariantList filteredInvoices() const;
    QVariantMap selectedInvoice() const;

    QString selectedAccountId() const { return m_selectedAccountId; }
    void setSelectedAccountId(const QString &accountId);

    QString selectedKsefNumber() const { return m_selectedKsefNumber; }
    void setSelectedKsefNumber(const QString &ksefNumber);

    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString &query);

    QString accountSearchQuery() const { return m_accountSearchQuery; }
    void setAccountSearchQuery(const QString &query);

    QString directionFilter() const { return m_directionFilter; }
    void setDirectionFilter(const QString &direction);

    QString statusFilter() const { return m_statusFilter; }
    void setStatusFilter(const QString &status);

    bool syncing() const { return m_pendingSyncs > 0 || !m_syncQueue.isEmpty(); }
    int syncCompletedCount() const { return m_syncCompleted; }
    int syncTotalCount() const { return m_syncTotal; }
    bool loadingInvoiceXml() const { return m_fetchingXmlKsef == m_selectedKsefNumber && !m_fetchingXmlKsef.isEmpty(); }
    int totalAccounts() const { return static_cast<int>(m_accounts.size()); }
    int expiringCount() const;
    int totalInvoices() const { return static_cast<int>(m_invoices.size()); }
    int unreadInvoices() const;
    double unpaidGrossTotal() const;

    QString lastEventCode() const { return m_lastEventCode; }
    QString lastEventArg() const { return m_lastEventArg; }
    QString lastErrorMessage() const { return m_lastErrorMessage; }
    bool onboardingCompleted() const { return m_onboardingCompleted; }
    bool updateAvailable() const { return m_updateAvailable; }
    bool updateChecking() const { return m_updateChecking; }
    QString latestVersion() const { return m_latestVersion; }
    QString updateDownloadUrl() const { return m_updateDownloadUrl; }
    bool testServerEnabled() const {
#if KSEF_ENABLE_TEST_SERVER
        return true;
#else
        return false;
#endif
    }

    Q_INVOKABLE bool validateNip(const QString &nip) const;
    Q_INVOKABLE QString addAccount(const QString &name, const QString &nip, const QString &authMode,
                                   const QString &environment, const QString &ksefToken,
                                   const QString &expiryIso);
    Q_INVOKABLE bool renameAccount(const QString &accountId, const QString &newName);
    Q_INVOKABLE bool removeAccount(const QString &accountId);
    Q_INVOKABLE bool configureMasterCert(const QString &label, const QString &ownerNip,
                                         const QString &certPem, const QString &privateKeyPem,
                                         const QString &keyPassphrase, const QString &expiryIso);
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void openUpdateDownload();
    Q_INVOKABLE void discoverNipsFromKsef(const QString &environment);
    Q_INVOKABLE void syncAllAccounts();
    Q_INVOKABLE void syncAccount(const QString &accountId);
    Q_INVOKABLE void fetchSelectedInvoiceXml();
    Q_INVOKABLE void setInvoiceStatus(const QString &ksefNumber, const QString &status);
    Q_INVOKABLE QString exportInvoiceHtml(const QString &ksefNumber, const QString &language,
                                          const QString &directory = {});
    Q_INVOKABLE QString exportInvoicePdf(const QString &ksefNumber, const QString &language,
                                         const QString &targetFileOrDir = {});
    Q_INVOKABLE bool printInvoice(const QString &ksefNumber, const QString &language);
    Q_INVOKABLE QString exportInvoiceXml(const QString &ksefNumber, const QString &directory = {});
    Q_INVOKABLE QString exportUpoXml(const QString &ksefNumber, const QString &directory = {});
    Q_INVOKABLE void loadDemoWorkspace();
    Q_INVOKABLE void startFreshWorkspace();
    Q_INVOKABLE void completeOnboarding();

signals:
    void stateChanged();
    void selectionChanged();
    void syncingChanged();
    void eventChanged();
    void errorChanged();
    void onboardingChanged();
    void updateChanged();

private:
    void persist();
    void ensureValidSelection();
    void startNextQueuedSync();
    void scheduleNextQueuedSync();
    void setEvent(const QString &code, const QString &arg = {});
    QString writeExportFile(const QString &directory, const QString &filename, const QByteArray &data);
    const KsefInvoice *findInvoice(const QString &ksefNumber) const;

    Vault m_vault;
    KsefClient m_client;
    MasterCertificate m_masterCert;
    QVector<KsefAccount> m_accounts;
    QVector<KsefInvoice> m_invoices;

    QString m_selectedAccountId;   // empty = all accounts
    QString m_selectedKsefNumber;
    QString m_fetchingXmlKsef;
    QString m_searchQuery;
    QString m_accountSearchQuery;
    QString m_directionFilter = QStringLiteral("all");
    QString m_statusFilter = QStringLiteral("all");
    int m_pendingSyncs = 0;
    QStringList m_syncQueue;
    bool m_syncSchedulePending = false;
    QDateTime m_rateLimitUntil;
    int m_syncCompleted = 0;
    int m_syncTotal = 0;
    bool m_onboardingCompleted = false;
    QString m_lastEventCode;
    QString m_lastEventArg;
    QString m_lastErrorMessage;
    bool m_updateAvailable = false;
    bool m_updateChecking = false;
    QString m_latestVersion;
    QString m_updateDownloadUrl;
};
