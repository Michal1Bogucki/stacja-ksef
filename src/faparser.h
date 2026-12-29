#pragma once

#include <QString>
#include "vault.h"

// Parses Polish KSeF FA(2)/FA(3) invoice XML and UPO confirmation XML,
// and generates a clean human-readable HTML preview for printing/export.
class FaParser {
public:
    static bool parseFaXml(const QString &xml, KsefInvoice *out, QString *error = nullptr);
    static bool parseUpoXml(const QString &xml, KsefInvoice *out, QString *error = nullptr);
    static QString renderInvoiceHtml(const KsefInvoice &invoice, const QString &language = QStringLiteral("pl"));
    static QString renderInvoicePrintHtml(const KsefInvoice &invoice, const QString &language = QStringLiteral("pl"));
    static QString prettyPrintXml(const QString &xml);
};
