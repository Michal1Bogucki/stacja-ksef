#include "faparser.h"

#include <cmath>
#include <QDate>
#include <QDomDocument>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include "qrcode.h"

namespace {

QString formatNumber(double value, int decimals, bool pl) {
    const bool negative = value < 0.0;
    const QString fixed = QString::number(std::abs(value), 'f', decimals);
    const qsizetype dot = fixed.indexOf('.');
    QString intPart = dot >= 0 ? fixed.left(dot) : fixed;
    const QString fracPart = dot >= 0 ? fixed.mid(dot + 1) : QString();

    const QString sep = pl ? QStringLiteral("&nbsp;") : QStringLiteral(",");
    QString grouped;
    for (qsizetype i = 0; i < intPart.size(); ++i) {
        if (i > 0 && (intPart.size() - i) % 3 == 0)
            grouped += sep;
        grouped += intPart[i];
    }
    QString res = (negative ? QStringLiteral("-") : QString()) + grouped;
    if (decimals > 0)
        res += (pl ? QStringLiteral(",") : QStringLiteral(".")) + fracPart;
    return res;
}

QString formatQuantity(const QString &raw, double fallback, bool pl) {
    QString s = raw.trimmed();
    if (s.isEmpty()) {
        s = QString::number(fallback, 'f', 3);
        s.remove(QRegularExpression(QStringLiteral("\\.?0+$")));
    }
    if (pl)
        s.replace('.', ',');
    return s.toHtmlEscaped();
}

QString formatMoney(double value, const QString &currency, const QString &language) {
    const bool pl = language.startsWith(QStringLiteral("pl"));
    return formatNumber(value, 2, pl) + QStringLiteral(" ") + currency.toHtmlEscaped();
}

QString formatDateDisplay(const QString &iso, bool pl) {
    const QString clean = iso.trimmed().left(10);
    if (pl && clean.size() == 10 && clean[4] == '-' && clean[7] == '-') {
        const QDate d = QDate::fromString(clean, Qt::ISODate);
        if (d.isValid())
            return d.toString(QStringLiteral("dd.MM.yyyy"));
    }
    return clean;
}

QString ksefIssueDate(const KsefInvoice &inv, bool pl) {
    if (!inv.upoTimestamp.isEmpty())
        return formatDateDisplay(inv.upoTimestamp.left(10), pl);
    const QStringList parts = inv.ksefNumber.split('-');
    if (parts.size() >= 2 && parts[1].size() == 8) {
        const QDate d = QDate::fromString(parts[1], QStringLiteral("yyyyMMdd"));
        if (d.isValid())
            return pl ? d.toString(QStringLiteral("dd.MM.yyyy")) : d.toString(Qt::ISODate);
    }
    return {};
}

QString formatIban(const QString &raw) {
    QString compact = raw;
    compact.remove(' ');
    if (compact.size() < 16)
        return raw.toHtmlEscaped();
    QString out;
    if (compact.size() == 26 && compact[0].isDigit()) {
        out = compact.left(2);
        for (int i = 2; i < compact.size(); i += 4)
            out += QStringLiteral(" ") + compact.mid(i, 4);
    } else {
        for (int i = 0; i < compact.size(); i += 4) {
            if (i > 0) out += QStringLiteral(" ");
            out += compact.mid(i, 4);
        }
    }
    return out.toHtmlEscaped();
}

QString countryLabel(const QString &code, bool pl) {
    const QString c = code.trimmed().toUpper();
    if (c.isEmpty()) return {};
    if (c == QStringLiteral("PL")) return pl ? QStringLiteral("Polska") : QStringLiteral("Poland");
    if (c == QStringLiteral("DE")) return pl ? QStringLiteral("Niemcy") : QStringLiteral("Germany");
    if (c == QStringLiteral("CZ")) return pl ? QStringLiteral("Czechy") : QStringLiteral("Czechia");
    if (c == QStringLiteral("SK")) return pl ? QStringLiteral("Słowacja") : QStringLiteral("Slovakia");
    if (c == QStringLiteral("AT")) return pl ? QStringLiteral("Austria") : QStringLiteral("Austria");
    if (c == QStringLiteral("FR")) return pl ? QStringLiteral("Francja") : QStringLiteral("France");
    if (c == QStringLiteral("NL")) return pl ? QStringLiteral("Holandia") : QStringLiteral("Netherlands");
    if (c == QStringLiteral("IT")) return pl ? QStringLiteral("Włochy") : QStringLiteral("Italy");
    if (c == QStringLiteral("GB")) return pl ? QStringLiteral("Wielka Brytania") : QStringLiteral("United Kingdom");
    if (c == QStringLiteral("US")) return pl ? QStringLiteral("Stany Zjednoczone") : QStringLiteral("United States");
    return c;
}

QString invoiceTypeTitle(const QString &code, bool pl) {
    if (code == QStringLiteral("KOR")) return pl ? QStringLiteral("Faktura korygująca") : QStringLiteral("Corrective invoice");
    if (code == QStringLiteral("ZAL")) return pl ? QStringLiteral("Faktura zaliczkowa") : QStringLiteral("Advance invoice");
    if (code == QStringLiteral("ROZ")) return pl ? QStringLiteral("Faktura rozliczająca") : QStringLiteral("Settlement invoice");
    if (code == QStringLiteral("UPR")) return pl ? QStringLiteral("Faktura uproszczona") : QStringLiteral("Simplified invoice");
    if (code == QStringLiteral("KOR_ZAL")) return pl ? QStringLiteral("Faktura korygująca zaliczkową") : QStringLiteral("Corrective advance invoice");
    if (code == QStringLiteral("KOR_ROZ")) return pl ? QStringLiteral("Faktura korygująca rozliczającą") : QStringLiteral("Corrective settlement invoice");
    return pl ? QStringLiteral("Faktura podstawowa") : QStringLiteral("Standard invoice");
}

struct SettlementItem {
    double amount = 0.0;
    QString reason;
};

struct PartyDetails {
    QString name;
    QString nip;
    QString countryCode;
    QStringList addressLines;
    QString correspCountryCode;
    QStringList correspLines;
    QString clientNumber;
    QString email;
    QString phone;
    QString jst;
    QString gv;
    QString role;
    QString roleOtherDesc;
};

struct VatBucket {
    QString labelPl;
    QString labelEn;
    bool present = false;
    double net = 0.0;
    double vat = 0.0;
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
    QVector<QString> lineQtyRaw;        // raw P_8B string per FaWiersz
    QVector<double> lineVatAmounts;     // P_11Vat per FaWiersz
    QVector<double> lineGrossAmounts;   // P_11A per FaWiersz
    QMap<QString, VatBucket> vatSummary;
    bool cashAccounting = false;        // P_16 == 1
    bool selfBilling = false;           // P_17 == 1
    bool reverseCharge = false;         // P_18 == 1
    bool splitPayment = false;          // P_18A == 1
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

QString thirdPartyRoleLabel(const QString &role, const QString &otherDesc, bool pl) {
    if (role == QStringLiteral("1")) return pl ? QStringLiteral("Faktor - w przypadku, gdy na fakturze występują dane faktora") : QStringLiteral("Factor");
    if (role == QStringLiteral("2")) return pl ? QStringLiteral("Odbiorca - w przypadku, gdy na fakturze występują dane jednostek wewnętrznych, oddziałów, wyodrębnionych w ramach nabywcy, które same nie stanowią nabywcy w rozumieniu ustawy") : QStringLiteral("Recipient");
    if (role == QStringLiteral("3")) return pl ? QStringLiteral("Podmiot pierwotny - w przypadku, gdy na fakturze występują dane podmiotu będącego w stosunku do podatnika podmiotem przejętym lub przekształconym") : QStringLiteral("Original entity");
    if (role == QStringLiteral("4")) return pl ? QStringLiteral("Dodatkowy nabywca - w przypadku, gdy na fakturze występują dane kolejnych (innych niż wymieniony w części Podmiot2) nabywców") : QStringLiteral("Additional buyer");
    if (role == QStringLiteral("5")) return pl ? QStringLiteral("Wystawca faktury - w przypadku, gdy na fakturze występują dane podmiotu wystawiającego fakturę w imieniu podatnika") : QStringLiteral("Invoice issuer");
    if (role == QStringLiteral("6")) return pl ? QStringLiteral("Dokonujący płatności - w przypadku, gdy na fakturze występują dane podmiotu regulującego zobowiązanie w miejsce nabywcy") : QStringLiteral("Payer");
    if (role == QStringLiteral("7")) return pl ? QStringLiteral("Jednostka samorządu terytorialnego - wystawca") : QStringLiteral("JST issuer");
    if (role == QStringLiteral("8")) return pl ? QStringLiteral("Jednostka samorządu terytorialnego - odbiorca") : QStringLiteral("JST recipient");
    if (role == QStringLiteral("9")) return pl ? QStringLiteral("Członek grupy VAT - wystawca") : QStringLiteral("VAT group issuer");
    if (role == QStringLiteral("10")) return pl ? QStringLiteral("Członek grupy VAT - odbiorca") : QStringLiteral("VAT group recipient");
    if (!otherDesc.isEmpty()) return otherDesc;
    return pl ? QStringLiteral("Podmiot inny") : QStringLiteral("Third party");
}

void appendAddressLines(QStringList *target, const QString &raw) {
    QString normalized = raw;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace('\r', '\n');
    const QStringList parts = normalized.split('\n');
    for (const QString &p : parts) {
        const QString cleaned = p.simplified();
        if (!cleaned.isEmpty())
            target->push_back(cleaned);
    }
}

void registerVatValue(QMap<QString, VatBucket> *map, const QString &tag, double val) {
    struct Spec { const char *tag; const char *key; const char *pl; const char *en; bool isVat; };
    static const Spec specs[] = {
        {"P_13_1",   "01", "23% lub 22%", "23% or 22%",   false},
        {"P_14_1",   "01", "23% lub 22%", "23% or 22%",   true},
        {"P_13_2",   "02", "8% lub 7%",   "8% or 7%",     false},
        {"P_14_2",   "02", "8% lub 7%",   "8% or 7%",     true},
        {"P_13_3",   "03", "5%",          "5%",           false},
        {"P_14_3",   "03", "5%",          "5%",           true},
        {"P_13_4",   "04", "4% lub 3%",   "4% or 3%",     false},
        {"P_14_4",   "04", "4% lub 3%",   "4% or 3%",     true},
        {"P_13_5",   "05", "OSS",         "OSS",          false},
        {"P_14_5",   "05", "OSS",         "OSS",          true},
        {"P_13_6_1", "06", "0% (kraj)",   "0% (domestic)",false},
        {"P_13_6_2", "07", "0% (WDT)",    "0% (ICS)",     false},
        {"P_13_6_3", "08", "0% (eksport)","0% (export)",  false},
        {"P_13_7",   "09", "zw",          "exempt",       false},
        {"P_13_8",   "10", "np II",       "np II",        false},
        {"P_13_9",   "11", "np I",        "np I",         false},
        {"P_13_10",  "12", "oo",          "reverse chg",  false},
        {"P_13_11",  "13", "marża",       "margin",       false},
    };
    for (const Spec &s : specs) {
        if (tag == QLatin1String(s.tag)) {
            VatBucket &b = (*map)[QString::fromLatin1(s.key)];
            b.labelPl = QString::fromUtf8(s.pl);
            b.labelEn = QString::fromUtf8(s.en);
            b.present = true;
            if (s.isVat) b.vat += val;
            else b.net += val;
            return;
        }
    }
}

ExtendedFaDetails parseExtendedDetails(const QString &xml) {
    ExtendedFaDetails ext;
    if (xml.trimmed().isEmpty())
        return ext;

    QXmlStreamReader reader(xml);
    QStringList stack;
    PartyDetails currentThird;
    SettlementItem currentItem;
    QString curLineQtyRaw;
    double curLineVat = -1.0;
    double curLineGross = -1.0;
    bool inPodmiot1 = false, inPodmiot2 = false, inPodmiot3 = false;
    bool inAdres = false, inAdresKoresp = false, inAdnotacje = false;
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
            } else if (tag == QStringLiteral("Adnotacje")) {
                inAdnotacje = true;
            } else if (tag == QStringLiteral("FaWiersz")) {
                inFaWiersz = true;
                curLineQtyRaw.clear();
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
            const QString rawText = reader.text().toString();
            const QString text = rawText.simplified();
            const QString tag = stack.isEmpty() ? QString() : stack.last();

            if (inPodmiot1) {
                if (tag == QStringLiteral("NIP")) ext.seller.nip = text;
                else if (tag == QStringLiteral("Nazwa")) ext.seller.name = text;
                else if (tag == QStringLiteral("Email") && ext.seller.email.isEmpty()) ext.seller.email = text;
                else if (tag == QStringLiteral("Telefon") && ext.seller.phone.isEmpty()) ext.seller.phone = text;
                else if (inAdres && tag == QStringLiteral("KodKraju")) ext.seller.countryCode = text;
                else if (inAdres && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressLines(&ext.seller.addressLines, rawText);
            } else if (inPodmiot2) {
                if (tag == QStringLiteral("NIP")) ext.buyer.nip = text;
                else if (tag == QStringLiteral("Nazwa")) ext.buyer.name = text;
                else if (tag == QStringLiteral("NrKlienta")) ext.buyer.clientNumber = text;
                else if (tag == QStringLiteral("Email") && ext.buyer.email.isEmpty()) ext.buyer.email = text;
                else if (tag == QStringLiteral("Telefon") && ext.buyer.phone.isEmpty()) ext.buyer.phone = text;
                else if (tag == QStringLiteral("JST")) ext.buyer.jst = text;
                else if (tag == QStringLiteral("GV")) ext.buyer.gv = text;
                else if (inAdres && tag == QStringLiteral("KodKraju")) ext.buyer.countryCode = text;
                else if (inAdres && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressLines(&ext.buyer.addressLines, rawText);
                else if (inAdresKoresp && tag == QStringLiteral("KodKraju")) ext.buyer.correspCountryCode = text;
                else if (inAdresKoresp && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressLines(&ext.buyer.correspLines, rawText);
            } else if (inPodmiot3) {
                if (tag == QStringLiteral("NIP")) currentThird.nip = text;
                else if (tag == QStringLiteral("Nazwa")) currentThird.name = text;
                else if (tag == QStringLiteral("NrKlienta")) currentThird.clientNumber = text;
                else if (tag == QStringLiteral("Email") && currentThird.email.isEmpty()) currentThird.email = text;
                else if (tag == QStringLiteral("Telefon") && currentThird.phone.isEmpty()) currentThird.phone = text;
                else if (tag == QStringLiteral("Rola")) currentThird.role = text;
                else if (tag == QStringLiteral("OpisRoli")) currentThird.roleOtherDesc = text;
                else if (inAdres && tag == QStringLiteral("KodKraju")) currentThird.countryCode = text;
                else if (inAdres && (tag == QStringLiteral("AdresL1") || tag == QStringLiteral("AdresL2")))
                    appendAddressLines(&currentThird.addressLines, rawText);
            } else if (inAdnotacje) {
                if (tag == QStringLiteral("P_16") && text == QStringLiteral("1")) ext.cashAccounting = true;
                else if (tag == QStringLiteral("P_17") && text == QStringLiteral("1")) ext.selfBilling = true;
                else if (tag == QStringLiteral("P_18") && text == QStringLiteral("1")) ext.reverseCharge = true;
                else if (tag == QStringLiteral("P_18A") && text == QStringLiteral("1")) ext.splitPayment = true;
            } else if (inFaWiersz) {
                if (tag == QStringLiteral("P_8B")) curLineQtyRaw = text;
                else if (tag == QStringLiteral("P_11Vat")) curLineVat = text.toDouble();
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
                else if (tag.startsWith(QStringLiteral("P_13_")) || tag.startsWith(QStringLiteral("P_14_")))
                    registerVatValue(&ext.vatSummary, tag, text.toDouble());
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
            else if (tag == QStringLiteral("Adnotacje")) inAdnotacje = false;
            else if (tag == QStringLiteral("FaWiersz")) {
                inFaWiersz = false;
                ext.lineQtyRaw.push_back(curLineQtyRaw);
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

QString renderDivider() {
    return QStringLiteral(
        "<table class=\"sep\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\">"
        "<tr><td height=\"1\" style=\"background-color:#cbd5e1;font-size:1pt;line-height:1pt;\">&nbsp;</td></tr>"
        "</table>");
}

QString renderAddressBlock(const QString &heading, const QStringList &lines, const QString &countryCode, bool pl, bool topAligned = false) {
    const QString country = countryLabel(countryCode, pl);
    if (lines.isEmpty() && country.isEmpty())
        return {};
    QString html = QStringLiteral("<div class=\"%1\">%2</div>")
                       .arg(topAligned ? QStringLiteral("subhead-top") : QStringLiteral("subhead"), heading);
    for (const QString &line : lines)
        html += QStringLiteral("<div>%1</div>").arg(line.toHtmlEscaped());
    if (!country.isEmpty())
        html += QStringLiteral("<div>%1</div>").arg(country.toHtmlEscaped());
    return html;
}

QString renderContactBlock(const PartyDetails &p, bool pl) {
    if (p.clientNumber.isEmpty() && p.email.isEmpty() && p.phone.isEmpty())
        return {};
    QString html = QStringLiteral("<div class=\"subhead\">%1</div>")
                       .arg(pl ? QStringLiteral("Dane kontaktowe") : QStringLiteral("Contact details"));
    if (!p.email.isEmpty())
        html += QStringLiteral("<div><b>E-mail:</b> %1</div>").arg(p.email.toHtmlEscaped());
    if (!p.phone.isEmpty())
        html += QStringLiteral("<div><b>%1:</b> %2</div>")
                    .arg(pl ? QStringLiteral("Telefon") : QStringLiteral("Phone"), p.phone.toHtmlEscaped());
    if (!p.clientNumber.isEmpty())
        html += QStringLiteral("<div><b>%1:</b> %2</div>")
                    .arg(pl ? QStringLiteral("Numer klienta") : QStringLiteral("Client number"), p.clientNumber.toHtmlEscaped());
    return html;
}

QString renderOfficialKsefBody(const KsefInvoice &inv, const QString &language, bool forQtTextDoc) {
    const bool pl = language.startsWith(QStringLiteral("pl"));
    const ExtendedFaDetails ext = parseExtendedDetails(inv.rawXml);

    const QString currency = inv.currency.isEmpty() ? QStringLiteral("PLN") : inv.currency;
    const QString ksefDateStr = ksefIssueDate(inv, pl);

    // 1. Header matching official Krajowy System e-Faktur PDF generator
    QString rightHeader;
    rightHeader += QStringLiteral("<div style=\"font-size:8.5pt;\">%1</div>")
                       .arg(pl ? QStringLiteral("Numer Faktury:") : QStringLiteral("Invoice Number:"));
    rightHeader += QStringLiteral("<div style=\"font-size:14pt;font-weight:bold;margin:1px 0 3px 0;\">%1</div>")
                       .arg(inv.invoiceNumber.toHtmlEscaped());
    rightHeader += QStringLiteral("<div style=\"font-size:9pt;font-weight:bold;margin-bottom:4px;\">%1</div>")
                       .arg(invoiceTypeTitle(ext.invoiceType, pl));
    if (!inv.ksefNumber.isEmpty()) {
        rightHeader += QStringLiteral("<div style=\"font-size:8pt;\"><b>%1:</b> %2</div>")
                           .arg(pl ? QStringLiteral("Numer KSeF") : QStringLiteral("KSeF Number"),
                                inv.ksefNumber.toHtmlEscaped());
    }
    if (!ksefDateStr.isEmpty()) {
        rightHeader += QStringLiteral("<div style=\"font-size:8pt;\"><b>%1:</b> %2</div>")
                           .arg(pl ? QStringLiteral("Data nadania numeru KSeF") : QStringLiteral("KSeF assignment date"),
                                ksefDateStr.toHtmlEscaped());
    }

    QString headerHtml = QStringLiteral(
        "<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr>"
        "<td width=\"48%\" valign=\"top\"><div class=\"brand\">%1</div></td>"
        "<td width=\"52%\" valign=\"top\" align=\"right\">%2</td>"
        "</tr></table>%3")
        .arg(pl ? QStringLiteral("Krajowy System e-Faktur") : QStringLiteral("National e-Invoicing System (KSeF)"),
             rightHeader, renderDivider());

    // 2. Sprzedawca | Nabywca (clean 2-column borderless layout)
    const QString sellerName = !ext.seller.name.isEmpty() ? ext.seller.name : inv.sellerName.simplified();
    const QString sellerNip = !ext.seller.nip.isEmpty() ? ext.seller.nip : inv.sellerNip;
    QString sellerHtml = QStringLiteral("<div class=\"sec\">%1</div>")
                             .arg(pl ? QStringLiteral("Sprzedawca") : QStringLiteral("Seller"));
    if (!sellerNip.isEmpty())
        sellerHtml += QStringLiteral("<div><b>NIP:</b> %1</div>").arg(sellerNip.toHtmlEscaped());
    if (!sellerName.isEmpty())
        sellerHtml += QStringLiteral("<div><b>%1:</b> %2</div>")
                          .arg(pl ? QStringLiteral("Nazwa") : QStringLiteral("Name"), sellerName.toHtmlEscaped());
    sellerHtml += renderAddressBlock(pl ? QStringLiteral("Adres") : QStringLiteral("Address"),
                                     ext.seller.addressLines, ext.seller.countryCode, pl);
    sellerHtml += renderContactBlock(ext.seller, pl);

    const QString buyerName = !ext.buyer.name.isEmpty() ? ext.buyer.name : inv.buyerName.simplified();
    const QString buyerNip = !ext.buyer.nip.isEmpty() ? ext.buyer.nip : inv.buyerNip;
    QString buyerHtml = QStringLiteral("<div class=\"sec\">%1</div>")
                            .arg(pl ? QStringLiteral("Nabywca") : QStringLiteral("Buyer"));
    if (!buyerNip.isEmpty())
        buyerHtml += QStringLiteral("<div><b>NIP:</b> %1</div>").arg(buyerNip.toHtmlEscaped());
    if (!buyerName.isEmpty())
        buyerHtml += QStringLiteral("<div><b>%1:</b> %2</div>")
                         .arg(pl ? QStringLiteral("Nazwa") : QStringLiteral("Name"), buyerName.toHtmlEscaped());
    buyerHtml += renderAddressBlock(pl ? QStringLiteral("Adres") : QStringLiteral("Address"),
                                    ext.buyer.addressLines, ext.buyer.countryCode, pl);
    buyerHtml += renderAddressBlock(pl ? QStringLiteral("Adres do korespondencji") : QStringLiteral("Correspondence address"),
                                    ext.buyer.correspLines, ext.buyer.correspCountryCode, pl);
    buyerHtml += renderContactBlock(ext.buyer, pl);
    if (!ext.buyer.jst.isEmpty() || !ext.buyer.gv.isEmpty()) {
        buyerHtml += QStringLiteral("<div style=\"margin-top:5px;\">");
        if (!ext.buyer.jst.isEmpty()) {
            const QString val = (ext.buyer.jst == QStringLiteral("1"))
                                    ? (pl ? QStringLiteral("TAK") : QStringLiteral("YES"))
                                    : (pl ? QStringLiteral("NIE") : QStringLiteral("NO"));
            buyerHtml += QStringLiteral("<div><b>%1:</b> %2</div>")
                             .arg(pl ? QStringLiteral("Faktura dotyczy jednostki podrzędnej JST")
                                     : QStringLiteral("Subordinate JST unit invoice"), val);
        }
        if (!ext.buyer.gv.isEmpty()) {
            const QString val = (ext.buyer.gv == QStringLiteral("1"))
                                    ? (pl ? QStringLiteral("TAK") : QStringLiteral("YES"))
                                    : (pl ? QStringLiteral("NIE") : QStringLiteral("NO"));
            buyerHtml += QStringLiteral("<div><b>%1:</b> %2</div>")
                             .arg(pl ? QStringLiteral("Faktura dotyczy członka grupy GV")
                                     : QStringLiteral("VAT group member invoice"), val);
        }
        buyerHtml += QStringLiteral("</div>");
    }

    QString partiesHtml = QStringLiteral(
        "<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr>"
        "<td width=\"49%\" valign=\"top\" style=\"padding-right:10px;\">%1</td>"
        "<td width=\"51%\" valign=\"top\" style=\"padding-left:10px;\">%2</td>"
        "</tr></table>%3")
        .arg(sellerHtml, buyerHtml, renderDivider());

    // 3. Podmiot inny 1, 2, ... (<Podmiot3>)
    QString thirdPartiesHtml;
    for (int i = 0; i < ext.thirdParties.size(); ++i) {
        const PartyDetails &tp = ext.thirdParties[i];
        QString leftCol;
        if (!tp.nip.isEmpty())
            leftCol += QStringLiteral("<div><b>NIP:</b> %1</div>").arg(tp.nip.toHtmlEscaped());
        if (!tp.name.isEmpty())
            leftCol += QStringLiteral("<div><b>%1:</b> %2</div>")
                           .arg(pl ? QStringLiteral("Nazwa") : QStringLiteral("Name"), tp.name.toHtmlEscaped());
        if (!tp.role.isEmpty() || !tp.roleOtherDesc.isEmpty()) {
            leftCol += QStringLiteral("<div><b>%1:</b> %2</div>")
                           .arg(pl ? QStringLiteral("Rola") : QStringLiteral("Role"),
                                thirdPartyRoleLabel(tp.role, tp.roleOtherDesc, pl).toHtmlEscaped());
        }
        QString rightCol;
        rightCol += renderAddressBlock(pl ? QStringLiteral("Adres") : QStringLiteral("Address"),
                                       tp.addressLines, tp.countryCode, pl, true);
        rightCol += renderContactBlock(tp, pl);
        thirdPartiesHtml += QStringLiteral(
            "<table class=\"layout keep\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"page-break-inside:avoid;\">"
            "<tr><td colspan=\"2\"><div class=\"sec\">%1 %2</div></td></tr>"
            "<tr>"
            "<td width=\"49%\" valign=\"top\" style=\"padding-right:10px;\">%3</td>"
            "<td width=\"51%\" valign=\"top\" style=\"padding-left:10px;\">%4</td>"
            "</tr></table>%5")
            .arg(pl ? QStringLiteral("Podmiot inny") : QStringLiteral("Other entity"))
            .arg(i + 1)
            .arg(leftCol, rightCol, renderDivider());
    }

    // 4. Szczegóły
    QString detailsLeft;
    detailsLeft += QStringLiteral("<div><b>%1:</b> %2</div>")
                       .arg(pl ? QStringLiteral("Data wystawienia, z zastrzeżeniem art. 106na ust. 1 ustawy")
                               : QStringLiteral("Issue date"),
                            formatDateDisplay(inv.issueDate, pl).toHtmlEscaped());
    detailsLeft += QStringLiteral("<div><b>%1:</b> %2</div>")
                       .arg(pl ? QStringLiteral("Kod waluty") : QStringLiteral("Currency code"),
                            currency.toHtmlEscaped());
    QString detailsRight;
    if (!ext.saleDate.isEmpty()) {
        detailsRight += QStringLiteral("<div><b>%1:</b> %2</div>")
                            .arg(pl ? QStringLiteral("Data dokonania lub zakończenia dostawy towarów lub wykonania usługi")
                                    : QStringLiteral("Date of supply or service completion"),
                                 formatDateDisplay(ext.saleDate, pl).toHtmlEscaped());
    }
    QString detailsHtml = QStringLiteral(
        "<table class=\"layout keep\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"page-break-inside:avoid;\">"
        "<tr><td colspan=\"2\"><div class=\"sec\">%1</div></td></tr>"
        "<tr>"
        "<td width=\"49%\" valign=\"top\" style=\"padding-right:10px;\">%2</td>"
        "<td width=\"51%\" valign=\"top\" style=\"padding-left:10px;\">%3</td>"
        "</tr></table>%4")
        .arg(pl ? QStringLiteral("Szczegóły") : QStringLiteral("Details"),
             detailsLeft, detailsRight, renderDivider());

    // 5. Pozycje (9 columns matching official MF PDF generator)
    QString rowsHtml;
    for (int i = 0; i < inv.lines.size(); ++i) {
        const InvoiceLine &l = inv.lines[i];
        const QString qtyRaw = (i < ext.lineQtyRaw.size()) ? ext.lineQtyRaw[i] : QString();
        bool rateNumeric = false;
        const double ratePct = l.vatRate.toDouble(&rateNumeric);
        double lineVat = (i < ext.lineVatAmounts.size() && ext.lineVatAmounts[i] >= 0.0)
                             ? ext.lineVatAmounts[i]
                             : (rateNumeric ? (l.netAmount * ratePct / 100.0) : 0.0);
        double lineGross = (i < ext.lineGrossAmounts.size() && ext.lineGrossAmounts[i] >= 0.0)
                               ? ext.lineGrossAmounts[i]
                               : (l.netAmount + lineVat);
        const QString rateDisp = rateNumeric ? (l.vatRate.toHtmlEscaped() + QStringLiteral("%"))
                                             : l.vatRate.toHtmlEscaped();
        rowsHtml += QStringLiteral(
            "<tr>"
            "<td align=\"center\">%1</td>"
            "<td>%2</td>"
            "<td align=\"right\">%3</td>"
            "<td align=\"right\">%4</td>"
            "<td align=\"center\">%5</td>"
            "<td align=\"right\">%6</td>"
            "<td align=\"right\">%7</td>"
            "<td align=\"right\">%8</td>"
            "<td align=\"right\">%9</td>"
            "</tr>")
            .arg(l.number)
            .arg(l.name.toHtmlEscaped())
            .arg(formatNumber(l.unitNetPrice, 2, pl))
            .arg(formatQuantity(qtyRaw, l.quantity, pl))
            .arg(l.unit.toHtmlEscaped())
            .arg(rateDisp)
            .arg(formatNumber(l.netAmount, 2, pl))
            .arg(formatNumber(lineGross, 2, pl))
            .arg(formatNumber(lineVat, 2, pl));
    }

    QString itemsHtml = QStringLiteral(
        "<div class=\"sec\">%1</div>"
        "<div style=\"margin-bottom:5px;font-size:8pt;\">%2 %3</div>"
        "<table class=\"grid\" width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"
        "<thead><tr>"
        "<th width=\"4%\">%4</th>"
        "<th width=\"26%\" align=\"left\">%5</th>"
        "<th width=\"10%\" align=\"right\">%6</th>"
        "<th width=\"9%\" align=\"right\">%7</th>"
        "<th width=\"7%\">%8</th>"
        "<th width=\"9%\" align=\"right\">%9</th>"
        "<th width=\"12%\" align=\"right\">%10</th>"
        "<th width=\"12%\" align=\"right\">%11</th>"
        "<th width=\"11%\" align=\"right\">%12</th>"
        "</tr></thead>"
        "<tbody>%13</tbody></table>"
        "<div align=\"right\" style=\"font-size:10pt;font-weight:bold;margin:8px 0 10px 0;\">%14: %15</div>")
        .arg(pl ? QStringLiteral("Pozycje") : QStringLiteral("Line items"),
             pl ? QStringLiteral("Faktura wystawiona w walucie") : QStringLiteral("Invoice issued in currency"),
             currency.toHtmlEscaped(),
             pl ? QStringLiteral("Lp.") : QStringLiteral("#"),
             pl ? QStringLiteral("Nazwa towaru lub usługi") : QStringLiteral("Goods or service name"),
             pl ? QStringLiteral("Cena jedn. netto") : QStringLiteral("Unit net price"),
             pl ? QStringLiteral("Ilość") : QStringLiteral("Qty"),
             pl ? QStringLiteral("Miara") : QStringLiteral("Unit"),
             pl ? QStringLiteral("Stawka podatku") : QStringLiteral("VAT rate"),
             pl ? QStringLiteral("Wartość sprzedaży netto") : QStringLiteral("Net value"),
             pl ? QStringLiteral("Wartość sprzedaży brutto") : QStringLiteral("Gross value"),
             pl ? QStringLiteral("Wartość sprzedaży vat") : QStringLiteral("VAT amount"),
             rowsHtml,
             pl ? QStringLiteral("Kwota należności ogółem") : QStringLiteral("Total invoice amount"),
             formatMoney(inv.grossAmount, currency, language));

    // 6. Podsumowanie stawek podatku (5 columns)
    QString vatRowsHtml;
    int vatIdx = 0;
    for (auto it = ext.vatSummary.constBegin(); it != ext.vatSummary.constEnd(); ++it) {
        if (!it->present)
            continue;
        ++vatIdx;
        vatRowsHtml += QStringLiteral(
            "<tr>"
            "<td align=\"center\">%1</td>"
            "<td>%2</td>"
            "<td align=\"right\">%3</td>"
            "<td align=\"right\">%4</td>"
            "<td align=\"right\">%5</td>"
            "</tr>")
            .arg(vatIdx)
            .arg((pl ? it->labelPl : it->labelEn).toHtmlEscaped())
            .arg(formatNumber(it->net, 2, pl))
            .arg(formatNumber(it->vat, 2, pl))
            .arg(formatNumber(it->net + it->vat, 2, pl));
    }
    if (vatIdx == 0 && (inv.netAmount > 0.0 || inv.grossAmount > 0.0)) {
        QString rateLabel = pl ? QStringLiteral("Ogółem") : QStringLiteral("Total");
        if (!inv.lines.isEmpty() && !inv.lines.first().vatRate.isEmpty()) {
            bool allSame = true;
            for (const InvoiceLine &l : inv.lines) {
                if (l.vatRate != inv.lines.first().vatRate) { allSame = false; break; }
            }
            if (allSame)
                rateLabel = inv.lines.first().vatRate + QStringLiteral("%");
        }
        vatRowsHtml = QStringLiteral(
            "<tr><td align=\"center\">1</td><td>%1</td>"
            "<td align=\"right\">%2</td><td align=\"right\">%3</td><td align=\"right\">%4</td></tr>")
            .arg(rateLabel.toHtmlEscaped(),
                 formatNumber(inv.netAmount, 2, pl),
                 formatNumber(inv.vatAmount, 2, pl),
                 formatNumber(inv.grossAmount, 2, pl));
    }
    QString vatSummaryHtml;
    if (!vatRowsHtml.isEmpty()) {
        vatSummaryHtml = QStringLiteral(
            "<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr><td>"
            "<div class=\"sec\">%1</div>"
            "<table class=\"grid\" width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"
            "<thead><tr>"
            "<th width=\"6%\">%2</th>"
            "<th width=\"28%\" align=\"left\">%3</th>"
            "<th width=\"22%\" align=\"right\">%4</th>"
            "<th width=\"22%\" align=\"right\">%5</th>"
            "<th width=\"22%\" align=\"right\">%6</th>"
            "</tr></thead>"
            "<tbody>%7</tbody></table></td></tr></table>")
            .arg(pl ? QStringLiteral("Podsumowanie stawek podatku") : QStringLiteral("Tax rate summary"),
                 pl ? QStringLiteral("Lp.") : QStringLiteral("#"),
                 pl ? QStringLiteral("Stawka podatku") : QStringLiteral("Tax rate"),
                 pl ? QStringLiteral("Kwota netto") : QStringLiteral("Net amount"),
                 pl ? QStringLiteral("Kwota podatku") : QStringLiteral("Tax amount"),
                 pl ? QStringLiteral("Kwota brutto") : QStringLiteral("Gross amount"),
                 vatRowsHtml);
    }

    // 7. Adnotacje (only when special flags are active)
    QString annotationsHtml;
    QStringList activeAnn;
    if (ext.cashAccounting) activeAnn << (pl ? QStringLiteral("Metoda kasowa") : QStringLiteral("Cash accounting"));
    if (ext.selfBilling) activeAnn << (pl ? QStringLiteral("Samofakturowanie") : QStringLiteral("Self-billing"));
    if (ext.reverseCharge) activeAnn << (pl ? QStringLiteral("Odwrotne obciążenie") : QStringLiteral("Reverse charge"));
    if (ext.splitPayment) activeAnn << (pl ? QStringLiteral("Mechanizm podzielonej płatności") : QStringLiteral("Split payment mechanism"));
    if (!activeAnn.isEmpty()) {
        annotationsHtml = renderDivider()
                          + QStringLiteral("<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr><td>"
                                           "<div class=\"sec\">%1</div><div>%2</div></td></tr></table>")
                                .arg(pl ? QStringLiteral("Adnotacje") : QStringLiteral("Annotations"),
                                     activeAnn.join(QStringLiteral(" &bull; ")));
    }

    // 8. Rozliczenie
    QString settlementHtml;
    if (!ext.charges.isEmpty() || !ext.deductions.isEmpty() || ext.hasAmountDue || ext.hasAmountToSettle) {
        QString settlementInner = QStringLiteral("<div class=\"sec\">%1</div>")
                                      .arg(pl ? QStringLiteral("Rozliczenie") : QStringLiteral("Settlement"));
        if (!ext.charges.isEmpty()) {
            QString cRows;
            for (const SettlementItem &c : ext.charges) {
                cRows += QStringLiteral("<tr><td>%1</td><td align=\"right\">%2</td></tr>")
                             .arg(c.reason.toHtmlEscaped(), formatMoney(c.amount, currency, language));
            }
            if (ext.chargesSum > 0.0) {
                cRows += QStringLiteral("<tr><td align=\"right\"><b>%1</b></td><td align=\"right\"><b>%2</b></td></tr>")
                             .arg(pl ? QStringLiteral("Suma obciążeń") : QStringLiteral("Total charges"),
                                  formatMoney(ext.chargesSum, currency, language));
            }
            settlementInner += QStringLiteral(
                "<div class=\"subhead-top\">%1</div>"
                "<table class=\"grid\" width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"
                "<thead><tr><th width=\"78%\" align=\"left\">%2</th><th width=\"22%\" align=\"right\">%3</th></tr></thead>"
                "<tbody>%4</tbody></table>")
                .arg(pl ? QStringLiteral("Obciążenia") : QStringLiteral("Charges"),
                     pl ? QStringLiteral("Powód obciążenia") : QStringLiteral("Reason"),
                     pl ? QStringLiteral("Kwota") : QStringLiteral("Amount"),
                     cRows);
        }
        if (!ext.deductions.isEmpty()) {
            QString dRows;
            for (const SettlementItem &d : ext.deductions) {
                dRows += QStringLiteral("<tr><td>%1</td><td align=\"right\">%2</td></tr>")
                             .arg(d.reason.toHtmlEscaped(), formatMoney(d.amount, currency, language));
            }
            if (ext.deductionsSum > 0.0) {
                dRows += QStringLiteral("<tr><td align=\"right\"><b>%1</b></td><td align=\"right\"><b>%2</b></td></tr>")
                             .arg(pl ? QStringLiteral("Suma odliczeń") : QStringLiteral("Total deductions"),
                                  formatMoney(ext.deductionsSum, currency, language));
            }
            settlementInner += QStringLiteral(
                "<div class=\"subhead\">%1</div>"
                "<table class=\"grid\" width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"
                "<thead><tr><th width=\"78%\" align=\"left\">%2</th><th width=\"22%\" align=\"right\">%3</th></tr></thead>"
                "<tbody>%4</tbody></table>")
                .arg(pl ? QStringLiteral("Odliczenia") : QStringLiteral("Deductions"),
                     pl ? QStringLiteral("Powód odliczenia") : QStringLiteral("Reason"),
                     pl ? QStringLiteral("Kwota") : QStringLiteral("Amount"),
                     dRows);
        }
        if (ext.hasAmountDue) {
            settlementInner += QStringLiteral("<div align=\"right\" style=\"font-size:10pt;font-weight:bold;margin:6px 0 2px 0;\">%1: %2</div>")
                                   .arg(pl ? QStringLiteral("Do zapłaty") : QStringLiteral("Amount due"),
                                        formatMoney(ext.amountDue, currency, language));
        }
        if (ext.hasAmountToSettle) {
            settlementInner += QStringLiteral("<div align=\"right\" style=\"font-size:10pt;font-weight:bold;margin:6px 0 2px 0;\">%1: %2</div>")
                                   .arg(pl ? QStringLiteral("Do rozliczenia") : QStringLiteral("Amount to settle"),
                                        formatMoney(ext.amountToSettle, currency, language));
        }
        settlementHtml = renderDivider()
                         + QStringLiteral("<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr><td>%1</td></tr></table>")
                               .arg(settlementInner);
    }

    // 9. Płatność
    QString paymentHtml;
    if (!ext.paymentMethod.isEmpty() || !inv.dueDate.isEmpty() || !inv.bankAccount.isEmpty()) {
        QString payLeft;
        if (!ext.paymentMethod.isEmpty()) {
            payLeft += QStringLiteral("<div><b>%1:</b> %2</div>")
                           .arg(pl ? QStringLiteral("Forma płatności") : QStringLiteral("Payment method"),
                                paymentMethodLabel(ext.paymentMethod, pl).toHtmlEscaped());
        }
        if (!inv.dueDate.isEmpty()) {
            payLeft += QStringLiteral("<div><b>%1:</b> %2</div>")
                           .arg(pl ? QStringLiteral("Termin płatności") : QStringLiteral("Payment due date"),
                                formatDateDisplay(inv.dueDate, pl).toHtmlEscaped());
        }
        QString payRight;
        if (!inv.bankAccount.isEmpty()) {
            payRight += QStringLiteral("<div class=\"subhead-top\">%1</div>")
                            .arg(pl ? QStringLiteral("Rachunek bankowy") : QStringLiteral("Bank account"));
            payRight += QStringLiteral("<div><b>%1:</b> <span style=\"font-family:monospace;\">%2</span></div>")
                            .arg(pl ? QStringLiteral("Pełny numer rachunku") : QStringLiteral("Account number"),
                                 formatIban(inv.bankAccount));
            if (!ext.bankName.isEmpty()) {
                payRight += QStringLiteral("<div><b>%1:</b> %2</div>")
                                .arg(pl ? QStringLiteral("Nazwa banku") : QStringLiteral("Bank name"),
                                     ext.bankName.toHtmlEscaped());
            }
        }
        paymentHtml = renderDivider() + QStringLiteral(
            "<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\">"
            "<tr><td colspan=\"2\"><div class=\"sec\">%1</div></td></tr>"
            "<tr>"
            "<td width=\"45%\" valign=\"top\" style=\"padding-right:10px;\">%2</td>"
            "<td width=\"55%\" valign=\"top\" style=\"padding-left:10px;\">%3</td>"
            "</tr></table>")
            .arg(pl ? QStringLiteral("Płatność") : QStringLiteral("Payment"), payLeft, payRight);
    }

    // 10. Dodatkowy opis
    QVector<AdditionalNote> notes = inv.additionalNotes;
    if (notes.isEmpty() && !inv.rawXml.isEmpty()) {
        KsefInvoice tmp;
        if (FaParser::parseFaXml(inv.rawXml, &tmp))
            notes = tmp.additionalNotes;
    }
    QString notesHtml;
    if (!notes.isEmpty()) {
        QString nRows;
        for (int i = 0; i < notes.size(); ++i) {
            const AdditionalNote &n = notes[i];
            nRows += QStringLiteral(
                "<tr>"
                "<td align=\"center\">%1</td>"
                "<td align=\"center\">%2</td>"
                "<td><b>%3</b></td>"
                "<td>%4</td>"
                "</tr>")
                .arg(i + 1)
                .arg(n.lineNumber > 0 ? QString::number(n.lineNumber) : QStringLiteral("-"))
                .arg(n.key.toHtmlEscaped(), n.value.toHtmlEscaped());
        }
        notesHtml = renderDivider() + QStringLiteral(
            "<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr><td>"
            "<div class=\"sec\">%1</div>"
            "<table class=\"grid\" width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"
            "<thead><tr>"
            "<th width=\"6%\">%2</th>"
            "<th width=\"10%\">%3</th>"
            "<th width=\"20%\" align=\"left\">%4</th>"
            "<th width=\"64%\" align=\"left\">%5</th>"
            "</tr></thead>"
            "<tbody>%6</tbody></table></td></tr></table>")
            .arg(pl ? QStringLiteral("Dodatkowy opis") : QStringLiteral("Additional description"),
                 pl ? QStringLiteral("Lp.") : QStringLiteral("#"),
                 pl ? QStringLiteral("Nr wiersza") : QStringLiteral("Row"),
                 pl ? QStringLiteral("Klucz") : QStringLiteral("Key"),
                 pl ? QStringLiteral("Wartość") : QStringLiteral("Value"),
                 nRows);
    }

    // 11. Stopka (Rejestry KRS/REGON/BDO + StopkaFaktury)
    QString footerHtml;
    if (!ext.krs.isEmpty() || !ext.regon.isEmpty() || !ext.bdo.isEmpty() || !ext.footerNotes.isEmpty()) {
        QString footerInner = QStringLiteral("<div class=\"sec\">%1</div>")
                                  .arg(pl ? QStringLiteral("Stopka") : QStringLiteral("Footer"));
        if (!ext.krs.isEmpty() || !ext.regon.isEmpty() || !ext.bdo.isEmpty()) {
            int colCount = (!ext.krs.isEmpty() ? 1 : 0) + (!ext.regon.isEmpty() ? 1 : 0) + (!ext.bdo.isEmpty() ? 1 : 0);
            const int pct = colCount > 0 ? (100 / colCount) : 100;
            QString regHeaders;
            QString regCells;
            if (!ext.krs.isEmpty()) {
                regHeaders += QStringLiteral("<th width=\"%1%\" align=\"left\">KRS</th>").arg(pct);
                regCells += QStringLiteral("<td>%1</td>").arg(ext.krs.toHtmlEscaped());
            }
            if (!ext.regon.isEmpty()) {
                regHeaders += QStringLiteral("<th width=\"%1%\" align=\"left\">REGON</th>").arg(pct);
                regCells += QStringLiteral("<td>%1</td>").arg(ext.regon.toHtmlEscaped());
            }
            if (!ext.bdo.isEmpty()) {
                regHeaders += QStringLiteral("<th width=\"%1%\" align=\"left\">BDO</th>").arg(pct);
                regCells += QStringLiteral("<td>%1</td>").arg(ext.bdo.toHtmlEscaped());
            }
            footerInner += QStringLiteral(
                "<div class=\"subhead-top\">%1</div>"
                "<table class=\"grid\" width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">"
                "<thead><tr>%2</tr></thead><tbody><tr>%3</tr></tbody></table>")
                .arg(pl ? QStringLiteral("Rejestry") : QStringLiteral("Registries"), regHeaders, regCells);
        }
        for (const QString &fn : ext.footerNotes)
            footerInner += QStringLiteral("<div style=\"margin-top:4px;\">%1</div>").arg(fn.toHtmlEscaped());
        footerHtml = renderDivider()
                     + QStringLiteral("<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\"><tr><td>%1</td></tr></table>")
                           .arg(footerInner);
    }

    // 12. Official KSeF 2.0 Verification QR Code (KOD I)
    QString qrHtml;
    if (!inv.ksefNumber.isEmpty() && !sellerNip.isEmpty()) {
        const QString qrUrl = QrCode::buildKsefVerificationUrl(inv);
        const QString qrUri = QrCode::renderPngDataUri(qrUrl, 6);
        if (!qrUri.isEmpty()) {
            QString formattedKsef = inv.ksefNumber.toHtmlEscaped();
            const qsizetype secondDash = formattedKsef.indexOf('-', formattedKsef.indexOf('-') + 1);
            if (secondDash > 0)
                formattedKsef.insert(secondDash + 1, QStringLiteral("<br>"));
            const int qrDim = forQtTextDoc ? 112 : 132;
            qrHtml = renderDivider() + QStringLiteral(
                "<table class=\"layout\" width=\"100%\" cellspacing=\"0\" cellpadding=\"0\">"
                "<tr><td colspan=\"2\"><div class=\"sec\">%1</div></td></tr>"
                "<tr>"
                "<td width=\"136\" align=\"center\" valign=\"top\">"
                "<img src=\"%2\" width=\"%3\" height=\"%3\">"
                "<div style=\"font-family:monospace;font-size:7pt;margin-top:3px;\">%4</div>"
                "</td>"
                "<td valign=\"middle\" style=\"padding-left:14px;font-size:8pt;color:#333333;\">"
                "<div style=\"margin-bottom:4px;\">%5</div>"
                "<div style=\"font-family:monospace;font-size:7.5pt;color:#1d4ed8;\">%6</div>"
                "</td></tr></table>")
                .arg(pl ? QStringLiteral("Sprawdź, czy Twoja faktura znajduje się w KSeF!")
                        : QStringLiteral("Verify whether your invoice is registered in KSeF!"),
                     qrUri)
                .arg(qrDim)
                .arg(formattedKsef,
                     pl ? QStringLiteral("Zeskanuj kod QR lub otwórz link weryfikacyjny, aby potwierdzić poprawność faktury w Krajowym Systemie e-Faktur:")
                        : QStringLiteral("Scan the QR code or open the verification link to confirm this invoice in KSeF:"),
                     qrUrl.toHtmlEscaped());
        }
    }

    return headerHtml + partiesHtml + thirdPartiesHtml + detailsHtml + itemsHtml
           + vatSummaryHtml + annotationsHtml + settlementHtml + paymentHtml
           + notesHtml + footerHtml + qrHtml;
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
    const QString title = pl ? QStringLiteral("Krajowy System e-Faktur") : QStringLiteral("KSeF Invoice");
    return QStringLiteral(
        "<!DOCTYPE html>\n<html lang=\"%1\"><head><meta charset=\"utf-8\">\n"
        "<title>%2 - %3</title>\n"
        "<style>\n"
        "body{font-family:system-ui,-apple-system,'DejaVu Sans',sans-serif;color:#111111;max-width:860px;margin:28px auto;padding:0 24px;font-size:9pt;line-height:1.42}\n"
        ".brand{font-size:17pt;font-weight:700;color:#111111}\n"
        ".sec{font-size:10.5pt;font-weight:700;color:#111111;margin:8px 0 6px 0}\n"
        ".subhead{font-size:8.5pt;font-weight:700;color:#111111;margin:7px 0 2px 0}\n"
        ".subhead-top{font-size:8.5pt;font-weight:700;color:#111111;margin:0 0 2px 0}\n"
        "table.sep{width:100%;border-collapse:collapse;margin:10px 0}\n"
        "table.layout{width:100%;border-collapse:collapse}\n"
        "table.grid{width:100%;border-collapse:collapse;margin-top:4px;margin-bottom:6px;font-size:8pt}\n"
        "table.grid th{background:#f3f4f6;border:1px solid #9ca3af;padding:5px 6px;font-weight:700;color:#111111}\n"
        "table.grid td{border:1px solid #b0b5bc;padding:5px 6px;vertical-align:top}\n"
        "</style></head><body>\n%4\n</body></html>\n")
        .arg(pl ? QStringLiteral("pl") : QStringLiteral("en"),
             title, inv.invoiceNumber.toHtmlEscaped(),
             renderOfficialKsefBody(inv, language, false));
}

QString FaParser::renderInvoicePrintHtml(const KsefInvoice &inv, const QString &language) {
    // Table-based HTML4 layout matching the official Polish Ministry of Finance KSeF PDF generator
    // (CIRFMF/ksef-pdf-generator) for Qt's QTextDocument PDF export & native printing.
    return QStringLiteral(
        "<html><head><meta charset=\"utf-8\">"
        "<style>"
        "body { font-family: 'DejaVu Sans', Arial, sans-serif; color: #111111; font-size: 8.5pt; }"
        ".brand { font-size: 16pt; font-weight: bold; color: #111111; }"
        ".sec { font-size: 10pt; font-weight: bold; color: #111111; margin: 6px 0 4px 0; }"
        ".subhead { font-size: 8.5pt; font-weight: bold; color: #111111; margin: 6px 0 2px 0; }"
        ".subhead-top { font-size: 8.5pt; font-weight: bold; color: #111111; margin: 0 0 2px 0; }"
        "table.sep { width: 100%; border-collapse: collapse; margin: 8px 0; }"
        "table.layout { width: 100%; border-collapse: collapse; }"
        "table.grid { width: 100%; border-collapse: collapse; margin-top: 3px; margin-bottom: 5px; }"
        "table.grid th { background-color: #f3f4f6; border: 1px solid #9ca3af; padding: 4px 5px; font-size: 7.5pt; font-weight: bold; color: #111111; }"
        "table.grid td { border: 1px solid #b0b5bc; padding: 4px 5px; font-size: 7.5pt; vertical-align: top; }"
        "</style></head><body>%1</body></html>")
        .arg(renderOfficialKsefBody(inv, language, true));
}
