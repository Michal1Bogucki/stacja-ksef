#include "faparser.h"

#include <QDomDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include "qrcode.h"

namespace {

QString formatMoney(double value, const QString &currency, const QString &language) {
    const QLocale locale(language.startsWith(QStringLiteral("pl")) ? QLocale::Polish : QLocale::English);
    return locale.toString(value, 'f', 2) + QStringLiteral(" ") + currency;
}

struct SettlementItem {
    double amount = 0.0;
    QString reason;
};

struct PartyDetails {
    QString name;
    QString nip;
    QString address;
    QString correspAddress;
    QString clientNumber;
    QString role;
};

struct ExtendedFaDetails {
    QString formCode;
    QString invoiceType;
    QString saleDate; // P_6
    PartyDetails seller;
    PartyDetails buyer;
    QVector<PartyDetails> thirdParties;
    QString paymentMethod;
    QString bankName;
    QVector<SettlementItem> charges;    // Obciazenia
    QVector<SettlementItem> deductions; // Odliczenia
    double chargesSum = 0.0;
    double deductionsSum = 0.0;
    bool hasAmountDue = false;
    double amountDue = 0.0;             // DoZaplaty
    bool hasAmountToSettle = false;
    double amountToSettle = 0.0;        // DoRozliczenia
    QVector<double> lineVatAmounts;     // P_11Vat per FaWiersz
    QVector<double> lineGrossAmounts;   // P_11A per FaWiersz
    QString krs;
    QString regon;
    QString bdo;
    QStringList footerNotes;
};

QString paymentMethodLabel(const QString &code, bool pl) {
    if (code == QStringLiteral("1")) return pl ? QStringLiteral("Gotówka") : QStringLiteral("Cash");
    if (code == QStringLiteral("2")) return pl ? QStringLiteral("Karta") : QStringLiteral("Card");
    if (code == QStringLiteral("3")) return pl ? QStringLiteral("Bon") : QStringLiteral("Voucher");
    if (code == QStringLiteral("4")) return pl ? QStringLiteral("Czek") : QStringLiteral("Cheque");
    if (code == QStringLiteral("5")) return pl ? QStringLiteral("Kredyt") : QStringLiteral("Credit");
    if (code == QStringLiteral("6")) return pl ? QStringLiteral("Przelew") : QStringLiteral("Bank transfer");
    if (code == QStringLiteral("7")) return pl ? QStringLiteral("Płatność mobilna") : QStringLiteral("Mobile payment");
    return code;
}

QString thirdPartyRoleLabel(const QString &role, bool pl) {
    if (role == QStringLiteral("1")) return pl ? QStringLiteral("Faktor") : QStringLiteral("Factor");
    if (role == QStringLiteral("2")) return pl ? QStringLiteral("Odbiorca") : QStringLiteral("Recipient");
    if (role == QStringLiteral("3")) return pl ? QStringLiteral("Podmiot pierwotny") : QStringLiteral("Original entity");
    if (role == QStringLiteral("4")) return pl ? QStringLiteral("Dodatkowy nabywca") : QStringLiteral("Additional buyer");
    if (role == QStringLiteral("5")) return pl ? QStringLiteral("Wystawca faktury") : QStringLiteral("Invoice issuer");
    if (role == QStringLiteral("6")) return pl ? QStringLiteral("Dokonujący płatności") : QStringLiteral("Payer");
    if (role == QStringLiteral("7")) return pl ? QStringLiteral("JST - wystawca") : QStringLiteral("JST issuer");
    if (role == QStringLiteral("8")) return pl ? QStringLiteral("JST - odbiorca") : QStringLiteral("JST recipient");
    if (role == QStringLiteral("9")) return pl ? QStringLiteral("Członek grupy VAT - wystawca") : QStringLiteral("VAT group issuer");
    if (role == QStringLiteral("10")) return pl ? QStringLiteral("Członek grupy VAT - odbiorca") : QStringLiteral("VAT group recipient");
    return pl ? QStringLiteral("Podmiot 3") : QStringLiteral("Third party");
}

void appendAddressPart(QString *target, const QString &part) {
    const QString cleaned = part.simplified();
    if (cleaned.isEmpty())
        return;
    if (!target->isEmpty())
        *target += QStringLiteral(", ");
    *target += cleaned;
}

ExtendedFaDetails parseExtendedDetails(const QString &xml) {
    ExtendedFaDetails ext;
    if (xml.trimmed().isEmpty())
        return ext;

    QXmlStreamReader reader(xml);
    QStringList stack;
    PartyDetails currentThird;
    SettlementItem currentItem;
    double curLineVat = -1.0;
    double curLineGross = -1.0;
    bool inPodmiot1 = false, inPodmiot2 = false, inPodmiot3 = false;
    bool inAdres = false, inAdresKoresp = false;
    bool inFaWiersz = false, inObciazenia = false, inOdliczenia = false;
    bool inStopka = false;

    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString tag = reader.name().toString();
            stack.push_back(tag);
            if (tag == QStringLiteral("KodFormularza")) {
                const QString sys = reader.attributes().value(QStringLiteral("kodSystemowy")).toString();
                if (!sys.isEmpty())
                    ext.formCode = sys;
            } else if (tag == QStringLiteral("Podmiot1")) {
                inPodmiot1 = true;
            } else if (tag == QStringLiteral("Podmiot2")) {
                inPodmiot2 = true;
            } else if (tag == QStringLiteral("Podmiot3")) {
                inPodmiot3 = true;
                currentThird = PartyDetails{};
            } else if (tag == QStringLiteral("Adres")) {
                inAdres = true;
            } else if (tag == QStringLiteral("AdresKoresp")) {
                inAdresKoresp = true;
            } else if (tag == QStringLiteral("FaWiersz")) {
                inFaWiersz = true;
                curLineVat = -1.0;
                curLineGross = -1.0;
            } else if (tag == QStringLiteral("Obciazenia")) {
                inObciazenia = true;
                currentItem = SettlementItem{};
            } else if (tag == QStringLiteral("Odliczenia")) {
                inOdliczenia = true;
                currentItem = SettlementItem{};
            } else if (tag == QStringLiteral("Stopka")) {
                inStopka = true;
            }
        } else if (token == QXmlStreamReader::Characters && !reader.isWhitespace()) {
            const QString text = reader.text().toString().simplified();
            const QString tag = stack.isEmpty() ? QString() : stack.last();

            if (inPodmiot1) {
                if (tag == QStringLiteral("NIP")) ext.seller.nip = text;
                else if (tag == QStringLiteral("Nazwa")) ext.seller.name = text;
                else if (inAdres && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressPart(&ext.seller.address, text);
            } else if (inPodmiot2) {
                if (tag == QStringLiteral("NIP")) ext.buyer.nip = text;
                else if (tag == QStringLiteral("Nazwa")) ext.buyer.name = text;
                else if (tag == QStringLiteral("NrKlienta")) ext.buyer.clientNumber = text;
                else if (inAdres && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressPart(&ext.buyer.address, text);
                else if (inAdresKoresp && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressPart(&ext.buyer.correspAddress, text);
            } else if (inPodmiot3) {
                if (tag == QStringLiteral("NIP")) currentThird.nip = text;
                else if (tag == QStringLiteral("Nazwa")) currentThird.name = text;
                else if (tag == QStringLiteral("NrKlienta")) currentThird.clientNumber = text;
                else if (tag == QStringLiteral("Rola")) currentThird.role = text;
                else if (inAdres && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressPart(&currentThird.address, text);
            } else if (inFaWiersz) {
                if (tag == QStringLiteral("P_11Vat")) curLineVat = text.toDouble();
                else if (tag == QStringLiteral("P_11A")) curLineGross = text.toDouble();
            } else if (inObciazenia || inOdliczenia) {
                if (tag == QStringLiteral("Kwota")) currentItem.amount = text.toDouble();
                else if (tag == QStringLiteral("Powod")) currentItem.reason = text;
            } else if (inStopka) {
                if (tag == QStringLiteral("KRS")) ext.krs = text;
                else if (tag == QStringLiteral("REGON")) ext.regon = text;
                else if (tag == QStringLiteral("BDO")) ext.bdo = text;
                else if (tag == QStringLiteral("StopkaFaktury") && !text.isEmpty()) ext.footerNotes.push_back(text);
            } else {
                if (tag == QStringLiteral("P_6")) ext.saleDate = text;
                else if (tag == QStringLiteral("RodzajFaktury")) ext.invoiceType = text;
                else if (tag == QStringLiteral("FormaPlatnosci")) ext.paymentMethod = text;
                else if (tag == QStringLiteral("NazwaBanku") && ext.bankName.isEmpty()) ext.bankName = text;
                else if (tag == QStringLiteral("SumaObciazen")) ext.chargesSum = text.toDouble();
                else if (tag == QStringLiteral("SumaOdliczen")) ext.deductionsSum = text.toDouble();
                else if (tag == QStringLiteral("DoZaplaty")) { ext.hasAmountDue = true; ext.amountDue = text.toDouble(); }
                else if (tag == QStringLiteral("DoRozliczenia")) { ext.hasAmountToSettle = true; ext.amountToSettle = text.toDouble(); }
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QString tag = reader.name().toString();
            if (tag == QStringLiteral("Podmiot1")) inPodmiot1 = false;
            else if (tag == QStringLiteral("Podmiot2")) inPodmiot2 = false;
            else if (tag == QStringLiteral("Podmiot3")) {
                inPodmiot3 = false;
                if (!currentThird.name.isEmpty() || !currentThird.nip.isEmpty())
                    ext.thirdParties.push_back(currentThird);
            } else if (tag == QStringLiteral("Adres")) inAdres = false;
            else if (tag == QStringLiteral("AdresKoresp")) inAdresKoresp = false;
            else if (tag == QStringLiteral("FaWiersz")) {
                inFaWiersz = false;
                ext.lineVatAmounts.push_back(curLineVat);
                ext.lineGrossAmounts.push_back(curLineGross);
            } else if (tag == QStringLiteral("Obciazenia")) {
                inObciazenia = false;
                ext.charges.push_back(currentItem);
            } else if (tag == QStringLiteral("Odliczenia")) {
                inOdliczenia = false;
                ext.deductions.push_back(currentItem);
            } else if (tag == QStringLiteral("Stopka")) inStopka = false;
            if (!stack.isEmpty())
                stack.pop_back();
        }
    }
    return ext;
}

} // namespace

bool FaParser::parseFaXml(const QString &xml, KsefInvoice *out, QString *error) {
    if (!out || xml.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Empty FA XML");
        return false;
    }

    QXmlStreamReader reader(xml);
    QStringList stack;
    InvoiceLine currentLine;
    AdditionalNote currentNote;
    bool inPodmiot1 = false;
    bool inPodmiot2 = false;
    bool inFaWiersz = false;
    bool inDodatkowyOpis = false;
    bool inTerminOpis = false;
    bool foundFaktura = false;
    double netSum = 0.0;
    double vatSum = 0.0;
    QString terminOpisParts;

    out->lines.clear();
    out->additionalNotes.clear();

    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString tag = reader.name().toString();
            stack.push_back(tag);
            if (tag == QStringLiteral("Faktura"))
                foundFaktura = true;
            else if (tag == QStringLiteral("Podmiot1"))
                inPodmiot1 = true;
            else if (tag == QStringLiteral("Podmiot2"))
                inPodmiot2 = true;
            else if (tag == QStringLiteral("FaWiersz")) {
                inFaWiersz = true;
                currentLine = InvoiceLine{};
            } else if (tag == QStringLiteral("DodatkowyOpis")) {
                inDodatkowyOpis = true;
                currentNote = AdditionalNote{};
            } else if (tag == QStringLiteral("TerminOpis")) {
                inTerminOpis = true;
                terminOpisParts.clear();
            }
        } else if (token == QXmlStreamReader::Characters && !reader.isWhitespace()) {
            const QString text = reader.text().toString().trimmed();
            const QString tag = stack.isEmpty() ? QString() : stack.last();

            if (inPodmiot1) {
                if (tag == QStringLiteral("NIP"))
                    out->sellerNip = text;
                else if (tag == QStringLiteral("Nazwa"))
                    out->sellerName = text;
            } else if (inPodmiot2) {
                if (tag == QStringLiteral("NIP"))
                    out->buyerNip = text;
                else if (tag == QStringLiteral("Nazwa"))
                    out->buyerName = text;
            } else if (inFaWiersz) {
                if (tag == QStringLiteral("NrWierszaFa"))
                    currentLine.number = text.toInt();
                else if (tag == QStringLiteral("P_7"))
                    currentLine.name = text;
                else if (tag == QStringLiteral("P_8A"))
                    currentLine.unit = text;
                else if (tag == QStringLiteral("P_8B"))
                    currentLine.quantity = text.toDouble();
                else if (tag == QStringLiteral("P_9A") || (tag == QStringLiteral("P_9B") && currentLine.unitNetPrice == 0.0))
                    currentLine.unitNetPrice = text.toDouble();
                else if (tag == QStringLiteral("P_11") || (tag == QStringLiteral("P_11A") && currentLine.netAmount == 0.0))
                    currentLine.netAmount = text.toDouble();
                else if (tag == QStringLiteral("P_12"))
                    currentLine.vatRate = text;
            } else if (inDodatkowyOpis) {
                if (tag == QStringLiteral("NrWiersza"))
                    currentNote.lineNumber = text.toInt();
                else if (tag == QStringLiteral("Klucz"))
                    currentNote.key = text;
                else if (tag == QStringLiteral("Wartosc"))
                    currentNote.value = text;
            } else if (inTerminOpis) {
                if (!terminOpisParts.isEmpty())
                    terminOpisParts += QStringLiteral(" ");
                terminOpisParts += text;
            } else {
                if (tag == QStringLiteral("KodWaluty"))
                    out->currency = text;
                else if (tag == QStringLiteral("P_1"))
                    out->issueDate = text;
                else if (tag == QStringLiteral("P_2"))
                    out->invoiceNumber = text;
                else if (tag.startsWith(QStringLiteral("P_13_")))
                    netSum += text.toDouble();
                else if (tag.startsWith(QStringLiteral("P_14_")))
                    vatSum += text.toDouble();
                else if (tag == QStringLiteral("P_15"))
                    out->grossAmount = text.toDouble();
                else if (tag == QStringLiteral("Termin") && out->dueDate.isEmpty())
                    out->dueDate = text;
                else if (tag == QStringLiteral("NrRB") && out->bankAccount.isEmpty())
                    out->bankAccount = text;
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QString tag = reader.name().toString();
            if (tag == QStringLiteral("Podmiot1"))
                inPodmiot1 = false;
            else if (tag == QStringLiteral("Podmiot2"))
                inPodmiot2 = false;
            else if (tag == QStringLiteral("FaWiersz")) {
                inFaWiersz = false;
                out->lines.push_back(currentLine);
            } else if (tag == QStringLiteral("DodatkowyOpis")) {
                inDodatkowyOpis = false;
                if (!currentNote.key.isEmpty() || !currentNote.value.isEmpty())
                    out->additionalNotes.push_back(currentNote);
            } else if (tag == QStringLiteral("TerminOpis")) {
                inTerminOpis = false;
                if (out->dueDate.isEmpty() && !terminOpisParts.isEmpty())
                    out->dueDate = terminOpisParts;
            }
            if (!stack.isEmpty())
                stack.pop_back();
        }
    }

    if (reader.hasError() || !foundFaktura) {
        if (error) *error = reader.hasError() ? reader.errorString() : QStringLiteral("Not a valid KSeF FA XML");
        return false;
    }

    if (netSum > 0.0)
        out->netAmount = netSum;
    if (vatSum > 0.0 || netSum > 0.0)
        out->vatAmount = vatSum;
    out->rawXml = xml;
    return true;
}

bool FaParser::parseUpoXml(const QString &xml, KsefInvoice *out, QString *error) {
    if (!out || xml.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Empty UPO XML");
        return false;
    }

    QXmlStreamReader reader(xml);
    QString currentTag;
    bool foundUpo = false;

    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            currentTag = reader.name().toString();
            if (currentTag == QStringLiteral("Potwierdzenie"))
                foundUpo = true;
        } else if (token == QXmlStreamReader::Characters && !reader.isWhitespace()) {
            const QString text = reader.text().toString().trimmed();
            if (currentTag == QStringLiteral("NumerReferencyjnySesji"))
                out->upoReference = text;
            else if (currentTag == QStringLiteral("NumerKSeFDokumentu") && out->ksefNumber.isEmpty())
                out->ksefNumber = text;
            else if (currentTag == QStringLiteral("DataPrzeslaniaDokumentu"))
                out->upoTimestamp = text;
            else if (currentTag == QStringLiteral("SkrotDokumentu"))
                out->upoHash = text;
        }
    }

    if (reader.hasError() || !foundUpo) {
        if (error) *error = reader.hasError() ? reader.errorString() : QStringLiteral("Not a valid UPO XML");
        return false;
    }
    out->upoXml = xml;
    return true;
}

QString FaParser::prettyPrintXml(const QString &xml) {
    QDomDocument doc;
    if (!doc.setContent(xml))
        return xml;
    return doc.toString(2);
}

QString FaParser::renderInvoiceHtml(const KsefInvoice &inv, const QString &language) {
    const bool pl = language.startsWith(QStringLiteral("pl"));
    const QString title = pl ? QStringLiteral("Faktura ustrukturyzowana KSeF") : QStringLiteral("KSeF Structured Invoice");
    const QString lblNumber = pl ? QStringLiteral("Numer faktury") : QStringLiteral("Invoice Number");
    const QString lblKsef = pl ? QStringLiteral("Numer KSeF") : QStringLiteral("KSeF Number");
    const QString lblIssue = pl ? QStringLiteral("Data wystawienia") : QStringLiteral("Issue Date");
    const QString lblDue = pl ? QStringLiteral("Termin płatności") : QStringLiteral("Due Date");
    const QString lblSeller = pl ? QStringLiteral("Sprzedawca (Podmiot1)") : QStringLiteral("Seller (Podmiot1)");
    const QString lblBuyer = pl ? QStringLiteral("Nabywca (Podmiot2)") : QStringLiteral("Buyer (Podmiot2)");
    const QString lblBank = pl ? QStringLiteral("Rachunek bankowy") : QStringLiteral("Bank Account");
    const QString lblLp = pl ? QStringLiteral("Lp.") : QStringLiteral("#");
    const QString lblName = pl ? QStringLiteral("Nazwa towaru / usługi") : QStringLiteral("Description");
    const QString lblQty = pl ? QStringLiteral("Ilość") : QStringLiteral("Qty");
    const QString lblUnit = pl ? QStringLiteral("Jm.") : QStringLiteral("Unit");
    const QString lblUnitPrice = pl ? QStringLiteral("Cena netto") : QStringLiteral("Unit Net");
    const QString lblNet = pl ? QStringLiteral("Wartość netto") : QStringLiteral("Net");
    const QString lblVat = pl ? QStringLiteral("Stawka VAT") : QStringLiteral("VAT");
    const QString lblSummaryNet = pl ? QStringLiteral("Razem netto") : QStringLiteral("Total Net");
    const QString lblSummaryVat = pl ? QStringLiteral("Razem VAT") : QStringLiteral("Total VAT");
    const QString lblSummaryGross = pl ? QStringLiteral("Do zapłaty brutto") : QStringLiteral("Total Gross");

    QString rows;
    for (const InvoiceLine &l : inv.lines) {
        rows += QStringLiteral(
            "<tr><td>%1</td><td>%2</td><td class=\"num\">%3</td><td>%4</td>"
            "<td class=\"num\">%5</td><td class=\"num\">%6</td><td class=\"num\">%7%</td></tr>\n")
            .arg(l.number)
            .arg(l.name.toHtmlEscaped())
            .arg(QString::number(l.quantity, 'f', 2))
            .arg(l.unit.toHtmlEscaped())
            .arg(formatMoney(l.unitNetPrice, inv.currency, language))
            .arg(formatMoney(l.netAmount, inv.currency, language))
            .arg(l.vatRate.toHtmlEscaped());
    }

    // Extract DodatkowyOpis from rawXml if this cached invoice predates note storage.
    QVector<AdditionalNote> notes = inv.additionalNotes;
    if (notes.isEmpty() && !inv.rawXml.isEmpty()) {
        KsefInvoice tmp;
        if (parseFaXml(inv.rawXml, &tmp))
            notes = tmp.additionalNotes;
    }

    QString notesHtml;
    if (!notes.isEmpty()) {
        const QString lblNotes = pl ? QStringLiteral("Dodatkowy opis") : QStringLiteral("Additional information");
        const QString lblRow = pl ? QStringLiteral("Poz.") : QStringLiteral("Row");
        notesHtml += QStringLiteral("<div class=\"box\" style=\"margin-top:20px\"><h2>%1</h2><table><tbody>").arg(lblNotes);
        for (const AdditionalNote &n : notes) {
            const QString keyText = n.lineNumber > 0
                                        ? QStringLiteral("%1 (%2 %3)").arg(n.key.toHtmlEscaped(), lblRow).arg(n.lineNumber)
                                        : n.key.toHtmlEscaped();
            notesHtml += QStringLiteral("<tr><td style=\"width:26%;font-weight:600;vertical-align:top\">%1</td><td>%2</td></tr>\n")
                             .arg(keyText, n.value.toHtmlEscaped());
        }
        notesHtml += QStringLiteral("</tbody></table></div>\n");
    }

    // Official Polish KSeF 2.0 verification QR code (KOD I) with KSeF number underneath.
    QString qrHtml;
    if (!inv.ksefNumber.isEmpty() && !inv.sellerNip.isEmpty()) {
        const QString qrUrl = QrCode::buildKsefVerificationUrl(inv);
        const QString qrUri = QrCode::renderPngDataUri(qrUrl, 5);
        if (!qrUri.isEmpty()) {
            const QString lblQr = pl ? QStringLiteral("Numer KSeF") : QStringLiteral("KSeF Number");
            qrHtml = QStringLiteral(
                "<div style=\"margin-top:22px;display:inline-block;text-align:center;border:1px solid #d4d4d8;border-radius:6px;padding:10px 14px\">"
                "<div style=\"font-size:11px;font-weight:700;margin-bottom:4px\">%1</div>"
                "<img src=\"%2\" width=\"145\" height=\"145\" alt=\"KSeF QR\" style=\"display:block;margin:0 auto\">"
                "<div style=\"font-family:monospace;font-size:10px;margin-top:4px;max-width:160px;word-break:break-all\">%3</div>"
                "</div>\n")
                .arg(lblQr, qrUri, inv.ksefNumber.toHtmlEscaped());
        }
    }

    return QStringLiteral(
        "<!DOCTYPE html>\n<html lang=\"%1\"><head><meta charset=\"utf-8\">\n"
        "<title>%2 - %3</title>\n"
        "<style>\n"
        "body{font-family:system-ui,-apple-system,sans-serif;color:#111;max-width:860px;margin:32px auto;padding:0 20px;line-height:1.45}\n"
        "header{display:flex;justify-content:space-between;border-bottom:2px solid #222;padding-bottom:14px;margin-bottom:20px}\n"
        "h1{font-size:20px;margin:0 0 6px 0}\n"
        ".meta{font-size:13px;color:#444}\n"
        ".parties{display:grid;grid-template-columns:1fr 1fr;gap:20px;margin-bottom:22px}\n"
        ".box{border:1px solid #d4d4d8;border-radius:6px;padding:12px 14px}\n"
        ".box h2{font-size:12px;text-transform:uppercase;color:#555;margin:0 0 6px 0}\n"
        "table{width:100%%;border-collapse:collapse;margin-bottom:20px;font-size:13px}\n"
        "th,td{border:1px solid #d4d4d8;padding:8px 10px;text-align:left}\n"
        "th{background:#f4f4f5}\n"
        ".num{text-align:right;white-space:nowrap}\n"
        ".totals{margin-left:auto;width:300px;font-size:14px}\n"
        ".totals div{display:flex;justify-content:space-between;padding:5px 0;border-bottom:1px solid #e4e4e7}\n"
        ".totals .gross{font-weight:700;font-size:16px;border-bottom:2px solid #111}\n"
        "</style></head><body>\n"
        "<header><div><h1>%2</h1><div class=\"meta\">%4: <b>%3</b><br>%5: <code>%6</code></div></div>\n"
        "<div class=\"meta\" style=\"text-align:right\">%7: <b>%8</b><br>%9: <b>%10</b></div></header>\n"
        "<div class=\"parties\">\n"
        "  <div class=\"box\"><h2>%11</h2><b>%12</b><br>NIP: %13</div>\n"
        "  <div class=\"box\"><h2>%14</h2><b>%15</b><br>NIP: %16</div>\n"
        "</div>\n"
        "<div class=\"meta\" style=\"margin-bottom:16px\">%17: <code>%18</code></div>\n"
        "<table><thead><tr><th>%19</th><th>%20</th><th class=\"num\">%21</th><th>%22</th>"
        "<th class=\"num\">%23</th><th class=\"num\">%24</th><th class=\"num\">%25</th></tr></thead>\n"
        "<tbody>%26</tbody></table>\n"
        "<div class=\"totals\">"
        "<div><span>%27</span><span>%28</span></div>"
        "<div><span>%29</span><span>%30</span></div>"
        "<div class=\"gross\"><span>%31</span><span>%32</span></div>"
        "</div>%33%34</body></html>\n")
        .arg(pl ? QStringLiteral("pl") : QStringLiteral("en"),
             title, inv.invoiceNumber.toHtmlEscaped(),
             lblNumber, lblKsef, inv.ksefNumber.toHtmlEscaped(),
             lblIssue, inv.issueDate.toHtmlEscaped(),
             lblDue, inv.dueDate.toHtmlEscaped(),
             lblSeller, inv.sellerName.toHtmlEscaped(), inv.sellerNip.toHtmlEscaped(),
             lblBuyer, inv.buyerName.toHtmlEscaped(), inv.buyerNip.toHtmlEscaped(),
             lblBank, inv.bankAccount.toHtmlEscaped(),
             lblLp, lblName, lblQty, lblUnit, lblUnitPrice, lblNet, lblVat, rows,
             lblSummaryNet, formatMoney(inv.netAmount, inv.currency, language),
             lblSummaryVat, formatMoney(inv.vatAmount, inv.currency, language),
             lblSummaryGross, formatMoney(inv.grossAmount, inv.currency, language),
             notesHtml, qrHtml);
}

QString FaParser::renderInvoicePrintHtml(const KsefInvoice &inv, const QString &language) {
    // Table-based HTML4 layout for QTextDocument (PDF export & native printing),
    // since Qt's rich-text engine does not support CSS Flexbox or Grid.
    const bool pl = language.startsWith(QStringLiteral("pl"));
    const ExtendedFaDetails ext = parseExtendedDetails(inv.rawXml);

    QString title = pl ? QStringLiteral("Faktura ustrukturyzowana KSeF") : QStringLiteral("KSeF Structured Invoice");
    if (!ext.invoiceType.isEmpty() || !ext.formCode.isEmpty()) {
        QStringList badges;
        if (!ext.invoiceType.isEmpty()) badges << ext.invoiceType;
        if (!ext.formCode.isEmpty()) badges << ext.formCode;
        title += QStringLiteral(" (") + badges.join(QStringLiteral(" / ")) + QStringLiteral(")");
    }

    const QString lblNumber = pl ? QStringLiteral("Numer faktury") : QStringLiteral("Invoice Number");
    const QString lblKsef = pl ? QStringLiteral("Numer KSeF") : QStringLiteral("KSeF Number");
    const QString lblIssue = pl ? QStringLiteral("Data wystawienia") : QStringLiteral("Issue Date");
    const QString lblSale = pl ? QStringLiteral("Data sprzedaży / dostawy") : QStringLiteral("Sale / Delivery Date");
    const QString lblDue = pl ? QStringLiteral("Termin płatności") : QStringLiteral("Due Date");
    const QString lblSeller = pl ? QStringLiteral("Sprzedawca (Podmiot1)") : QStringLiteral("Seller (Podmiot1)");
    const QString lblBuyer = pl ? QStringLiteral("Nabywca (Podmiot2)") : QStringLiteral("Buyer (Podmiot2)");
    const QString lblCorresp = pl ? QStringLiteral("Adres korespondencyjny") : QStringLiteral("Correspondence address");
    const QString lblClientNo = pl ? QStringLiteral("Nr klienta") : QStringLiteral("Client No.");
    const QString lblPayMethod = pl ? QStringLiteral("Forma płatności") : QStringLiteral("Payment method");
    const QString lblBank = pl ? QStringLiteral("Rachunek bankowy") : QStringLiteral("Bank Account");
    const QString lblLp = pl ? QStringLiteral("Lp.") : QStringLiteral("#");
    const QString lblName = pl ? QStringLiteral("Nazwa towaru / usługi") : QStringLiteral("Description");
    const QString lblQty = pl ? QStringLiteral("Ilość") : QStringLiteral("Qty");
    const QString lblUnit = pl ? QStringLiteral("Jm.") : QStringLiteral("Unit");
    const QString lblUnitPrice = pl ? QStringLiteral("Cena netto") : QStringLiteral("Unit Net");
    const QString lblNet = pl ? QStringLiteral("Netto") : QStringLiteral("Net");
    const QString lblVat = pl ? QStringLiteral("VAT") : QStringLiteral("VAT");
    const QString lblGross = pl ? QStringLiteral("Brutto") : QStringLiteral("Gross");
    const QString lblSummaryNet = pl ? QStringLiteral("Razem netto") : QStringLiteral("Total Net");
    const QString lblSummaryVat = pl ? QStringLiteral("Razem VAT") : QStringLiteral("Total VAT");
    const QString lblSummaryGross = pl ? QStringLiteral("Wartość faktury brutto") : QStringLiteral("Invoice Gross");

    const QLocale numLocale(pl ? QLocale::Polish : QLocale::English);
    QString rows;
    for (int i = 0; i < inv.lines.size(); ++i) {
        const InvoiceLine &l = inv.lines[i];
        double lineGross = (i < ext.lineGrossAmounts.size() && ext.lineGrossAmounts[i] >= 0.0)
                               ? ext.lineGrossAmounts[i]
                               : (l.netAmount * (1.0 + l.vatRate.toDouble() / 100.0));
        rows += QStringLiteral(
            "<tr>"
            "<td align=\"center\">%1</td>"
            "<td>%2</td>"
            "<td align=\"right\">%3</td>"
            "<td align=\"center\">%4</td>"
            "<td align=\"right\">%5</td>"
            "<td align=\"right\">%6</td>"
            "<td align=\"right\">%7%</td>"
            "<td align=\"right\">%8</td>"
            "</tr>")
            .arg(l.number)
            .arg(l.name.toHtmlEscaped())
            .arg(numLocale.toString(l.quantity, 'f', 3).remove(QRegularExpression(QStringLiteral(",?0+$"))))
            .arg(l.unit.toHtmlEscaped())
            .arg(formatMoney(l.unitNetPrice, inv.currency, language))
            .arg(formatMoney(l.netAmount, inv.currency, language))
            .arg(l.vatRate.toHtmlEscaped())
            .arg(formatMoney(lineGross, inv.currency, language));
    }

    // Seller & Buyer boxes with addresses, correspondence address, and client number.
    QString sellerHtml = QStringLiteral("<div style=\"color:#555555;font-size:8pt;\">%1</div><div><b>%2</b></div><div>NIP: %3</div>")
                             .arg(lblSeller, inv.sellerName.simplified().toHtmlEscaped(), inv.sellerNip.toHtmlEscaped());
    if (!ext.seller.address.isEmpty())
        sellerHtml += QStringLiteral("<div>%1</div>").arg(ext.seller.address.toHtmlEscaped());

    QString buyerHtml = QStringLiteral("<div style=\"color:#555555;font-size:8pt;\">%1</div><div><b>%2</b></div><div>NIP: %3</div>")
                            .arg(lblBuyer, inv.buyerName.simplified().toHtmlEscaped(), inv.buyerNip.toHtmlEscaped());
    if (!ext.buyer.address.isEmpty())
        buyerHtml += QStringLiteral("<div>%1</div>").arg(ext.buyer.address.toHtmlEscaped());
    if (!ext.buyer.correspAddress.isEmpty())
        buyerHtml += QStringLiteral("<div style=\"margin-top:3px;color:#444444;font-size:8.5pt;\"><i>%1:</i> %2</div>")
                         .arg(lblCorresp, ext.buyer.correspAddress.toHtmlEscaped());
    if (!ext.buyer.clientNumber.isEmpty())
        buyerHtml += QStringLiteral("<div style=\"font-size:8.5pt;\">%1: <b>%2</b></div>")
                         .arg(lblClientNo, ext.buyer.clientNumber.toHtmlEscaped());

    // Optional Podmiot3 (e.g. Odbiorca / property manager) block.
    QString thirdPartiesHtml;
    for (const PartyDetails &tp : ext.thirdParties) {
        QString tpInner = QStringLiteral("<div style=\"color:#555555;font-size:8pt;\">%1</div><div><b>%2</b></div>")
                              .arg(thirdPartyRoleLabel(tp.role, pl), tp.name.toHtmlEscaped());
        if (!tp.nip.isEmpty())
            tpInner += QStringLiteral("<div>NIP: %1</div>").arg(tp.nip.toHtmlEscaped());
        if (!tp.address.isEmpty())
            tpInner += QStringLiteral("<div>%1</div>").arg(tp.address.toHtmlEscaped());
        if (!tp.clientNumber.isEmpty())
            tpInner += QStringLiteral("<div style=\"font-size:8.5pt;\">%1: <b>%2</b></div>")
                           .arg(lblClientNo, tp.clientNumber.toHtmlEscaped());
        thirdPartiesHtml += QStringLiteral("<table class=\"parties\" cellspacing=\"6\" cellpadding=\"0\"><tr><td class=\"party\">%1</td></tr></table>")
                                .arg(tpInner);
    }

    // Payment block (method + bank account + bank name).
    QString paymentHtml;
    if (!ext.paymentMethod.isEmpty())
        paymentHtml += QStringLiteral("<div>%1: <b>%2</b></div>")
                           .arg(lblPayMethod, paymentMethodLabel(ext.paymentMethod, pl).toHtmlEscaped());
    if (!inv.bankAccount.isEmpty()) {
        QString bankSuffix = ext.bankName.isEmpty() ? QString()
                                                    : QStringLiteral(" (%1)").arg(ext.bankName.toHtmlEscaped());
        paymentHtml += QStringLiteral("<div>%1: <span style=\"font-family:monospace;\">%2</span>%3</div>")
                           .arg(lblBank, inv.bankAccount.toHtmlEscaped(), bankSuffix);
    }
    if (!paymentHtml.isEmpty())
        paymentHtml = QStringLiteral("<div style=\"margin:0 0 12px 0;font-size:9pt;\">%1</div>").arg(paymentHtml);

    // Dates block (issue date, optional P_6 sale date, due date).
    QString datesHtml = QStringLiteral("<div>%1: <b>%2</b></div>").arg(lblIssue, inv.issueDate.toHtmlEscaped());
    if (!ext.saleDate.isEmpty() && ext.saleDate != inv.issueDate)
        datesHtml += QStringLiteral("<div>%1: <b>%2</b></div>").arg(lblSale, ext.saleDate.toHtmlEscaped());
    else if (!ext.saleDate.isEmpty())
        datesHtml += QStringLiteral("<div>%1: <b>%2</b></div>").arg(lblSale, ext.saleDate.toHtmlEscaped());
    if (!inv.dueDate.isEmpty())
        datesHtml += QStringLiteral("<div>%1: <b>%2</b></div>").arg(lblDue, inv.dueDate.toHtmlEscaped());

    // <Rozliczenie> (charges/arrears, deductions, actual DoZaplaty / DoRozliczenia).
    QString settlementRows;
    QString settlementDetailHtml;
    if (!ext.charges.isEmpty() || !ext.deductions.isEmpty() || ext.hasAmountDue || ext.hasAmountToSettle) {
        const QString lblSettlement = pl ? QStringLiteral("Rozliczenie (obciążenia / odliczenia)")
                                         : QStringLiteral("Settlement (charges / deductions)");
        const QString lblCharge = pl ? QStringLiteral("Obciążenie") : QStringLiteral("Charge");
        const QString lblDeduction = pl ? QStringLiteral("Odliczenie") : QStringLiteral("Deduction");
        const QString lblDueFinal = pl ? QStringLiteral("DO ZAPŁATY") : QStringLiteral("TOTAL DUE");
        const QString lblToSettle = pl ? QStringLiteral("DO ROZLICZENIA") : QStringLiteral("TO SETTLE");

        if (ext.chargesSum > 0.0) {
            settlementRows += QStringLiteral("<tr><td>%1</td><td align=\"right\">+%2</td></tr>")
                                  .arg(pl ? QStringLiteral("Suma obciążeń") : QStringLiteral("Total charges"),
                                       formatMoney(ext.chargesSum, inv.currency, language));
        }
        if (ext.deductionsSum > 0.0) {
            settlementRows += QStringLiteral("<tr><td>%1</td><td align=\"right\">-%2</td></tr>")
                                  .arg(pl ? QStringLiteral("Suma odliczeń") : QStringLiteral("Total deductions"),
                                       formatMoney(ext.deductionsSum, inv.currency, language));
        }
        if (ext.hasAmountDue) {
            settlementRows += QStringLiteral("<tr class=\"due\"><td>%1</td><td align=\"right\">%2</td></tr>")
                                  .arg(lblDueFinal, formatMoney(ext.amountDue, inv.currency, language));
        }
        if (ext.hasAmountToSettle) {
            settlementRows += QStringLiteral("<tr class=\"due\"><td>%1</td><td align=\"right\">%2</td></tr>")
                                  .arg(lblToSettle, formatMoney(ext.amountToSettle, inv.currency, language));
        }

        if (!ext.charges.isEmpty() || !ext.deductions.isEmpty()) {
            settlementDetailHtml += QStringLiteral(
                "<p style=\"margin:12px 0 4px 0;font-weight:bold;\">%1</p>"
                "<table class=\"items\" cellspacing=\"0\" cellpadding=\"4\"><tbody>").arg(lblSettlement);
            for (const SettlementItem &c : ext.charges) {
                settlementDetailHtml += QStringLiteral(
                    "<tr><td style=\"width:18%;font-weight:bold;background-color:#f7f7f9;\">%1</td>"
                    "<td>%2</td><td align=\"right\" style=\"width:20%;font-weight:bold;\">+%3</td></tr>")
                    .arg(lblCharge, c.reason.toHtmlEscaped(), formatMoney(c.amount, inv.currency, language));
            }
            for (const SettlementItem &d : ext.deductions) {
                settlementDetailHtml += QStringLiteral(
                    "<tr><td style=\"width:18%;font-weight:bold;background-color:#f7f7f9;\">%1</td>"
                    "<td>%2</td><td align=\"right\" style=\"width:20%;font-weight:bold;\">-%3</td></tr>")
                    .arg(lblDeduction, d.reason.toHtmlEscaped(), formatMoney(d.amount, inv.currency, language));
            }
            settlementDetailHtml += QStringLiteral("</tbody></table>");
        }
    }

    // <DodatkowyOpis> (ODCZYT, POSESJA, etc.).
    QVector<AdditionalNote> notes = inv.additionalNotes;
    if (notes.isEmpty() && !inv.rawXml.isEmpty()) {
        KsefInvoice tmp;
        if (parseFaXml(inv.rawXml, &tmp))
            notes = tmp.additionalNotes;
    }

    QString notesHtml;
    if (!notes.isEmpty()) {
        const QString lblNotes = pl ? QStringLiteral("Dodatkowy opis") : QStringLiteral("Additional information");
        const QString lblRow = pl ? QStringLiteral("Poz.") : QStringLiteral("Row");
        notesHtml += QStringLiteral(
            "<p style=\"margin:12px 0 4px 0;font-weight:bold;\">%1</p>"
            "<table class=\"items\" cellspacing=\"0\" cellpadding=\"4\"><tbody>").arg(lblNotes);
        for (const AdditionalNote &n : notes) {
            const QString keyText = n.lineNumber > 0
                                        ? QStringLiteral("%1 (%2 %3)").arg(n.key.toHtmlEscaped(), lblRow).arg(n.lineNumber)
                                        : n.key.toHtmlEscaped();
            notesHtml += QStringLiteral(
                "<tr><td style=\"width:28%;font-weight:bold;background-color:#f7f7f9;\" valign=\"top\">%1</td>"
                "<td valign=\"top\">%2</td></tr>").arg(keyText, n.value.toHtmlEscaped());
        }
        notesHtml += QStringLiteral("</tbody></table>");
    }

    // <Stopka> (KRS, REGON, BDO, StopkaFaktury).
    QString footerHtml;
    QStringList registryParts;
    if (!ext.krs.isEmpty()) registryParts << QStringLiteral("KRS: ") + ext.krs.toHtmlEscaped();
    if (!ext.regon.isEmpty()) registryParts << QStringLiteral("REGON: ") + ext.regon.toHtmlEscaped();
    if (!ext.bdo.isEmpty()) registryParts << QStringLiteral("BDO: ") + ext.bdo.toHtmlEscaped();
    if (!registryParts.isEmpty() || !ext.footerNotes.isEmpty()) {
        footerHtml += QStringLiteral("<div style=\"margin-top:14px;padding-top:6px;border-top:1px solid #cccccc;font-size:8pt;color:#555555;\">");
        if (!registryParts.isEmpty())
            footerHtml += QStringLiteral("<div>%1</div>").arg(registryParts.join(QStringLiteral(" &nbsp;|&nbsp; ")));
        for (const QString &fn : ext.footerNotes)
            footerHtml += QStringLiteral("<div>%1</div>").arg(fn.toHtmlEscaped());
        footerHtml += QStringLiteral("</div>");
    }

    // Official Polish KSeF 2.0 verification QR code (KOD I) placed cleanly beside the totals.
    QString qrCell;
    if (!inv.ksefNumber.isEmpty() && !inv.sellerNip.isEmpty()) {
        const QString qrUrl = QrCode::buildKsefVerificationUrl(inv);
        const QString qrUri = QrCode::renderPngDataUri(qrUrl, 6);
        if (!qrUri.isEmpty()) {
            const QString lblQr = pl ? QStringLiteral("Numer KSeF") : QStringLiteral("KSeF Number");
            QString formattedKsef = inv.ksefNumber.toHtmlEscaped();
            const qsizetype secondDash = formattedKsef.indexOf('-', formattedKsef.indexOf('-') + 1);
            if (secondDash > 0)
                formattedKsef.insert(secondDash + 1, QStringLiteral("<br>"));
            qrCell = QStringLiteral(
                "<table cellspacing=\"0\" cellpadding=\"2\">"
                "<tr><td align=\"center\" style=\"font-size:8pt;font-weight:bold;\">%1</td></tr>"
                "<tr><td align=\"center\"><img src=\"%2\" width=\"128\" height=\"128\"></td></tr>"
                "<tr><td align=\"center\" style=\"font-family:monospace;font-size:7.5pt;\">%3</td></tr>"
                "</table>")
                .arg(lblQr, qrUri, formattedKsef);
        }
    }

    return QStringLiteral(
        "<html><head><meta charset=\"utf-8\">"
        "<style>"
        "body { font-family: sans-serif; color: #111111; font-size: 9pt; }"
        "h1 { font-size: 13.5pt; margin: 0 0 4px 0; }"
        "table.meta { width: 100%; border-bottom: 2px solid #222222; margin-bottom: 10px; }"
        "table.parties { width: 100%; margin-bottom: 8px; }"
        "td.party { width: 49%; border: 1px solid #cccccc; padding: 7px; vertical-align: top; }"
        "table.items { width: 100%; border-collapse: collapse; margin-bottom: 10px; }"
        "table.items th { background-color: #f0f0f2; border: 1px solid #bbbbbb; padding: 5px; font-size: 8pt; }"
        "table.items td { border: 1px solid #cccccc; padding: 5px; font-size: 8pt; }"
        "table.summarywrap { width: 100%; margin-top: 4px; }"
        "table.totals { width: 100%; border-collapse: collapse; }"
        "table.totals td { padding: 4px 8px; border-bottom: 1px solid #dddddd; font-size: 9pt; }"
        "tr.gross td { font-weight: bold; font-size: 10pt; border-top: 2px solid #222222; border-bottom: 1px solid #222222; }"
        "tr.due td { font-weight: bold; font-size: 11pt; background-color: #f4f4f6; border-top: 2px solid #111111; border-bottom: 2px solid #111111; }"
        "</style></head><body>"
        "<table class=\"meta\" cellspacing=\"0\" cellpadding=\"4\"><tr>"
        "<td valign=\"top\"><h1>%1</h1>"
        "<div>%2: <b>%3</b></div>"
        "<div>%4: <span style=\"font-family:monospace;\">%5</span></div></td>"
        "<td align=\"right\" valign=\"top\">%6</td>"
        "</tr></table>"
        "<table class=\"parties\" cellspacing=\"6\" cellpadding=\"0\"><tr>"
        "<td class=\"party\">%7</td>"
        "<td class=\"party\">%8</td>"
        "</tr></table>%9%10"
        "<table class=\"items\" cellspacing=\"0\" cellpadding=\"4\">"
        "<thead><tr><th>%11</th><th align=\"left\">%12</th><th align=\"right\">%13</th>"
        "<th>%14</th><th align=\"right\">%15</th><th align=\"right\">%16</th>"
        "<th align=\"right\">%17</th><th align=\"right\">%18</th></tr></thead>"
        "<tbody>%19</tbody></table>"
        "<table class=\"summarywrap\" cellspacing=\"0\" cellpadding=\"0\"><tr>"
        "<td width=\"44%\" align=\"left\" valign=\"top\">%20</td>"
        "<td width=\"56%\" align=\"right\" valign=\"top\">"
        "<table class=\"totals\" cellspacing=\"0\" cellpadding=\"4\">"
        "<tr><td>%21</td><td align=\"right\">%22</td></tr>"
        "<tr><td>%23</td><td align=\"right\">%24</td></tr>"
        "<tr class=\"gross\"><td>%25</td><td align=\"right\">%26</td></tr>"
        "%27"
        "</table></td></tr></table>%28%29%30</body></html>")
        .arg(title, lblNumber, inv.invoiceNumber.toHtmlEscaped(),
             lblKsef, inv.ksefNumber.toHtmlEscaped(), datesHtml,
             sellerHtml, buyerHtml, thirdPartiesHtml, paymentHtml,
             lblLp, lblName, lblQty, lblUnit, lblUnitPrice, lblNet, lblVat, lblGross, rows,
             qrCell,
             lblSummaryNet, formatMoney(inv.netAmount, inv.currency, language),
             lblSummaryVat, formatMoney(inv.vatAmount, inv.currency, language),
             lblSummaryGross, formatMoney(inv.grossAmount, inv.currency, language),
             settlementRows, settlementDetailHtml, notesHtml, footerHtml);
}
