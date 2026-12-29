#include "vault.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#endif

namespace {

constexpr int kSaltBytes = 16;
constexpr int kIvBytes = 12;
constexpr int kTagBytes = 16;
constexpr int kKeyBytes = 32;
constexpr int kPbkdf2Iterations = 100000;

QString defaultVaultPath() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base + "/vault.json";
}

QByteArray defaultMachineSecret() {
    // Derived from the OS machine ID (Windows MachineGuid / Linux machine-id)
    // plus an app salt when no custom passphrase is set, keeping secrets
    // encrypted at rest across both Windows 11 and Linux.
    QByteArray seed = "ksefstation-local-vault-v1:";
    const QByteArray machineId = QSysInfo::machineUniqueId();
    if (!machineId.isEmpty())
        seed += machineId;
    else
        seed += QDir::homePath().toUtf8();
    return QCryptographicHash::hash(seed, QCryptographicHash::Sha256);
}

QString stripPemHeaders(const QByteArray &pem) {
    QString out;
    const QList<QByteArray> lines = pem.split('\n');
    for (const QByteArray &line : lines) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith("-----"))
            continue;
        out += QString::fromLatin1(trimmed);
    }
    return out;
}

} // namespace

int MasterCertificate::daysUntilExpiry() const {
    return expiryDate.isValid() ? static_cast<int>(QDate::currentDate().daysTo(expiryDate)) : -1;
}

bool MasterCertificate::isExpired() const {
    return expiryDate.isValid() && QDate::currentDate() > expiryDate;
}

bool MasterCertificate::isExpiringSoon(int thresholdDays) const {
    if (!expiryDate.isValid() || isExpired())
        return false;
    return daysUntilExpiry() <= thresholdDays;
}

int KsefAccount::daysUntilExpiry() const {
    return expiryDate.isValid() ? static_cast<int>(QDate::currentDate().daysTo(expiryDate)) : -1;
}

bool KsefAccount::isExpired() const {
    return expiryDate.isValid() && QDate::currentDate() > expiryDate;
}

bool KsefAccount::isExpiringSoon(int thresholdDays) const {
    if (!expiryDate.isValid() || isExpired())
        return false;
    return daysUntilExpiry() <= thresholdDays;
}

Vault::Vault(const QString &storagePath, const QString &masterSecret)
    : m_storagePath(storagePath.isEmpty() ? defaultVaultPath() : storagePath),
      m_masterSecret(masterSecret.isEmpty() ? defaultMachineSecret() : masterSecret.toUtf8()) {}

QString Vault::normalizeNip(const QString &nip) {
    QString digits;
    for (const QChar c : nip) {
        if (c.isDigit())
            digits += c;
    }
    return digits;
}

bool Vault::validateNip(const QString &nip) {
    const QString d = normalizeNip(nip);
    if (d.size() != 10)
        return false;
    static constexpr int weights[9] = {6, 5, 7, 2, 3, 4, 5, 6, 7};
    int sum = 0;
    for (int i = 0; i < 9; ++i)
        sum += (d[i].unicode() - '0') * weights[i];
    const int control = sum % 11;
    return control != 10 && control == (d[9].unicode() - '0');
}

QString Vault::sha256Hex(const QByteArray &data) {
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

bool Vault::verifyCertificateAndKey(const QByteArray &certPem, const QByteArray &privateKeyPem,
                                    const QString &keyPassphrase, QString *fingerprintOut,
                                    QDate *expiryOut, QString *error) {
    if (certPem.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Certificate PEM is empty");
        return false;
    }
    if (privateKeyPem.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Private key PEM is empty");
        return false;
    }

    BIO *certBio = BIO_new_mem_buf(certPem.constData(), certPem.size());
    if (!certBio) {
        if (error) *error = QStringLiteral("Failed to allocate OpenSSL BIO for certificate");
        return false;
    }
    X509 *cert = PEM_read_bio_X509(certBio, nullptr, nullptr, nullptr);
    BIO_free(certBio);
    if (!cert) {
        if (error) *error = QStringLiteral("Invalid X.509 certificate PEM format");
        return false;
    }

    BIO *keyBio = BIO_new_mem_buf(privateKeyPem.constData(), privateKeyPem.size());
    if (!keyBio) {
        X509_free(cert);
        if (error) *error = QStringLiteral("Failed to allocate OpenSSL BIO for private key");
        return false;
    }
    QByteArray pass = keyPassphrase.toUtf8();
    // Pass an explicit non-null empty string when no passphrase is provided so
    // OpenSSL never tries to prompt interactively on stdin for encrypted keys.
    EVP_PKEY *pkey = PEM_read_bio_PrivateKey(keyBio, nullptr, nullptr,
                                             pass.isEmpty() ? const_cast<char *>("") : pass.data());
    BIO_free(keyBio);
    if (!pkey) {
        X509_free(cert);
        if (error) {
            *error = keyPassphrase.isEmpty()
                         ? QStringLiteral("Private key is encrypted or invalid — enter the private key passphrase")
                         : QStringLiteral("Cannot decrypt private key — check the passphrase or PEM format");
        }
        return false;
    }

    // Cryptographically verify that the certificate's public key matches the private key.
    const int match = X509_check_private_key(cert, pkey);
    if (match != 1) {
        EVP_PKEY_free(pkey);
        X509_free(cert);
        if (error) *error = QStringLiteral("Certificate does not match the provided private key");
        return false;
    }

    if (fingerprintOut) {
        unsigned char md[EVP_MAX_MD_SIZE];
        unsigned int mdLen = 0;
        if (X509_digest(cert, EVP_sha256(), md, &mdLen) == 1) {
            *fingerprintOut = QByteArray(reinterpret_cast<const char *>(md), static_cast<qsizetype>(mdLen))
                                  .toHex(':').toUpper();
        }
    }

    if (expiryOut) {
        const ASN1_TIME *notAfter = X509_get0_notAfter(cert);
        struct tm t{};
        if (notAfter && ASN1_TIME_to_tm(notAfter, &t) == 1)
            *expiryOut = QDate(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    }

    EVP_PKEY_free(pkey);
    X509_free(cert);
    return true;
}

QString Vault::encryptSecret(const QString &plaintext) const {
    if (plaintext.isEmpty())
        return {};

#ifdef Q_OS_WIN
    const QByteArray plain = plaintext.toUtf8();
    DATA_BLOB inBlob{static_cast<DWORD>(plain.size()),
                     reinterpret_cast<BYTE *>(const_cast<char *>(plain.constData()))};
    DATA_BLOB entropyBlob{static_cast<DWORD>(m_masterSecret.size()),
                          reinterpret_cast<BYTE *>(const_cast<char *>(m_masterSecret.constData()))};
    DATA_BLOB outBlob{0, nullptr};
    if (!CryptProtectData(&inBlob, L"Stacja KSeF Vault Secret", &entropyBlob, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return {};
    }
    const QByteArray protectedBytes(reinterpret_cast<const char *>(outBlob.pbData),
                                    static_cast<qsizetype>(outBlob.cbData));
    LocalFree(outBlob.pbData);
    return QStringLiteral("enc:dpapi:v1:") + QString::fromLatin1(protectedBytes.toBase64());
#else
    unsigned char salt[kSaltBytes];
    unsigned char iv[kIvBytes];
    if (RAND_bytes(salt, kSaltBytes) != 1 || RAND_bytes(iv, kIvBytes) != 1)
        return {};

    unsigned char key[kKeyBytes];
    if (PKCS5_PBKDF2_HMAC(m_masterSecret.constData(), m_masterSecret.size(),
                          salt, kSaltBytes, kPbkdf2Iterations, EVP_sha256(),
                          kKeyBytes, key) != 1) {
        return {};
    }

    const QByteArray plain = plaintext.toUtf8();
    QByteArray cipher(plain.size() + 16, Qt::Uninitialized);
    int outLen = 0, finalLen = 0;

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return {};

    bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1
              && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, kIvBytes, nullptr) == 1
              && EVP_EncryptInit_ex(ctx, nullptr, nullptr, key, iv) == 1
              && EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char *>(cipher.data()), &outLen,
                                   reinterpret_cast<const unsigned char *>(plain.constData()), plain.size()) == 1
              && EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char *>(cipher.data()) + outLen, &finalLen) == 1;

    unsigned char tag[kTagBytes];
    if (ok)
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, kTagBytes, tag) == 1;

    EVP_CIPHER_CTX_free(ctx);
    OPENSSL_cleanse(key, sizeof(key));
    if (!ok)
        return {};

    cipher.resize(outLen + finalLen);
    QByteArray packed;
    packed.reserve(kSaltBytes + kIvBytes + kTagBytes + cipher.size());
    packed.append(reinterpret_cast<const char *>(salt), kSaltBytes);
    packed.append(reinterpret_cast<const char *>(iv), kIvBytes);
    packed.append(reinterpret_cast<const char *>(tag), kTagBytes);
    packed.append(cipher);
    return QStringLiteral("enc:v1:") + QString::fromLatin1(packed.toBase64());
#endif
}

QString Vault::decryptSecret(const QString &ciphertext) const {
    if (ciphertext.isEmpty())
        return {};

#ifdef Q_OS_WIN
    if (ciphertext.startsWith(QStringLiteral("enc:dpapi:v1:"))) {
        const QByteArray protectedBytes = QByteArray::fromBase64(ciphertext.mid(13).toLatin1());
        if (protectedBytes.isEmpty())
            return {};
        DATA_BLOB inBlob{static_cast<DWORD>(protectedBytes.size()),
                         reinterpret_cast<BYTE *>(const_cast<char *>(protectedBytes.constData()))};
        DATA_BLOB entropyBlob{static_cast<DWORD>(m_masterSecret.size()),
                              reinterpret_cast<BYTE *>(const_cast<char *>(m_masterSecret.constData()))};
        DATA_BLOB outBlob{0, nullptr};
        if (!CryptUnprotectData(&inBlob, nullptr, &entropyBlob, nullptr, nullptr,
                                CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
            return {};
        }
        const QString decrypted = QString::fromUtf8(reinterpret_cast<const char *>(outBlob.pbData),
                                                    static_cast<qsizetype>(outBlob.cbData));
        OPENSSL_cleanse(outBlob.pbData, outBlob.cbData);
        LocalFree(outBlob.pbData);
        return decrypted;
    }
#endif

    if (!ciphertext.startsWith(QStringLiteral("enc:v1:")))
        return ciphertext;

    const QByteArray packed = QByteArray::fromBase64(ciphertext.mid(7).toLatin1());
    if (packed.size() < kSaltBytes + kIvBytes + kTagBytes)
        return {};

    const auto *salt = reinterpret_cast<const unsigned char *>(packed.constData());
    const auto *iv = salt + kSaltBytes;
    const auto *tag = iv + kIvBytes;
    const auto *cipher = tag + kTagBytes;
    const int cipherLen = packed.size() - (kSaltBytes + kIvBytes + kTagBytes);

    unsigned char key[kKeyBytes];
    if (PKCS5_PBKDF2_HMAC(m_masterSecret.constData(), m_masterSecret.size(),
                          salt, kSaltBytes, kPbkdf2Iterations, EVP_sha256(),
                          kKeyBytes, key) != 1) {
        return {};
    }

    QByteArray plain(cipherLen + 16, Qt::Uninitialized);
    int outLen = 0, finalLen = 0;

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return {};

    bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1
              && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, kIvBytes, nullptr) == 1
              && EVP_DecryptInit_ex(ctx, nullptr, nullptr, key, iv) == 1
              && EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char *>(plain.data()), &outLen,
                                   cipher, cipherLen) == 1
              && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, kTagBytes,
                                     const_cast<unsigned char *>(tag)) == 1
              && EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char *>(plain.data()) + outLen, &finalLen) == 1;

    EVP_CIPHER_CTX_free(ctx);
    OPENSSL_cleanse(key, sizeof(key));
    if (!ok)
        return {};

    plain.resize(outLen + finalLen);
    return QString::fromUtf8(plain);
}

QString Vault::encryptRsaOaepSha256(const QByteArray &plaintext, const QByteArray &publicKeyPem, QString *error) {
    BIO *bio = BIO_new_mem_buf(publicKeyPem.constData(), publicKeyPem.size());
    if (!bio) {
        if (error) *error = QStringLiteral("Failed to allocate OpenSSL BIO");
        return {};
    }

    EVP_PKEY *pkey = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
    if (!pkey) {
        BIO_reset(bio);
        X509 *cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
        if (cert) {
            pkey = X509_get_pubkey(cert);
            X509_free(cert);
        }
    }
    BIO_free(bio);

    if (!pkey) {
        if (error) *error = QStringLiteral("Invalid RSA public key or X.509 certificate PEM");
        return {};
    }

    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(pkey, nullptr);
    size_t outLen = 0;
    bool ok = ctx != nullptr
              && EVP_PKEY_encrypt_init(ctx) > 0
              && EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_OAEP_PADDING) > 0
              && EVP_PKEY_CTX_set_rsa_oaep_md(ctx, EVP_sha256()) > 0
              && EVP_PKEY_CTX_set_rsa_mgf1_md(ctx, EVP_sha256()) > 0
              && EVP_PKEY_encrypt(ctx, nullptr, &outLen,
                                  reinterpret_cast<const unsigned char *>(plaintext.constData()),
                                  static_cast<size_t>(plaintext.size())) > 0;

    QByteArray out;
    if (ok) {
        out.resize(static_cast<qsizetype>(outLen));
        ok = EVP_PKEY_encrypt(ctx, reinterpret_cast<unsigned char *>(out.data()), &outLen,
                              reinterpret_cast<const unsigned char *>(plaintext.constData()),
                              static_cast<size_t>(plaintext.size())) > 0;
        if (ok)
            out.resize(static_cast<qsizetype>(outLen));
    }

    if (ctx) EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(pkey);

    if (!ok) {
        if (error) *error = QStringLiteral("RSA-OAEP SHA-256 encryption failed");
        return {};
    }
    return QString::fromLatin1(out.toBase64());
}

QByteArray Vault::buildAndSignAuthRequest(const QString &challenge, const QString &contextNip,
                                          const QByteArray &certPem, const QByteArray &privateKeyPem,
                                          const QString &keyPassphrase, QString *error) {
    const QString cleanNip = normalizeNip(contextNip);
    if (!validateNip(cleanNip)) {
        if (error) *error = QStringLiteral("Invalid target NIP");
        return {};
    }

    BIO *certBio = BIO_new_mem_buf(certPem.constData(), certPem.size());
    if (!certBio) {
        if (error) *error = QStringLiteral("Failed to read certificate");
        return {};
    }
    X509 *cert = PEM_read_bio_X509(certBio, nullptr, nullptr, nullptr);
    BIO_free(certBio);
    if (!cert) {
        if (error) *error = QStringLiteral("Invalid X.509 certificate PEM");
        return {};
    }

    BIO *keyBio = BIO_new_mem_buf(privateKeyPem.constData(), privateKeyPem.size());
    if (!keyBio) {
        X509_free(cert);
        if (error) *error = QStringLiteral("Failed to read private key");
        return {};
    }
    QByteArray pass = keyPassphrase.toUtf8();
    EVP_PKEY *pkey = PEM_read_bio_PrivateKey(keyBio, nullptr, nullptr,
                                             pass.isEmpty() ? const_cast<char *>("") : pass.data());
    BIO_free(keyBio);
    if (!pkey) {
        X509_free(cert);
        if (error) *error = QStringLiteral("Unable to decrypt private key PEM (check passphrase)");
        return {};
    }

    if (X509_check_private_key(cert, pkey) != 1) {
        EVP_PKEY_free(pkey);
        X509_free(cert);
        if (error) *error = QStringLiteral("Certificate does not match private key");
        return {};
    }

    // Extract DER certificate digest (SHA-256), RFC2253 issuer name, and decimal serial number.
    unsigned char certMd[EVP_MAX_MD_SIZE];
    unsigned int certMdLen = 0;
    X509_digest(cert, EVP_sha256(), certMd, &certMdLen);
    const QString certDigestB64 = QString::fromLatin1(
        QByteArray(reinterpret_cast<const char *>(certMd), static_cast<qsizetype>(certMdLen)).toBase64());

    BIO *issuerBio = BIO_new(BIO_s_mem());
    X509_NAME_print_ex(issuerBio, X509_get_issuer_name(cert), 0, XN_FLAG_RFC2253);
    char *issuerPtr = nullptr;
    const long issuerLen = BIO_get_mem_data(issuerBio, &issuerPtr);
    const QString issuerName = QString::fromUtf8(issuerPtr, static_cast<qsizetype>(issuerLen));
    BIO_free(issuerBio);

    BIGNUM *serialBn = ASN1_INTEGER_to_BN(X509_get0_serialNumber(cert), nullptr);
    char *serialDec = serialBn ? BN_bn2dec(serialBn) : nullptr;
    const QString serialNumber = serialDec ? QString::fromLatin1(serialDec) : QStringLiteral("0");
    if (serialDec) OPENSSL_free(serialDec);
    if (serialBn) BN_free(serialBn);

    // Base64 DER of the X.509 certificate for ds:X509Certificate.
    unsigned char *derBuf = nullptr;
    const int derLen = i2d_X509(cert, &derBuf);
    const QString certBody = (derLen > 0 && derBuf)
                                 ? QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(derBuf), derLen).toBase64())
                                 : stripPemHeaders(certPem);
    if (derBuf) OPENSSL_free(derBuf);
    X509_free(cert);

    // 1. Canonical AuthTokenRequest (enveloped-signature + xml-exc-c14n#).
    const QByteArray canonicalBody = QStringLiteral(
        "<AuthTokenRequest xmlns=\"http://ksef.mf.gov.pl/auth/token/2.0\">"
        "<Challenge>%1</Challenge>"
        "<ContextIdentifier><Nip>%2</Nip></ContextIdentifier>"
        "<SubjectIdentifierType>certificateSubject</SubjectIdentifierType>"
        "</AuthTokenRequest>")
        .arg(challenge.toHtmlEscaped(), cleanNip)
        .toUtf8();
    const QString docDigestB64 = QString::fromLatin1(
        QCryptographicHash::hash(canonicalBody, QCryptographicHash::Sha256).toBase64());

    // 2. Canonical XAdES SignedProperties (xml-exc-c14n#).
    const QString signingTime = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ"));
    const QString signedPropsXml = QStringLiteral(
        "<xades:SignedProperties xmlns:xades=\"http://uri.etsi.org/01903/v1.3.2#\" Id=\"SignedProperties\">"
        "<xades:SignedSignatureProperties>"
        "<xades:SigningTime>%1</xades:SigningTime>"
        "<xades:SigningCertificate>"
        "<xades:Cert>"
        "<xades:CertDigest>"
        "<ds:DigestMethod xmlns:ds=\"http://www.w3.org/2000/09/xmldsig#\" Algorithm=\"http://www.w3.org/2001/04/xmlenc#sha256\"></ds:DigestMethod>"
        "<ds:DigestValue xmlns:ds=\"http://www.w3.org/2000/09/xmldsig#\">%2</ds:DigestValue>"
        "</xades:CertDigest>"
        "<xades:IssuerSerial>"
        "<ds:X509IssuerName xmlns:ds=\"http://www.w3.org/2000/09/xmldsig#\">%3</ds:X509IssuerName>"
        "<ds:X509SerialNumber xmlns:ds=\"http://www.w3.org/2000/09/xmldsig#\">%4</ds:X509SerialNumber>"
        "</xades:IssuerSerial>"
        "</xades:Cert>"
        "</xades:SigningCertificate>"
        "</xades:SignedSignatureProperties>"
        "</xades:SignedProperties>")
        .arg(signingTime, certDigestB64, issuerName.toHtmlEscaped(), serialNumber);
    const QString propsDigestB64 = QString::fromLatin1(
        QCryptographicHash::hash(signedPropsXml.toUtf8(), QCryptographicHash::Sha256).toBase64());

    // 3. Canonical ds:SignedInfo (ECDSA-SHA256 for EC keys, RSA-SHA256 for RSA keys).
    const bool isEc = (EVP_PKEY_base_id(pkey) == EVP_PKEY_EC);
    const QString sigAlg = isEc ? QStringLiteral("http://www.w3.org/2001/04/xmldsig-more#ecdsa-sha256")
                                : QStringLiteral("http://www.w3.org/2001/04/xmldsig-more#rsa-sha256");

    const QByteArray signedInfo = QStringLiteral(
        "<ds:SignedInfo xmlns:ds=\"http://www.w3.org/2000/09/xmldsig#\">"
        "<ds:CanonicalizationMethod Algorithm=\"http://www.w3.org/2001/10/xml-exc-c14n#\"></ds:CanonicalizationMethod>"
        "<ds:SignatureMethod Algorithm=\"%1\"></ds:SignatureMethod>"
        "<ds:Reference Id=\"Reference-0\" URI=\"\">"
        "<ds:Transforms>"
        "<ds:Transform Algorithm=\"http://www.w3.org/2000/09/xmldsig#enveloped-signature\"></ds:Transform>"
        "<ds:Transform Algorithm=\"http://www.w3.org/2001/10/xml-exc-c14n#\"></ds:Transform>"
        "</ds:Transforms>"
        "<ds:DigestMethod Algorithm=\"http://www.w3.org/2001/04/xmlenc#sha256\"></ds:DigestMethod>"
        "<ds:DigestValue>%2</ds:DigestValue>"
        "</ds:Reference>"
        "<ds:Reference Type=\"http://uri.etsi.org/01903#SignedProperties\" URI=\"#SignedProperties\">"
        "<ds:Transforms>"
        "<ds:Transform Algorithm=\"http://www.w3.org/2001/10/xml-exc-c14n#\"></ds:Transform>"
        "</ds:Transforms>"
        "<ds:DigestMethod Algorithm=\"http://www.w3.org/2001/04/xmlenc#sha256\"></ds:DigestMethod>"
        "<ds:DigestValue>%3</ds:DigestValue>"
        "</ds:Reference>"
        "</ds:SignedInfo>")
        .arg(sigAlg, docDigestB64, propsDigestB64)
        .toUtf8();

    EVP_MD_CTX *mdCtx = EVP_MD_CTX_new();
    size_t sigLen = 0;
    bool ok = mdCtx != nullptr
              && EVP_DigestSignInit(mdCtx, nullptr, EVP_sha256(), nullptr, pkey) == 1
              && EVP_DigestSignUpdate(mdCtx, signedInfo.constData(), static_cast<size_t>(signedInfo.size())) == 1
              && EVP_DigestSignFinal(mdCtx, nullptr, &sigLen) == 1;

    QByteArray signature;
    if (ok) {
        signature.resize(static_cast<qsizetype>(sigLen));
        ok = EVP_DigestSignFinal(mdCtx, reinterpret_cast<unsigned char *>(signature.data()), &sigLen) == 1;
        if (ok)
            signature.resize(static_cast<qsizetype>(sigLen));
    }

    const int ecCoordBytes = isEc ? ((EVP_PKEY_bits(pkey) + 7) / 8) : 0;
    if (mdCtx) EVP_MD_CTX_free(mdCtx);
    EVP_PKEY_free(pkey);

    if (!ok) {
        if (error) *error = QStringLiteral("XAdES signature generation failed");
        return {};
    }

    // XMLDSig / XAdES requires raw IEEE P1363 R||S concatenation for ECDSA,
    // whereas OpenSSL EVP_DigestSignFinal outputs ASN.1 DER ECDSA_SIG.
    if (isEc) {
        const unsigned char *p = reinterpret_cast<const unsigned char *>(signature.constData());
        ECDSA_SIG *ecSig = d2i_ECDSA_SIG(nullptr, &p, signature.size());
        if (!ecSig) {
            if (error) *error = QStringLiteral("Failed to decode OpenSSL ECDSA signature");
            return {};
        }
        const BIGNUM *r = nullptr;
        const BIGNUM *s = nullptr;
        ECDSA_SIG_get0(ecSig, &r, &s);
        QByteArray rawRs(ecCoordBytes * 2, 0);
        const int rOk = BN_bn2binpad(r, reinterpret_cast<unsigned char *>(rawRs.data()), ecCoordBytes);
        const int sOk = BN_bn2binpad(s, reinterpret_cast<unsigned char *>(rawRs.data() + ecCoordBytes), ecCoordBytes);
        ECDSA_SIG_free(ecSig);
        if (rOk != ecCoordBytes || sOk != ecCoordBytes) {
            if (error) *error = QStringLiteral("Failed to encode ECDSA R||S signature");
            return {};
        }
        signature = rawRs;
    }

    // Assemble compact enveloped XAdES-BES AuthTokenRequest matching Exc-C14N byte-for-byte.
    const QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<AuthTokenRequest xmlns=\"http://ksef.mf.gov.pl/auth/token/2.0\">"
        "<Challenge>%1</Challenge>"
        "<ContextIdentifier><Nip>%2</Nip></ContextIdentifier>"
        "<SubjectIdentifierType>certificateSubject</SubjectIdentifierType>"
        "<ds:Signature xmlns:ds=\"http://www.w3.org/2000/09/xmldsig#\" Id=\"Signature\">"
        "%3"
        "<ds:SignatureValue>%4</ds:SignatureValue>"
        "<ds:KeyInfo><ds:X509Data><ds:X509Certificate>%5</ds:X509Certificate></ds:X509Data></ds:KeyInfo>"
        "<ds:Object>"
        "<xades:QualifyingProperties xmlns:xades=\"http://uri.etsi.org/01903/v1.3.2#\" Target=\"#Signature\">"
        "%6"
        "</xades:QualifyingProperties>"
        "</ds:Object>"
        "</ds:Signature>"
        "</AuthTokenRequest>")
        .arg(challenge.toHtmlEscaped(), cleanNip, QString::fromUtf8(signedInfo),
             QString::fromLatin1(signature.toBase64()), certBody, signedPropsXml);

    return xml.toUtf8();
}

bool Vault::load(MasterCertificate *cert, QVector<KsefAccount> *accounts, QVector<KsefInvoice> *invoices,
                 bool *onboardingCompleted, QString *error) const {
    QFile file(m_storagePath);
    if (!file.exists()) {
        if (onboardingCompleted) *onboardingCompleted = false;
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = parseError.errorString();
        return false;
    }

    const QJsonObject root = doc.object();
    if (onboardingCompleted)
        *onboardingCompleted = root.value("onboardingCompleted").toBool(false);
    if (cert) {
        const QJsonObject c = root.value("masterCertificate").toObject();
        cert->configured = c.value("configured").toBool(false);
        cert->label = c.value("label").toString();
        cert->ownerNip = c.value("ownerNip").toString();
        cert->certPem = c.value("certPem").toString();
        cert->encryptedKeyPem = c.value("encryptedKeyPem").toString();
        cert->encryptedKeyPassphrase = c.value("encryptedKeyPassphrase").toString();
        cert->expiryDate = QDate::fromString(c.value("expiryDate").toString(), Qt::ISODate);
        cert->fingerprintSha256 = c.value("fingerprintSha256").toString();
    }

    if (accounts) {
        accounts->clear();
        for (const QJsonValue &val : root.value("accounts").toArray()) {
            const QJsonObject o = val.toObject();
            KsefAccount a;
            a.id = o.value("id").toString();
            a.name = o.value("name").toString();
            a.nip = o.value("nip").toString();
            a.authMode = o.value("authMode").toString("master_cert");
            a.environment = o.value("environment").toString("demo");
            a.encryptedToken = o.value("encryptedToken").toString();
            a.expiryDate = QDate::fromString(o.value("expiryDate").toString(), Qt::ISODate);
            a.status = o.value("status").toString("idle");
            a.lastSync = QDateTime::fromString(o.value("lastSync").toString(), Qt::ISODate);
            a.lastError = o.value("lastError").toString();
            accounts->push_back(a);
        }
    }

    if (invoices) {
        invoices->clear();
        for (const QJsonValue &val : root.value("invoices").toArray()) {
            const QJsonObject o = val.toObject();
            KsefInvoice inv;
            inv.ksefNumber = o.value("ksefNumber").toString();
            inv.accountId = o.value("accountId").toString();
            inv.accountName = o.value("accountName").toString();
            inv.accountNip = o.value("accountNip").toString();
            inv.invoiceNumber = o.value("invoiceNumber").toString();
            inv.issueDate = o.value("issueDate").toString();
            inv.dueDate = o.value("dueDate").toString();
            inv.sellerName = o.value("sellerName").toString();
            inv.sellerNip = o.value("sellerNip").toString();
            inv.buyerName = o.value("buyerName").toString();
            inv.buyerNip = o.value("buyerNip").toString();
            inv.netAmount = o.value("netAmount").toDouble();
            inv.vatAmount = o.value("vatAmount").toDouble();
            inv.grossAmount = o.value("grossAmount").toDouble();
            inv.currency = o.value("currency").toString("PLN");
            inv.bankAccount = o.value("bankAccount").toString();
            inv.direction = o.value("direction").toString("cost");
            inv.status = o.value("status").toString("new");
            inv.rawXml = o.value("rawXml").toString();
            inv.upoReference = o.value("upoReference").toString();
            inv.upoTimestamp = o.value("upoTimestamp").toString();
            inv.upoHash = o.value("upoHash").toString();
            inv.upoXml = o.value("upoXml").toString();
            for (const QJsonValue &lv : o.value("lines").toArray()) {
                const QJsonObject lo = lv.toObject();
                InvoiceLine line;
                line.number = lo.value("number").toInt();
                line.name = lo.value("name").toString();
                line.unit = lo.value("unit").toString();
                line.quantity = lo.value("quantity").toDouble();
                line.unitNetPrice = lo.value("unitNetPrice").toDouble();
                line.netAmount = lo.value("netAmount").toDouble();
                line.vatRate = lo.value("vatRate").toString();
                inv.lines.push_back(line);
            }
            for (const QJsonValue &nv : o.value("additionalNotes").toArray()) {
                const QJsonObject no = nv.toObject();
                AdditionalNote note;
                note.lineNumber = no.value("lineNumber").toInt();
                note.key = no.value("key").toString();
                note.value = no.value("value").toString();
                if (!note.key.isEmpty() || !note.value.isEmpty())
                    inv.additionalNotes.push_back(note);
            }
            invoices->push_back(inv);
        }
    }

    return true;
}

bool Vault::save(const MasterCertificate &cert, const QVector<KsefAccount> &accounts,
                 const QVector<KsefInvoice> &invoices, bool onboardingCompleted, QString *error) const {
    const QFileInfo info(m_storagePath);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error) *error = QStringLiteral("Unable to create vault directory");
        return false;
    }

    QJsonObject certObj;
    certObj["configured"] = cert.configured;
    certObj["label"] = cert.label;
    certObj["ownerNip"] = cert.ownerNip;
    certObj["certPem"] = cert.certPem;
    certObj["encryptedKeyPem"] = cert.encryptedKeyPem;
    certObj["encryptedKeyPassphrase"] = cert.encryptedKeyPassphrase;
    certObj["expiryDate"] = cert.expiryDate.isValid() ? cert.expiryDate.toString(Qt::ISODate) : QString();
    certObj["fingerprintSha256"] = cert.fingerprintSha256;

    QJsonArray accArr;
    for (const KsefAccount &a : accounts) {
        QJsonObject o;
        o["id"] = a.id;
        o["name"] = a.name;
        o["nip"] = a.nip;
        o["authMode"] = a.authMode;
        o["environment"] = a.environment;
        o["encryptedToken"] = a.encryptedToken;
        o["expiryDate"] = a.expiryDate.isValid() ? a.expiryDate.toString(Qt::ISODate) : QString();
        o["status"] = a.status;
        o["lastSync"] = a.lastSync.isValid() ? a.lastSync.toString(Qt::ISODate) : QString();
        o["lastError"] = a.lastError;
        accArr.append(o);
    }

    QJsonArray invArr;
    for (const KsefInvoice &inv : invoices) {
        QJsonObject o;
        o["ksefNumber"] = inv.ksefNumber;
        o["accountId"] = inv.accountId;
        o["accountName"] = inv.accountName;
        o["accountNip"] = inv.accountNip;
        o["invoiceNumber"] = inv.invoiceNumber;
        o["issueDate"] = inv.issueDate;
        o["dueDate"] = inv.dueDate;
        o["sellerName"] = inv.sellerName;
        o["sellerNip"] = inv.sellerNip;
        o["buyerName"] = inv.buyerName;
        o["buyerNip"] = inv.buyerNip;
        o["netAmount"] = inv.netAmount;
        o["vatAmount"] = inv.vatAmount;
        o["grossAmount"] = inv.grossAmount;
        o["currency"] = inv.currency;
        o["bankAccount"] = inv.bankAccount;
        o["direction"] = inv.direction;
        o["status"] = inv.status;
        o["rawXml"] = inv.rawXml;
        o["upoReference"] = inv.upoReference;
        o["upoTimestamp"] = inv.upoTimestamp;
        o["upoHash"] = inv.upoHash;
        o["upoXml"] = inv.upoXml;
        QJsonArray linesArr;
        for (const InvoiceLine &l : inv.lines) {
            QJsonObject lo;
            lo["number"] = l.number;
            lo["name"] = l.name;
            lo["unit"] = l.unit;
            lo["quantity"] = l.quantity;
            lo["unitNetPrice"] = l.unitNetPrice;
            lo["netAmount"] = l.netAmount;
            lo["vatRate"] = l.vatRate;
            linesArr.append(lo);
        }
        o["lines"] = linesArr;
        QJsonArray notesArr;
        for (const AdditionalNote &n : inv.additionalNotes) {
            QJsonObject no;
            no["lineNumber"] = n.lineNumber;
            no["key"] = n.key;
            no["value"] = n.value;
            notesArr.append(no);
        }
        o["additionalNotes"] = notesArr;
        invArr.append(o);
    }

    QJsonObject root;
    root["version"] = 1;
    root["onboardingCompleted"] = onboardingCompleted;
    root["masterCertificate"] = certObj;
    root["accounts"] = accArr;
    root["invoices"] = invArr;

    // Atomic save with no direct-write fallback so a failing write never truncates the vault.
    QSaveFile file(m_storagePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}
