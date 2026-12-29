#pragma once

#include <QDate>
#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QVector>

// Represents the property manager's single KSeF Certificate Type 1
// ("Jeden certyfikat - wiele NIP-ów"), stored with its private key encrypted.
struct MasterCertificate {
    bool configured = false;
    QString label;
    QString ownerNip;
    QString certPem;
    QString encryptedKeyPem;
    QString encryptedKeyPassphrase;
    QDate expiryDate;
    QString fingerprintSha256;

    int daysUntilExpiry() const;
    bool isExpired() const;
    bool isExpiringSoon(int thresholdDays = 30) const;
};

// Represents one managed property / wspólnota mieszkaniowa (one NIP context).
struct KsefAccount {
    QString id;
    QString name;
    QString nip;
    QString authMode;     // "master_cert" or "ksef_token"
    QString environment;  // "demo", "test", "prod"
    QString encryptedToken;
    QDate expiryDate;     // Token or permission expiry date
    QString status;       // "idle", "connected", "syncing", "expiring", "expired", "error"
    QDateTime lastSync;
    QString lastError;

    int daysUntilExpiry() const;
    bool isExpired() const;
    bool isExpiringSoon(int thresholdDays = 30) const;
};

// A single line item parsed from a KSeF FA(2)/FA(3) invoice.
struct InvoiceLine {
    int number = 0;
    QString name;
    QString unit;
    double quantity = 0.0;
    double unitNetPrice = 0.0;
    double netAmount = 0.0;
    QString vatRate;
};

// A single <DodatkowyOpis> entry from a KSeF FA(2)/FA(3) invoice (e.g. ODCZYT, POSESJA).
struct AdditionalNote {
    int lineNumber = 0;
    QString key;
    QString value;
};

// Cached invoice metadata + raw FA(2)/FA(3) XML + UPO confirmation.
struct KsefInvoice {
    QString ksefNumber;
    QString accountId;
    QString accountName;
    QString accountNip;
    QString invoiceNumber;
    QString issueDate;
    QString dueDate;
    QString sellerName;
    QString sellerNip;
    QString buyerName;
    QString buyerNip;
    double netAmount = 0.0;
    double vatAmount = 0.0;
    double grossAmount = 0.0;
    QString currency = "PLN";
    QString bankAccount;
    QString direction = "cost";  // "cost" or "sales"
    QString status = "new";      // "new", "approved", "paid"
    QString rawXml;
    QString upoReference;
    QString upoTimestamp;
    QString upoHash;
    QString upoXml;
    QVector<InvoiceLine> lines;
    QVector<AdditionalNote> additionalNotes;
};

// Encrypted local persistence and KSeF 2.0 cryptographic primitives (AES-256-GCM
// vault at rest, RSA-OAEP SHA-256 for KSeF tokens, XAdES-BES signing for
// Master Certificate Type 1).
class Vault {
public:
    explicit Vault(const QString &storagePath = {}, const QString &masterSecret = {});

    QString storagePath() const { return m_storagePath; }
    bool load(MasterCertificate *cert, QVector<KsefAccount> *accounts, QVector<KsefInvoice> *invoices,
              bool *onboardingCompleted = nullptr, QString *error = nullptr) const;
    bool save(const MasterCertificate &cert, const QVector<KsefAccount> &accounts,
              const QVector<KsefInvoice> &invoices, bool onboardingCompleted = true,
              QString *error = nullptr) const;

    // Symmetric encryption for secrets stored at rest in the local vault.
    QString encryptSecret(const QString &plaintext) const;
    QString decryptSecret(const QString &ciphertext) const;

    // Polish NIP normalization and modulo-11 checksum validation.
    static QString normalizeNip(const QString &nip);
    static bool validateNip(const QString &nip);

    // KSeF 2.0 cryptographic helpers.
    static QString sha256Hex(const QByteArray &data);
    static bool verifyCertificateAndKey(const QByteArray &certPem, const QByteArray &privateKeyPem,
                                        const QString &keyPassphrase, QString *fingerprintOut = nullptr,
                                        QDate *expiryOut = nullptr, QString *error = nullptr);
    static QString encryptRsaOaepSha256(const QByteArray &plaintext, const QByteArray &publicKeyPem,
                                        QString *error = nullptr);
    static QByteArray buildAndSignAuthRequest(const QString &challenge, const QString &contextNip,
                                              const QByteArray &certPem, const QByteArray &privateKeyPem,
                                              const QString &keyPassphrase, QString *error = nullptr);

private:
    QString m_storagePath;
    QByteArray m_masterSecret;
};
