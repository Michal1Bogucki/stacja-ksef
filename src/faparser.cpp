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
    bool inPodmiot1 = false;
    bool inPodmiot2 = false;
    bool inFaWiersz = false;
    bool foundFaktura = false;
    double netSum = 0.0;
    double vatSum = 0.0;

    out->lines.clear();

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
                else if (tag == QStringLiteral("P_9A"))
                    currentLine.unitNetPrice = text.toDouble();
                else if (tag == QStringLiteral("P_11"))
                    currentLine.netAmount = text.toDouble();
                else if (tag == QStringLiteral("P_12"))
                    currentLine.vatRate = text;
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
        "</div></body></html>\n")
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
             lblSummaryGross, formatMoney(inv.grossAmount, inv.currency, language));
}
