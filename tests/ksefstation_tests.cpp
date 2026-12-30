#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "faparser.h"
#include "qrcode.h"
#include "theme.h"
#include "translator.h"
#include "vault.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

#ifndef Q_OS_WIN
int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}
#endif

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class KsefStationTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void nipValidationChecksPolishChecksum() {
        QVERIFY(Vault::validateNip("5261040828"));
        QVERIFY(Vault::validateNip("526-104-08-28"));
        QVERIFY(Vault::validateNip("6762484560"));
        QVERIFY(Vault::validateNip("5833162278"));
        QVERIFY(Vault::validateNip("8971789626"));
        QVERIFY(Vault::validateNip("7792451206"));
        QVERIFY(Vault::validateNip("5213017228"));
        QVERIFY(!Vault::validateNip("5261040829"));
        QVERIFY(!Vault::validateNip("12345"));
    }

    void vaultEncryptsAndPersistsAtomically() {
        QTemporaryDir dir;
        Vault vault(dir.filePath("vault.json"), "test-master-passphrase");
        const QString secret = "20261229-TOKEN-SECRET-XYZ";
        const QString encrypted = vault.encryptSecret(secret);
#ifdef Q_OS_WIN
        QVERIFY(encrypted.startsWith("enc:dpapi:v1:"));
#else
        QVERIFY(encrypted.startsWith("enc:v1:"));
#endif
        QVERIFY(!encrypted.contains(secret));
        QCOMPARE(vault.decryptSecret(encrypted), secret);

        // Wrong passphrase must fail GCM authentication tag check.
        Vault wrongVault(dir.filePath("vault.json"), "wrong-passphrase");
        QVERIFY(wrongVault.decryptSecret(encrypted).isEmpty());

        MasterCertificate cert;
        QVector<KsefAccount> accs;
        QVector<KsefInvoice> invs;
        KsefClient::buildDemoWorkspace(&cert, &accs, &invs);
        QVERIFY(vault.save(cert, accs, invs));

        MasterCertificate loadedCert;
        QVector<KsefAccount> loadedAccs;
        QVector<KsefInvoice> loadedInvs;
        QVERIFY(vault.load(&loadedCert, &loadedAccs, &loadedInvs));
        QCOMPARE(loadedCert.ownerNip, cert.ownerNip);
        QCOMPARE(loadedAccs.size(), accs.size());
        QCOMPARE(loadedInvs.size(), invs.size());
    }

    void faParserParsesXmlAndRendersPolishHtml() {
        MasterCertificate cert;
        QVector<KsefAccount> accs;
        QVector<KsefInvoice> invs;
        KsefClient::buildDemoWorkspace(&cert, &accs, &invs);
        QVERIFY(!invs.isEmpty());

        KsefInvoice parsed;
        QVERIFY(FaParser::parseFaXml(invs.first().rawXml, &parsed));
        QCOMPARE(parsed.invoiceNumber, invs.first().invoiceNumber);
        QVERIFY(parsed.grossAmount > 0.0);
        QVERIFY(!parsed.lines.isEmpty());

        QVERIFY(FaParser::parseUpoXml(invs.first().upoXml, &parsed));
        QVERIFY(!parsed.upoReference.isEmpty());
        QVERIFY(!parsed.upoHash.isEmpty());

        const QString plHtml = FaParser::renderInvoiceHtml(invs.first(), "pl");
        QVERIFY(plHtml.contains("Krajowy System e-Faktur"));
        QVERIFY(plHtml.contains("Kwota należności ogółem"));
        QVERIFY(plHtml.contains("Podsumowanie stawek podatku"));

        // Verify <DodatkowyOpis>, <Rozliczenie>, <Podmiot3>, <Platnosc>, and <Stopka> in FA(3) print HTML.
        const QString xmlWithNotes = QStringLiteral(
            "<Faktura><Naglowek><KodFormularza kodSystemowy=\"FA (3)\">FA</KodFormularza></Naglowek>"
            "<Podmiot1><DaneIdentyfikacyjne><NIP>5252344078</NIP><Nazwa>Wodociagi</Nazwa></DaneIdentyfikacyjne>"
            "<Adres><KodKraju>PL</KodKraju><AdresL1>ul. Kilinskiego 25A</AdresL1></Adres></Podmiot1>"
            "<Podmiot2><DaneIdentyfikacyjne><NIP>5261040828</NIP><Nazwa>WM Sloneczna</Nazwa></DaneIdentyfikacyjne>"
            "<Adres><KodKraju>PL</KodKraju><AdresL1>Jodlownik 27</AdresL1></Adres><NrKlienta>377013</NrKlienta><JST>2</JST><GV>2</GV></Podmiot2>"
            "<Podmiot3><DaneIdentyfikacyjne><NIP>5213017228</NIP><Nazwa>Zarzadca Sp.</Nazwa></DaneIdentyfikacyjne>"
            "<Rola>2</Rola></Podmiot3>"
            "<Fa><KodWaluty>PLN</KodWaluty><P_1>2026-12-24</P_1><P_2>WOD/1/2026</P_2><P_6>2026-12-24</P_6>"
            "<P_13_2>1172.30</P_13_2><P_14_2>93.79</P_14_2><P_15>1266.09</P_15>"
            "<RodzajFaktury>VAT</RodzajFaktury>"
            "<DodatkowyOpis><NrWiersza>1</NrWiersza><Klucz>ODCZYT</Klucz>"
            "<Wartosc>Odczyt radiowy 13.29m3</Wartosc></DodatkowyOpis>"
            "<DodatkowyOpis><NrWiersza>1</NrWiersza><Klucz>POSESJA</Klucz>"
            "<Wartosc>ul. Sloneczna 12</Wartosc></DodatkowyOpis>"
            "<Rozliczenie><Obciazenia><Kwota>708.74</Kwota><Powod>Zaleglosc WOD/137155/2026</Powod></Obciazenia>"
            "<SumaObciazen>708.74</SumaObciazen><DoZaplaty>1974.83</DoZaplaty></Rozliczenie>"
            "<Platnosc><FormaPlatnosci>6</FormaPlatnosci><RachunekBankowy><NrRB>93109000049650000003770137</NrRB>"
            "<NazwaBanku>Santander Bank</NazwaBanku></RachunekBankowy></Platnosc></Fa>"
            "<Stopka><Rejestry><REGON>890611183</REGON><BDO>000103722</BDO></Rejestry></Stopka></Faktura>");
        KsefInvoice noted;
        QVERIFY(FaParser::parseFaXml(xmlWithNotes, &noted));
        QCOMPARE(noted.additionalNotes.size(), 2);
        QCOMPARE(noted.additionalNotes[0].key, QString("ODCZYT"));
        QCOMPARE(noted.additionalNotes[1].key, QString("POSESJA"));
        const QString printHtml = FaParser::renderInvoicePrintHtml(noted, "pl");
        QVERIFY(printHtml.contains("Krajowy System e-Faktur"));
        QVERIFY(printHtml.contains("Faktura podstawowa"));
        QVERIFY(printHtml.contains("Podmiot inny 1"));
        QVERIFY(printHtml.contains("Podsumowanie stawek podatku"));
        QVERIFY(printHtml.contains("8% lub 7%"));
        QVERIFY(printHtml.contains("Dodatkowy opis"));
        QVERIFY(printHtml.contains("ODCZYT"));
        QVERIFY(printHtml.contains("Odczyt radiowy 13.29m3"));
        QVERIFY(printHtml.contains("POSESJA"));
        QVERIFY(printHtml.contains("Do zapłaty"));
        QVERIFY(printHtml.contains("1&nbsp;974,83 PLN"));
        QVERIFY(printHtml.contains("Zaleglosc WOD/137155/2026"));
        QVERIFY(printHtml.contains("Odbiorca"));
        QVERIFY(printHtml.contains("377013"));
        QVERIFY(printHtml.contains("Przelew"));
        QVERIFY(printHtml.contains("Santander Bank"));
        QVERIFY(printHtml.contains("890611183"));
        QVERIFY(printHtml.contains("000103722"));

        // Verify KSeF 2.0 KOD I QR URL format and scannable QR image rendering.
        const QString qrUrl = QrCode::buildKsefVerificationUrl(invs.first());
        QVERIFY(qrUrl.startsWith("https://qr.ksef.mf.gov.pl/invoice/5252344078/28-12-2026/"));
        const QImage qrImg = QrCode::renderImage(qrUrl, 6);
        QVERIFY(!qrImg.isNull());
        QVERIFY(qrImg.width() > 150);
        QVERIFY(FaParser::renderInvoicePrintHtml(invs.first(), "pl").contains("data:image/png;base64,"));
    }

    void backendManagesAccountsSyncsAndExports() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vault.json"), "secret", true);
        QCOMPARE(backend.totalAccounts(), 5);
        QVERIFY(backend.totalInvoices() >= 7);
        QVERIFY(backend.expiringCount() >= 1);

        // Add a new property account and sync it without 2FA.
        const QString newId = backend.addAccount("WM Nowa 10", "5252344078", "master_cert", "demo", "", "");
        QVERIFY(!newId.isEmpty());
        QCOMPARE(backend.totalAccounts(), 6);

        backend.syncAccount(newId);
        QTRY_VERIFY(!backend.syncing());
        QCOMPARE(backend.lastEventCode(), QString("sync_done"));

        // Export HTML, PDF, XML, and UPO atomically.
        const QString ksefNum = backend.selectedKsefNumber();
        QVERIFY(!ksefNum.isEmpty());
        const QString htmlPath = backend.exportInvoiceHtml(ksefNum, "pl", dir.path());
        const QString pdfPath = backend.exportInvoicePdf(ksefNum, "pl", dir.path());
        const QString xmlPath = backend.exportInvoiceXml(ksefNum, dir.path());
        const QString upoPath = backend.exportUpoXml(ksefNum, dir.path());
        QVERIFY(QFile::exists(htmlPath));
        QVERIFY(QFile::exists(pdfPath));
        QFile pdfFile(pdfPath);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        QVERIFY(pdfFile.read(5).startsWith("%PDF-"));
        QVERIFY(QFile::exists(xmlPath));
        QVERIFY(QFile::exists(upoPath));

        // Workflow status update persists.
        backend.setInvoiceStatus(ksefNum, "paid");
        QCOMPARE(backend.selectedInvoice().value("status").toString(), QString("paid"));

        // Onboarding completion persists across reloads.
        QVERIFY(!backend.onboardingCompleted());
        backend.completeOnboarding();
        QVERIFY(backend.onboardingCompleted());

        Backend reloaded(dir.filePath("vault.json"), "secret", true);
        QVERIFY(reloaded.onboardingCompleted());

        // Renaming an account updates the account and its invoices cleanly.
        QVERIFY(backend.renameAccount(newId, "WM Nowa 10 — Budynek B"));
        QCOMPARE(backend.lastEventCode(), QString("account_renamed"));

        // Removing an account removes it and persists cleanly.
        QVERIFY(backend.removeAccount(newId));
        QCOMPARE(backend.totalAccounts(), 5);

        // Filtering managed accounts by name or NIP works cleanly.
        backend.setAccountSearchQuery("Gdańsk");
        QCOMPARE(backend.accounts().size(), 1);
        backend.setAccountSearchQuery("");
        QCOMPARE(backend.accounts().size(), 5);

        // Invalid certificate/key surfaces a clear error message.
        QVERIFY(!backend.configureMasterCert("Test Cert", "5213017228", "not-a-cert", "not-a-key", "secret", ""));
        QVERIFY(!backend.lastErrorMessage().isEmpty());
        backend.clearError();
        QVERIFY(backend.lastErrorMessage().isEmpty());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

#ifndef Q_OS_WIN
    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }
#endif

    void translatorSupportsPolishAndOverride() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCOMPARE(translator.language(), QString("en"));
        translator.setOverrideLanguage("pl");
        QCOMPARE(translator.language(), QString("pl"));
        QCOMPARE(translator.translate("Main", "KSeF Station"), QString("Stacja KSeF"));
        QCOMPARE(translator.translate("Main", "%Ln accounts", nullptr, 1), QString("%Ln podmiot"));
        QCOMPARE(translator.translate("Main", "%Ln accounts", nullptr, 3), QString("%Ln podmioty"));
        QCOMPARE(translator.translate("Main", "%Ln accounts", nullptr, 5), QString("%Ln podmiotów"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("vault.json"), "secret", true);

        QQmlApplicationEngine engine;
        QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Verify onboarding opens on first launch, then completes and unlocks shortcuts.
        auto *onboarding = window->findChild<QObject *>("onboardingDialog");
        QVERIFY(onboarding);
        QTRY_VERIFY(onboarding->property("opened").toBool());
        backend.completeOnboarding();
        QMetaObject::invokeMethod(onboarding, "close");
        QTRY_VERIFY(!onboarding->property("visible").toBool());

        // Verify accent foreground contrast on the Sync All button.
        auto *syncBtn = item(window->contentItem(), "syncAllButton");
        QVERIFY(syncBtn);
        QCOMPARE(syncBtn->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // Press Space to trigger sync all without 2FA.
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(!backend.syncing());

        // Press N to open Add Account dialog, Escape to close.
        auto *addDlg = window->findChild<QObject *>("addAccountDialog");
        QVERIFY(addDlg);
        QTest::keyClick(window, 'n');
        QTRY_VERIFY(addDlg->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!addDlg->property("visible").toBool());

        // Press ? to open Help overlay, Escape to close.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Live Polish language switch updates window title.
        translator.setOverrideLanguage("pl");
        QTRY_COMPARE(window->title(), QString("Stacja KSeF"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(KsefStationTests)
#include "ksefstation_tests.moc"
