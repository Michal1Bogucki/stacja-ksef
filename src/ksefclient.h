#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QVector>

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

    // Authenticates with the Master Certificate in the property manager's own
    // NIP context and queries KSeF 2.0 for all NIPs that granted InvoiceRead/Write.
    void discoverAuthorizedNips(const QString &environment, const MasterCertificate &masterCert,
                                const QString &decryptedKeyPem, const QString &decryptedKeyPassphrase);

    // Checks GitHub Releases for a newer version (including BETA pre-releases).
    void checkForUpdates(const QString &currentVersion);

signals:
    void accountSynced(const QString &accountId, const QVector<KsefInvoice> &invoices, const QString &summary);
    void accountSyncFailed(const QString &accountId, const QString &error);
    void authorizedNipsDiscovered(const QString &environment, const QVector<KsefAccount> &accounts);
    void discoveryFailed(const QString &error);
    void updateCheckCompleted(bool updateAvailable, const QString &latestVersion,
                              const QString &downloadUrl, const QString &error);

private:
    void authenticateWithXades(const KsefAccount &account, const MasterCertificate &masterCert,
                               const QString &decryptedKeyPem, const QString &decryptedKeyPassphrase,
                               const QString &challenge);
    void authenticateWithToken(const KsefAccount &account, const QString &decryptedToken,
                               const QString &challenge, const QString &timestamp);
    void pollAuthAndRedeem(const KsefAccount &account, const QString &referenceNumber,
                           const QString &authToken, int attempt);
    void queryInvoices(const KsefAccount &account, const QString &accessToken);
    void pollDiscoveryAuthAndQuery(const QString &environment, const QString &referenceNumber,
                                   const QString &authToken, int attempt);
    void queryGrantedNips(const QString &environment, const QString &accessToken);

    QNetworkAccessManager m_network;
};
