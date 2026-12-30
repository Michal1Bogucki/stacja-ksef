#pragma once

#include <QImage>
#include <QString>
#include "vault.h"

// Zero-dependency ISO/IEC 18004 QR Code encoder (Versions 1-10, Byte mode,
// Error Correction Level M) and official KSeF 2.0 KOD I verification URL builder.
class QrCode {
public:
    // Builds the official Polish KSeF 2.0 KOD I verification URL:
    // https://qr.ksef.mf.gov.pl/invoice/{SellerNIP}/{dd-MM-yyyy}/{SHA-256-Base64Url}
    static QString buildKsefVerificationUrl(const KsefInvoice &invoice,
                                            const QString &environment = QStringLiteral("prod"));

    // Renders text as a crisp monochrome QImage with a 4-module quiet zone.
    static QImage renderImage(const QString &text, int scale = 6);

    // Renders text as a Base64 data URI ("data:image/png;base64,...") for HTML/PDF/Print.
    static QString renderPngDataUri(const QString &text, int scale = 6);
};
