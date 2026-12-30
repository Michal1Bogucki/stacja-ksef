#pragma once

#include <QDateTime>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVector>
#include <functional>

#include "vault.h"

// Asynchronous KSeF 2.0 REST API client supporting:
// - "demo" mode: realistic Polish property-management simulation (5 wspólnoty, valid FA(2) & UPO XML)
// - "test" mode: https://api-test.ksef.mf.gov.pl/api/v2
// - "prod" mode: https://api.ksef.mf.gov.pl/api/v2
class KsefClient : public QObject {
    Q_OBJECT

public:
    explicit KsefClient(QObject *parent = nullptr);

    static QString baseUrlForEnvironment(const QString &environment);
    static void buildDemoWorkspace(MasterCertificate *cert, QVector<KsefAccount> *accounts,
                                   QVector<KsefInvoice> *invoices);

    // Authenticates (Master Cert XAdES or KSeF Token RSA-OAEP) and fetches
    // invoices for a single account without blocking the GUI thread.
    void syncAccount(const KsefAccount &account, const MasterCertificate &masterCert,
                     const QString &decryptedSecret, const QString &decryptedKeyPassphrase = {});

    // Downloads the full FA(2)/FA(3) XML of a single invoice by KSeF number,
    // reusing a cached JWT session token when available.
    void fetchInvoiceXml(const KsefAccount &account, const MasterCertificate &masterCert,
                         const QString &decryptedSecret, const QString &decryptedKeyPassphrase,
                         const QString &ksefNumber);

    // Authenticates with the Master Certificate in the property manager's own
    // NIP context and queries KSeF 2.0 for all NIPs that granted InvoiceRead/Write.
    void discoverAuthorizedNips(const QString &environment, const MasterCertificate &masterCert,
                                const QString &decryptedKeyPem, const QString &decryptedKeyPassphrase);

    // Checks GitHub Releases for a newer version (including BETA pre-releases).
    void checkForUpdates(const QString &currentVersion);

signals:
    void accountSynced(const QString &accountId, const QVector<KsefInvoice> &invoices, const QString &summary);
    void accountSyncFailed(const QString &accountId, const QString &error);
    void invoiceXmlFetched(const QString &accountId, const QString &ksefNumber, const QString &rawXml);
    void invoiceXmlFailed(const QString &accountId, const QString &ksefNumber, const QString &error);
    void authorizedNipsDiscovered(const QString &environment, const QVector<KsefAccount> &accounts);
    void discoveryFailed(const QString &error);
    void rateLimited(int retryAfterMs);
    void updateCheckCompleted(bool updateAvailable, const QString &latestVersion,
                              const QString &downloadUrl, const QString &error);

private:
    struct CachedToken {
        QString accessToken;
        QDateTime expiresAt;
    };

    void ensureAuthenticated(const KsefAccount &account, const MasterCertificate &masterCert,
                             const QString &decryptedSecret, const QString &decryptedKeyPassphrase,
                             std::function<void(const QString &)> onToken,
                             std::function<void(const QString &)> onError, int retryAttempt = 0);
    void authenticateWithXades(const KsefAccount &account, const MasterCertificate &masterCert,
                               const QString &decryptedKeyPem, const QString &decryptedKeyPassphrase,
                               const QString &challenge,
                               std::function<void(const QString &)> onToken,
                               std::function<void(const QString &)> onError, int retryAttempt = 0);
    void authenticateWithToken(const KsefAccount &account, const QString &decryptedToken,
                               const QString &challenge, const QString &timestamp,
                               std::function<void(const QString &)> onToken,
                               std::function<void(const QString &)> onError, int retryAttempt = 0);
    void pollAuthAndRedeem(const KsefAccount &account, const QString &referenceNumber,
                           const QString &authToken, int attempt,
                           std::function<void(const QString &)> onToken,
                           std::function<void(const QString &)> onError, int retryAttempt = 0);
    void queryInvoices(const KsefAccount &account, const QString &accessToken, int retryAttempt = 0);
    void querySalesInvoices(const KsefAccount &account, const QString &accessToken,
                            const QJsonObject &dateRange, const QVector<KsefInvoice> &costInvoices,
                            int retryAttempt = 0);
    void downloadInvoiceXmlWithToken(const KsefAccount &account, const QString &accessToken,
                                     const QString &ksefNumber, int retryAttempt = 0);
    void pollDiscoveryAuthAndQuery(const QString &environment, const QString &referenceNumber,
                                   const QString &authToken, int attempt);
    void queryGrantedNips(const QString &environment, const QString &accessToken);
    void fetchGrantPages(const QString &environment, const QString &accessToken,
                         const QStringList &endpoints, int endpointIdx, int pageOffset,
                         const QHash<QString, QString> &accumulated, int retryAttempt = 0);

    QNetworkAccessManager m_network;
    QHash<QString, CachedToken> m_tokens;
};
