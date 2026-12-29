#include "faparser.h"

#include <QDomDocument>
#include <QLocale>
#include <QXmlStreamReader>

namespace {

QString formatMoney(double value, const QString &currency, const QString &language) {
    const QLocale locale(language.startsWith(QStringLiteral("pl")) ? QLocale::Polish : QLocale::English);
    return locale.toString(value, 'f', 2) + QStringLiteral(" ") + currency;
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
        "</div>%33</body></html>\n")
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
             notesHtml);
}

QString FaParser::renderInvoicePrintHtml(const KsefInvoice &inv, const QString &language) {
    // Table-based HTML4 layout for QTextDocument (PDF export & native printing),
    // since Qt's rich-text engine does not support CSS Flexbox or Grid.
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
    const QString lblVat = pl ? QStringLiteral("VAT") : QStringLiteral("VAT");
    const QString lblSummaryNet = pl ? QStringLiteral("Razem netto") : QStringLiteral("Total Net");
    const QString lblSummaryVat = pl ? QStringLiteral("Razem VAT") : QStringLiteral("Total VAT");
    const QString lblSummaryGross = pl ? QStringLiteral("Do zapłaty brutto") : QStringLiteral("Total Gross");

    QString rows;
    for (const InvoiceLine &l : inv.lines) {
        rows += QStringLiteral(
            "<tr>"
            "<td align=\"center\">%1</td>"
            "<td>%2</td>"
            "<td align=\"right\">%3</td>"
            "<td align=\"center\">%4</td>"
            "<td align=\"right\">%5</td>"
            "<td align=\"right\">%6</td>"
            "<td align=\"right\">%7%</td>"
            "</tr>")
            .arg(l.number)
            .arg(l.name.toHtmlEscaped())
            .arg(QString::number(l.quantity, 'f', 2))
            .arg(l.unit.toHtmlEscaped())
            .arg(formatMoney(l.unitNetPrice, inv.currency, language))
            .arg(formatMoney(l.netAmount, inv.currency, language))
            .arg(l.vatRate.toHtmlEscaped());
    }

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
            "<br clear=\"all\"><p style=\"margin:14px 0 4px 0;font-weight:bold;\">%1</p>"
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

    return QStringLiteral(
        "<html><head><meta charset=\"utf-8\">"
        "<style>"
        "body { font-family: sans-serif; color: #111111; font-size: 9.5pt; }"
        "h1 { font-size: 15pt; margin: 0 0 4px 0; }"
        "table.meta { width: 100%; border-bottom: 2px solid #222222; margin-bottom: 14px; }"
        "table.parties { width: 100%; margin-bottom: 14px; }"
        "td.party { width: 49%; border: 1px solid #cccccc; padding: 8px; vertical-align: top; }"
        "table.items { width: 100%; border-collapse: collapse; margin-bottom: 16px; }"
        "table.items th { background-color: #f0f0f2; border: 1px solid #bbbbbb; padding: 6px; font-size: 8.5pt; }"
        "table.items td { border: 1px solid #cccccc; padding: 6px; font-size: 8.5pt; }"
        "table.totals { width: 45%; border-collapse: collapse; }"
        "table.totals td { padding: 5px 8px; border-bottom: 1px solid #dddddd; }"
        "tr.gross td { font-weight: bold; font-size: 11pt; border-top: 2px solid #222222; border-bottom: 2px solid #222222; }"
        "</style></head><body>"
        "<table class=\"meta\" cellspacing=\"0\" cellpadding=\"4\"><tr>"
        "<td valign=\"top\"><h1>%1</h1>"
        "<div>%2: <b>%3</b></div>"
        "<div>%4: <span style=\"font-family:monospace;\">%5</span></div></td>"
        "<td align=\"right\" valign=\"top\">"
        "<div>%6: <b>%7</b></div>"
        "<div>%8: <b>%9</b></div></td>"
        "</tr></table>"
        "<table class=\"parties\" cellspacing=\"6\" cellpadding=\"0\"><tr>"
        "<td class=\"party\"><div style=\"color:#555555;font-size:8pt;\">%10</div>"
        "<div><b>%11</b></div><div>NIP: %12</div></td>"
        "<td class=\"party\"><div style=\"color:#555555;font-size:8pt;\">%13</div>"
        "<div><b>%14</b></div><div>NIP: %15</div></td>"
        "</tr></table>"
        "<p style=\"margin:0 0 12px 0;\">%16: <span style=\"font-family:monospace;\">%17</span></p>"
        "<table class=\"items\" cellspacing=\"0\" cellpadding=\"4\">"
        "<thead><tr><th>%18</th><th align=\"left\">%19</th><th align=\"right\">%20</th>"
        "<th>%21</th><th align=\"right\">%22</th><th align=\"right\">%23</th><th align=\"right\">%24</th></tr></thead>"
        "<tbody>%25</tbody></table>"
        "<table class=\"totals\" align=\"right\" cellspacing=\"0\" cellpadding=\"4\">"
        "<tr><td>%26</td><td align=\"right\">%27</td></tr>"
        "<tr><td>%28</td><td align=\"right\">%29</td></tr>"
        "<tr class=\"gross\"><td>%30</td><td align=\"right\">%31</td></tr>"
        "</table>%32</body></html>")
        .arg(title, lblNumber, inv.invoiceNumber.toHtmlEscaped(),
             lblKsef, inv.ksefNumber.toHtmlEscaped(),
             lblIssue, inv.issueDate.toHtmlEscaped(),
             lblDue, inv.dueDate.toHtmlEscaped(),
             lblSeller, inv.sellerName.toHtmlEscaped(), inv.sellerNip.toHtmlEscaped(),
             lblBuyer, inv.buyerName.toHtmlEscaped(), inv.buyerNip.toHtmlEscaped(),
             lblBank, inv.bankAccount.toHtmlEscaped(),
             lblLp, lblName, lblQty, lblUnit, lblUnitPrice, lblNet, lblVat, rows,
             lblSummaryNet, formatMoney(inv.netAmount, inv.currency, language),
             lblSummaryVat, formatMoney(inv.vatAmount, inv.currency, language),
             lblSummaryGross, formatMoney(inv.grossAmount, inv.currency, language),
             notesHtml);
}
