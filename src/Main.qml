import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1240
    height: 780
    minimumWidth: 900
    minimumHeight: 560
    visible: true
    title: qsTr("KSeF Station")
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool typing: addAccountDialog.opened || masterCertDialog.opened || onboardingDialog.opened || removeAccountDialog.opened || renameAccountDialog.opened || discoverNipsDialog.opened || searchField.activeFocus || accountSearchField.activeFocus
    // Inspector tab: 0 = Preview, 1 = FA XML, 2 = UPO
    property int inspectorTab: 0

    Component.onCompleted: {
        if (!backend.onboardingCompleted)
            onboardingDialog.open()
    }

    function formatPln(amount, currency) {
        const lang = translator.language
        const cur = currency || "PLN"
        return Number(amount || 0).toLocaleString(Qt.locale(), "f", 2) + " " + cur
    }

    function statusColor(status) {
        if (status === "connected" || status === "paid")
            return theme.colors.green || "#22c55e"
        if (status === "expiring" || status === "approved" || status === "syncing")
            return theme.colors.yellow || "#eab308"
        if (status === "expired" || status === "error")
            return theme.colors.red || "#ef4444"
        return theme.accent
    }

    function statusLabel(status) {
        if (status === "new") return qsTr("New")
        if (status === "approved") return qsTr("Approved")
        if (status === "paid") return qsTr("Paid")
        if (status === "connected") return qsTr("Connected")
        if (status === "syncing") return qsTr("Syncing")
        if (status === "expiring") return qsTr("Expiring soon")
        if (status === "expired") return qsTr("Expired")
        if (status === "error") return qsTr("Error")
        return qsTr("Ready")
    }

    function eventBannerText() {
        const code = backend.lastEventCode
        if (code === "sync_done")
            return qsTr("Synced %1 accounts without 2FA").arg(backend.lastEventArg)
        if (code === "sync_error")
            return qsTr("Sync error: %1").arg(backend.lastEventArg)
        if (code === "account_added")
            return qsTr("Added account: %1").arg(backend.lastEventArg)
        if (code === "account_renamed")
            return qsTr("Renamed account: %1").arg(backend.lastEventArg)
        if (code === "cert_saved")
            return qsTr("Saved Master Certificate: %1").arg(backend.lastEventArg)
        if (code === "exported")
            return qsTr("Exported to %1").arg(backend.lastEventArg)
        if (code === "printed")
            return qsTr("Sent to printer: %1").arg(backend.lastEventArg)
        if (code === "demo_loaded")
            return qsTr("Demo workspace loaded")
        if (code === "update_available")
            return qsTr("Update available: %1").arg(backend.lastEventArg)
        if (code === "up_to_date")
            return qsTr("App is up to date (%1)").arg(backend.lastEventArg)
        if (code === "nips_discovered")
            return qsTr("Imported %1 new NIPs from KSeF").arg(backend.lastEventArg)
        return ""
    }

    function urlToLocalPath(fileUrl) {
        let p = String(fileUrl || "")
        if (p.startsWith("file:///")) {
            p = decodeURIComponent(p.slice(8))
            // Keep leading slash on Unix paths; strip it on Windows drive paths (C:/...).
            if (!/^[A-Za-z]:\//.test(p))
                p = "/" + p
        }
        return p
    }

    FileDialog {
        id: certFilePicker
        title: qsTr("Select X.509 Certificate (.crt / .pem)")
        nameFilters: [qsTr("Certificates (*.crt *.cer *.pem)"), qsTr("All files (*)")]
        property var targetField: null
        onAccepted: {
            if (targetField)
                targetField.text = win.urlToLocalPath(selectedFile)
        }
    }

    FileDialog {
        id: keyFilePicker
        title: qsTr("Select Private Key (.key / .pem)")
        nameFilters: [qsTr("Private keys (*.key *.pem)"), qsTr("All files (*)")]
        property var targetField: null
        onAccepted: {
            if (targetField)
                targetField.text = win.urlToLocalPath(selectedFile)
        }
    }

    FileDialog {
        id: pdfSaveDialog
        title: qsTr("Save invoice as PDF")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "pdf"
        nameFilters: [qsTr("PDF files (*.pdf)"), qsTr("All files (*)")]
        onAccepted: {
            if (backend.selectedInvoice.ksefNumber)
                backend.exportInvoicePdf(backend.selectedInvoice.ksefNumber, translator.language, selectedFile)
        }
    }

    Shortcut { sequence: "Space"; enabled: !win.typing && !help.opened; onActivated: backend.syncAllAccounts() }
    Shortcut { sequences: [StandardKey.Print]; enabled: !win.typing && !help.opened && !!backend.selectedInvoice.ksefNumber; onActivated: backend.printInvoice(backend.selectedInvoice.ksefNumber, translator.language) }
    Shortcut { sequence: "N"; enabled: !win.typing && !help.opened; onActivated: addAccountDialog.open() }
    Shortcut { sequence: "C"; enabled: !win.typing && !help.opened; onActivated: masterCertDialog.open() }
    Shortcut { sequence: "O"; enabled: !win.typing && !help.opened; onActivated: onboardingDialog.open() }
    Shortcut { sequence: "1"; enabled: !win.typing && !help.opened; onActivated: win.inspectorTab = 0 }
    Shortcut { sequence: "2"; enabled: !win.typing && !help.opened; onActivated: win.inspectorTab = 1 }
    Shortcut { sequence: "3"; enabled: !win.typing && !help.opened; onActivated: win.inspectorTab = 2 }
    Shortcut { sequence: "/"; enabled: !win.typing && !help.opened; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing && !help.opened; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top Command Bar
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 62
                color: theme.colors.lighter_background || theme.background

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 12

                    ColumnLayout {
                        spacing: 1
                        RowLayout {
                            spacing: 8
                            Label {
                                text: qsTr("KSeF Station")
                                font.pixelSize: 18
                                font.bold: true
                            }
                            Rectangle {
                                implicitWidth: betaTag.implicitWidth + 10
                                implicitHeight: 18
                                radius: Math.min(4, theme.radius)
                                color: theme.colors.yellow || "#eab308"
                                Label {
                                    id: betaTag
                                    anchors.centerIn: parent
                                    text: "BETA"
                                    font.pixelSize: 10
                                    font.bold: true
                                    color: "#111111"
                                }
                            }
                            Label {
                                objectName: "versionLabel"
                                text: "v" + Qt.application.version
                                font.pixelSize: 11
                                opacity: 0.72
                            }
                        }
                        Label {
                            text: qsTr("Multi-NIP Property Management Dashboard")
                            font.pixelSize: 11
                            opacity: 0.7
                        }
                    }

                    // KPI Summary Pills
                    Rectangle {
                        Layout.preferredHeight: 34
                        implicitWidth: kpiRow.implicitWidth + 24
                        radius: Math.min(4, theme.radius)
                        color: theme.background
                        border.color: theme.colors.selection || "#333"

                        RowLayout {
                            id: kpiRow
                            anchors.centerIn: parent
                            spacing: 16

                            Label {
                                text: qsTr("%Ln accounts", "", backend.totalAccounts)
                                font.pixelSize: 12
                            }
                            Label {
                                text: qsTr("Unpaid: %1").arg(win.formatPln(backend.unpaidGrossTotal, "PLN"))
                                font.pixelSize: 12
                                font.bold: true
                            }
                            Label {
                                visible: backend.expiringCount > 0
                                text: qsTr("%Ln expiring", "", backend.expiringCount)
                                font.pixelSize: 12
                                font.bold: true
                                color: theme.colors.yellow || "#eab308"
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Label {
                        visible: win.eventBannerText().length > 0
                        text: win.eventBannerText()
                        font.pixelSize: 12
                        opacity: 0.8
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: 260
                    }

                    Button {
                        id: syncAllButton
                        objectName: "syncAllButton"
                        highlighted: true
                        enabled: !backend.syncing
                        leftPadding: 16
                        rightPadding: 16
                        Material.roundedScale: theme.radius
                        onClicked: backend.syncAllAccounts()
                        background: Rectangle {
                            implicitHeight: 36
                            radius: theme.radius
                            color: syncAllButton.enabled ? theme.accent : (theme.colors.selection || "#444")
                            opacity: syncAllButton.pressed ? 0.85 : 1.0
                        }
                        contentItem: Label {
                            text: backend.syncing
                                  ? (backend.syncTotalCount > 1
                                     ? qsTr("Syncing (%1/%2)...").arg(backend.syncCompletedCount + 1).arg(backend.syncTotalCount)
                                     : qsTr("Syncing..."))
                                  : qsTr("Sync all")
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.bold: true
                        }
                    }

                    Button {
                        id: updateButton
                        objectName: "updateButton"
                        flat: !backend.updateAvailable
                        highlighted: backend.updateAvailable
                        enabled: !backend.updateChecking
                        Material.roundedScale: theme.radius
                        text: backend.updateChecking
                              ? qsTr("Checking...")
                              : (backend.updateAvailable
                                 ? qsTr("Update %1").arg(backend.latestVersion)
                                 : qsTr("Updates"))
                        onClicked: backend.updateAvailable ? backend.openUpdateDownload() : backend.checkForUpdates()
                    }

                    Button {
                        id: onboardingButton
                        objectName: "onboardingButton"
                        flat: true
                        Material.roundedScale: theme.radius
                        text: qsTr("Setup wizard")
                        onClicked: onboardingDialog.open()
                    }

                    Button {
                        id: langToggleButton
                        objectName: "langToggleButton"
                        flat: true
                        Material.roundedScale: theme.radius
                        text: translator.language.startsWith("pl") ? "PL" : "EN"
                        onClicked: translator.setOverrideLanguage(translator.language.startsWith("pl") ? "en" : "pl")
                    }

                    Button {
                        flat: true
                        Material.roundedScale: theme.radius
                        text: "?"
                        onClicked: help.open()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: theme.colors.selection || "#333"
                }
            }

            // Full Error Detail Banner (never hides failures)
            Rectangle {
                id: errorBanner
                objectName: "errorBanner"
                visible: backend.lastErrorMessage.length > 0
                Layout.fillWidth: true
                implicitHeight: errorBannerRow.implicitHeight + 16
                color: theme.colors.red || "#dc2626"

                RowLayout {
                    id: errorBannerRow
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    spacing: 12

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Error: %1").arg(backend.lastErrorMessage)
                        color: "white"
                        font.pixelSize: 12
                        font.bold: true
                        wrapMode: Text.Wrap
                    }

                    Button {
                        flat: true
                        Material.roundedScale: theme.radius
                        onClicked: backend.clearError()
                        contentItem: Label {
                            text: qsTr("Dismiss")
                            color: "white"
                            font.bold: true
                        }
                    }
                }
            }

            // Main 3-Pane Workspace: Accounts Sidebar | Invoice Inbox | Invoice/XML/UPO Inspector
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Pane 1: Accounts & Master Certificate Sidebar
                Rectangle {
                    Layout.preferredWidth: 290
                    Layout.fillHeight: true
                    color: theme.colors.lighter_background || theme.background

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 10

                        // Master Certificate Card
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: certCol.implicitHeight + 20
                            radius: theme.radius
                            color: theme.background
                            border.color: backend.masterCert.configured ? theme.accent : (theme.colors.selection || "#444")

                            ColumnLayout {
                                id: certCol
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 4

                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        text: qsTr("Master Certificate (Type 1)")
                                        font.pixelSize: 12
                                        font.bold: true
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        text: backend.masterCert.configured
                                              ? qsTr("%Ln days", "", Math.max(0, backend.masterCert.daysUntilExpiry))
                                              : qsTr("Not set")
                                        font.pixelSize: 11
                                        color: backend.masterCert.configured ? theme.accent : (theme.colors.yellow || "#eab308")
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: backend.masterCert.configured
                                          ? backend.masterCert.label
                                          : qsTr("One certificate authenticates all NIPs without 2FA")
                                    font.pixelSize: 11
                                    opacity: 0.78
                                    wrapMode: Text.Wrap
                                }
                                Button {
                                    Layout.fillWidth: true
                                    Material.roundedScale: theme.radius
                                    text: backend.masterCert.configured ? qsTr("Configure certificate") : qsTr("Set up certificate")
                                    onClicked: masterCertDialog.open()
                                }
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Managed entities (NIP)")
                                font.pixelSize: 11
                                font.bold: true
                                opacity: 0.7
                                elide: Text.ElideRight
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Button {
                                    objectName: "discoverNipsButton"
                                    Layout.fillWidth: true
                                    Material.roundedScale: theme.radius
                                    text: qsTr("Pull NIPs")
                                    onClicked: discoverNipsDialog.open()
                                }
                                Button {
                                    objectName: "addAccountButton"
                                    Layout.fillWidth: true
                                    Material.roundedScale: theme.radius
                                    text: qsTr("+ Add")
                                    onClicked: addAccountDialog.open()
                                }
                            }
                        }

                        TextField {
                            id: accountSearchField
                            objectName: "accountSearchField"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Search properties or NIP...")
                            text: backend.accountSearchQuery
                            onTextChanged: backend.accountSearchQuery = text
                        }

                        // Pinned "All" ("Wszystko") position merging every managed entity
                        Rectangle {
                            id: allEntitiesItem
                            objectName: "allEntitiesItem"
                            Layout.fillWidth: true
                            Layout.preferredHeight: 54
                            radius: Math.min(4, theme.radius)
                            color: backend.selectedAccountId === "" ? theme.colors.selection : theme.background
                            border.color: backend.selectedAccountId === "" ? theme.accent : (theme.colors.selection || "#444")

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 12
                                spacing: 8

                                Rectangle {
                                    Layout.preferredWidth: 8
                                    Layout.preferredHeight: 8
                                    radius: 4
                                    color: theme.accent
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Label {
                                        text: qsTr("All")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        text: qsTr("All properties (%1)").arg(backend.totalAccounts)
                                        font.pixelSize: 11
                                        opacity: 0.72
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }

                                Label {
                                    text: backend.totalInvoices
                                    font.pixelSize: 13
                                    font.bold: true
                                    color: backend.selectedAccountId === "" ? theme.accent : theme.foreground
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: backend.selectedAccountId = ""
                            }
                        }

                        ListView {
                            id: accountList
                            objectName: "accountList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 4
                            model: backend.accounts

                            delegate: Rectangle {
                                required property var modelData
                                width: ListView.view.width
                                height: 64
                                radius: Math.min(4, theme.radius)
                                color: backend.selectedAccountId === modelData.id ? theme.colors.selection : "transparent"
                                border.color: modelData.expiringSoon || modelData.expired
                                              ? (theme.colors.yellow || "#eab308")
                                              : "transparent"

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 8

                                    Rectangle {
                                        Layout.preferredWidth: 8
                                        Layout.preferredHeight: 8
                                        radius: 4
                                        color: win.statusColor(modelData.status)
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.name
                                            font.pixelSize: 13
                                            font.bold: backend.selectedAccountId === modelData.id
                                            elide: Text.ElideRight
                                        }
                                        RowLayout {
                                            spacing: 6
                                            Label {
                                                text: "NIP " + modelData.nip
                                                font.pixelSize: 11
                                                opacity: 0.72
                                            }
                                            Label {
                                                text: modelData.authMode === "master_cert" ? qsTr("Cert") : qsTr("Token")
                                                font.pixelSize: 10
                                                font.bold: true
                                                color: theme.accent
                                            }
                                            Label {
                                                visible: modelData.expiringSoon || modelData.expired
                                                text: modelData.expired
                                                      ? qsTr("Expired")
                                                      : qsTr("%Ln d", "", Math.max(0, modelData.daysUntilExpiry))
                                                font.pixelSize: 10
                                                font.bold: true
                                                color: modelData.expired ? (theme.colors.red || "#ef4444")
                                                                         : (theme.colors.yellow || "#eab308")
                                            }
                                        }
                                    }

                                    Label {
                                        text: modelData.invoiceCount
                                        font.pixelSize: 12
                                        opacity: 0.8
                                    }

                                    Rectangle {
                                        Layout.preferredWidth: 26
                                        Layout.preferredHeight: 26
                                        radius: Math.min(4, theme.radius)
                                        color: removeArea.containsMouse ? (theme.colors.red || "#ef4444") : "transparent"

                                        Label {
                                            anchors.centerIn: parent
                                            text: "×"
                                            font.pixelSize: 16
                                            font.bold: true
                                            color: removeArea.containsMouse ? "white" : theme.foreground
                                            opacity: removeArea.containsMouse ? 1.0 : 0.75
                                        }

                                        MouseArea {
                                            id: removeArea
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                removeAccountDialog.targetId = modelData.id
                                                removeAccountDialog.targetName = modelData.name
                                                removeAccountDialog.open()
                                            }
                                        }
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    anchors.rightMargin: 38
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: function(mouse) {
                                        if (mouse.button === Qt.RightButton) {
                                            accountContextMenu.targetId = modelData.id
                                            accountContextMenu.targetName = modelData.name
                                            accountContextMenu.popup()
                                        } else {
                                            backend.selectedAccountId = modelData.id
                                        }
                                    }
                                }
                            }
                        }

                        Label {
                            visible: backend.totalAccounts === 0
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Press N to add a property NIP")
                            opacity: 0.7
                        }
                    }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: 1
                        color: theme.colors.selection || "#333"
                    }
                }

                // Pane 2: Unified Multi-Property Invoice Inbox
                Item {
                    Layout.preferredWidth: 410
                    Layout.fillHeight: true

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        TextField {
                            id: searchField
                            objectName: "searchField"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Search by seller, NIP, invoice or KSeF number...")
                            text: backend.searchQuery
                            onTextChanged: backend.searchQuery = text
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            ComboBox {
                                Layout.fillWidth: true
                                Material.roundedScale: theme.radius
                                model: [
                                    { label: qsTr("All directions"), value: "all" },
                                    { label: qsTr("Cost invoices"), value: "cost" },
                                    { label: qsTr("Sales invoices"), value: "sales" }
                                ]
                                textRole: "label"
                                onActivated: backend.directionFilter = model[currentIndex].value
                            }

                            ComboBox {
                                Layout.fillWidth: true
                                Material.roundedScale: theme.radius
                                model: [
                                    { label: qsTr("All statuses"), value: "all" },
                                    { label: qsTr("New"), value: "new" },
                                    { label: qsTr("Approved"), value: "approved" },
                                    { label: qsTr("Paid"), value: "paid" }
                                ]
                                textRole: "label"
                                onActivated: backend.statusFilter = model[currentIndex].value
                            }
                        }

                        ListView {
                            id: invoiceList
                            objectName: "invoiceList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 6
                            model: backend.filteredInvoices

                            delegate: Rectangle {
                                required property var modelData
                                width: ListView.view.width
                                height: 84
                                radius: Math.min(4, theme.radius)
                                color: backend.selectedKsefNumber === modelData.ksefNumber
                                       ? theme.colors.selection
                                       : (theme.colors.lighter_background || theme.background)
                                border.color: backend.selectedKsefNumber === modelData.ksefNumber
                                              ? theme.accent
                                              : "transparent"

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 3

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.sellerName
                                            font.pixelSize: 13
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            text: win.formatPln(modelData.grossAmount, modelData.currency)
                                            font.pixelSize: 13
                                            font.bold: true
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.accountName
                                            font.pixelSize: 11
                                            opacity: 0.78
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            text: win.statusLabel(modelData.status)
                                            font.pixelSize: 11
                                            font.bold: true
                                            color: win.statusColor(modelData.status)
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.invoiceNumber
                                            font.pixelSize: 11
                                            opacity: 0.7
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            text: qsTr("Due: %1").arg(modelData.dueDate || "-")
                                            font.pixelSize: 11
                                            opacity: 0.7
                                        }
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: backend.selectedKsefNumber = modelData.ksefNumber
                                }
                            }

                            Label {
                                anchors.centerIn: parent
                                visible: invoiceList.count === 0
                                text: qsTr("No invoices match the current filter")
                                opacity: 0.7
                            }
                        }
                    }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: 1
                        color: theme.colors.selection || "#333"
                    }
                }

                // Pane 3: Invoice Preview / FA XML / UPO Inspector
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Label {
                        anchors.centerIn: parent
                        visible: !backend.selectedInvoice.ksefNumber
                        text: qsTr("Select an invoice to inspect FA XML and UPO")
                        opacity: 0.7
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 16
                        spacing: 12
                        visible: !!backend.selectedInvoice.ksefNumber

                        // Header & Actions
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: backend.selectedInvoice.invoiceNumber || ""
                                    font.pixelSize: 20
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("KSeF: %1").arg(backend.selectedInvoice.ksefNumber || "")
                                    font.pixelSize: 11
                                    font.family: "monospace"
                                    opacity: 0.75
                                    elide: Text.ElideMiddle
                                }
                            }

                            Button {
                                Material.roundedScale: theme.radius
                                text: qsTr("Approve")
                                enabled: backend.selectedInvoice.status !== "approved"
                                onClicked: backend.setInvoiceStatus(backend.selectedInvoice.ksefNumber, "approved")
                            }
                            Button {
                                id: markPaidButton
                                Material.roundedScale: theme.radius
                                highlighted: backend.selectedInvoice.status !== "paid"
                                enabled: backend.selectedInvoice.status !== "paid"
                                leftPadding: 14
                                rightPadding: 14
                                onClicked: backend.setInvoiceStatus(backend.selectedInvoice.ksefNumber, "paid")
                                background: Rectangle {
                                    implicitHeight: 36
                                    radius: theme.radius
                                    color: markPaidButton.enabled ? theme.accent : (theme.colors.selection || "#444")
                                    opacity: markPaidButton.pressed ? 0.85 : 1.0
                                }
                                contentItem: Label {
                                    text: qsTr("Mark paid")
                                    color: markPaidButton.enabled ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    font.bold: markPaidButton.enabled
                                }
                            }
                        }

                        // Inspector Mode Tabs (Preview / XML / UPO)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Button {
                                flat: win.inspectorTab !== 0
                                highlighted: win.inspectorTab === 0
                                leftPadding: 14
                                rightPadding: 14
                                Material.roundedScale: theme.radius
                                onClicked: win.inspectorTab = 0
                                background: Rectangle {
                                    implicitHeight: 34
                                    radius: theme.radius
                                    color: win.inspectorTab === 0 ? theme.accent : "transparent"
                                }
                                contentItem: Label {
                                    text: qsTr("Preview")
                                    color: win.inspectorTab === 0 ? theme.accentForeground : theme.foreground
                                    font.bold: win.inspectorTab === 0
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                            Button {
                                flat: win.inspectorTab !== 1
                                highlighted: win.inspectorTab === 1
                                leftPadding: 14
                                rightPadding: 14
                                Material.roundedScale: theme.radius
                                onClicked: win.inspectorTab = 1
                                background: Rectangle {
                                    implicitHeight: 34
                                    radius: theme.radius
                                    color: win.inspectorTab === 1 ? theme.accent : "transparent"
                                }
                                contentItem: Label {
                                    text: qsTr("FA XML")
                                    color: win.inspectorTab === 1 ? theme.accentForeground : theme.foreground
                                    font.bold: win.inspectorTab === 1
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                            Button {
                                flat: win.inspectorTab !== 2
                                highlighted: win.inspectorTab === 2
                                leftPadding: 14
                                rightPadding: 14
                                Material.roundedScale: theme.radius
                                onClicked: win.inspectorTab = 2
                                background: Rectangle {
                                    implicitHeight: 34
                                    radius: theme.radius
                                    color: win.inspectorTab === 2 ? theme.accent : "transparent"
                                }
                                contentItem: Label {
                                    text: qsTr("UPO")
                                    color: win.inspectorTab === 2 ? theme.accentForeground : theme.foreground
                                    font.bold: win.inspectorTab === 2
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }

                            Item { Layout.fillWidth: true }

                            Button {
                                visible: !(backend.selectedInvoice.rawXml || "").length
                                enabled: !backend.loadingInvoiceXml
                                flat: true
                                Material.roundedScale: theme.radius
                                text: backend.loadingInvoiceXml ? qsTr("Loading XML...") : qsTr("Fetch XML")
                                onClicked: backend.fetchSelectedInvoiceXml()
                            }

                            Button {
                                objectName: "printButton"
                                flat: true
                                Material.roundedScale: theme.radius
                                text: qsTr("Print")
                                onClicked: backend.printInvoice(backend.selectedInvoice.ksefNumber, translator.language)
                            }
                            Button {
                                objectName: "savePdfButton"
                                flat: true
                                Material.roundedScale: theme.radius
                                text: qsTr("Save PDF")
                                onClicked: pdfSaveDialog.open()
                            }
                            Button {
                                flat: true
                                Material.roundedScale: theme.radius
                                text: qsTr("Export HTML")
                                onClicked: backend.exportInvoiceHtml(backend.selectedInvoice.ksefNumber, translator.language)
                            }
                            Button {
                                flat: true
                                Material.roundedScale: theme.radius
                                text: qsTr("Export XML")
                                onClicked: backend.exportInvoiceXml(backend.selectedInvoice.ksefNumber)
                            }
                        }

                        StackLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            currentIndex: win.inspectorTab

                            // Tab 0: Structured Human-Readable Preview
                            Item {
                                Flickable {
                                    anchors.fill: parent
                                    contentHeight: previewCol.implicitHeight
                                    clip: true

                                    ColumnLayout {
                                        id: previewCol
                                        width: parent.width
                                        spacing: 12

                                        // Parties Grid
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 12

                                            Rectangle {
                                                Layout.fillWidth: true
                                                implicitHeight: sellerCol.implicitHeight + 20
                                                radius: theme.radius
                                                color: theme.colors.lighter_background || theme.background

                                                ColumnLayout {
                                                    id: sellerCol
                                                    anchors.fill: parent
                                                    anchors.margins: 10
                                                    spacing: 3
                                                    Label { text: qsTr("Seller"); font.pixelSize: 11; opacity: 0.7 }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: backend.selectedInvoice.sellerName || ""
                                                        font.bold: true
                                                        wrapMode: Text.Wrap
                                                    }
                                                    Label {
                                                        text: "NIP: " + (backend.selectedInvoice.sellerNip || "")
                                                        font.pixelSize: 12
                                                        opacity: 0.8
                                                    }
                                                }
                                            }

                                            Rectangle {
                                                Layout.fillWidth: true
                                                implicitHeight: buyerCol.implicitHeight + 20
                                                radius: theme.radius
                                                color: theme.colors.lighter_background || theme.background

                                                ColumnLayout {
                                                    id: buyerCol
                                                    anchors.fill: parent
                                                    anchors.margins: 10
                                                    spacing: 3
                                                    Label { text: qsTr("Buyer"); font.pixelSize: 11; opacity: 0.7 }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: backend.selectedInvoice.buyerName || ""
                                                        font.bold: true
                                                        wrapMode: Text.Wrap
                                                    }
                                                    Label {
                                                        text: "NIP: " + (backend.selectedInvoice.buyerNip || "")
                                                        font.pixelSize: 12
                                                        opacity: 0.8
                                                    }
                                                }
                                            }
                                        }

                                        // Dates & Bank Account
                                        Rectangle {
                                            Layout.fillWidth: true
                                            implicitHeight: metaGrid.implicitHeight + 20
                                            radius: theme.radius
                                            color: theme.colors.lighter_background || theme.background

                                            GridLayout {
                                                id: metaGrid
                                                anchors.fill: parent
                                                anchors.margins: 10
                                                columns: 2
                                                columnSpacing: 16
                                                rowSpacing: 4

                                                Label { text: qsTr("Issue date"); opacity: 0.7; font.pixelSize: 12 }
                                                Label { text: backend.selectedInvoice.issueDate || "-"; font.pixelSize: 12 }

                                                Label { text: qsTr("Due date"); opacity: 0.7; font.pixelSize: 12 }
                                                Label { text: backend.selectedInvoice.dueDate || "-"; font.bold: true; font.pixelSize: 12 }

                                                Label { text: qsTr("Bank account"); opacity: 0.7; font.pixelSize: 12 }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: backend.selectedInvoice.bankAccount || "-"
                                                    font.family: "monospace"
                                                    font.pixelSize: 12
                                                    elide: Text.ElideMiddle
                                                }
                                            }
                                        }

                                        // Line Items
                                        Label {
                                            text: backend.loadingInvoiceXml
                                                  ? qsTr("Downloading full invoice XML from KSeF...")
                                                  : qsTr("Line items")
                                            font.bold: true
                                            font.pixelSize: 13
                                        }

                                        Repeater {
                                            model: backend.selectedInvoice.lines || []
                                            delegate: Rectangle {
                                                required property var modelData
                                                Layout.fillWidth: true
                                                implicitHeight: lineRow.implicitHeight + 16
                                                radius: Math.min(4, theme.radius)
                                                color: theme.colors.lighter_background || theme.background

                                                RowLayout {
                                                    id: lineRow
                                                    anchors.fill: parent
                                                    anchors.margins: 8
                                                    spacing: 8

                                                    ColumnLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 2
                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: modelData.name
                                                            wrapMode: Text.Wrap
                                                            font.pixelSize: 12
                                                        }
                                                        Label {
                                                            text: modelData.quantity + " " + modelData.unit + " × "
                                                                  + win.formatPln(modelData.unitNetPrice, backend.selectedInvoice.currency)
                                                                  + " (VAT " + modelData.vatRate + "%)"
                                                            font.pixelSize: 11
                                                            opacity: 0.72
                                                        }
                                                    }

                                                    Label {
                                                        text: win.formatPln(modelData.netAmount, backend.selectedInvoice.currency)
                                                        font.bold: true
                                                        font.pixelSize: 12
                                                    }
                                                }
                                            }
                                        }

                                        // Financial Totals
                                        Rectangle {
                                            Layout.fillWidth: true
                                            implicitHeight: totCol.implicitHeight + 20
                                            radius: theme.radius
                                            color: theme.colors.lighter_background || theme.background

                                            ColumnLayout {
                                                id: totCol
                                                anchors.fill: parent
                                                anchors.margins: 10
                                                spacing: 4

                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Label { text: qsTr("Net total"); opacity: 0.75; Layout.fillWidth: true }
                                                    Label { text: win.formatPln(backend.selectedInvoice.netAmount, backend.selectedInvoice.currency) }
                                                }
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Label { text: qsTr("VAT total"); opacity: 0.75; Layout.fillWidth: true }
                                                    Label { text: win.formatPln(backend.selectedInvoice.vatAmount, backend.selectedInvoice.currency) }
                                                }
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Label { text: qsTr("Gross total"); font.bold: true; font.pixelSize: 15; Layout.fillWidth: true }
                                                    Label {
                                                        text: win.formatPln(backend.selectedInvoice.grossAmount, backend.selectedInvoice.currency)
                                                        font.bold: true
                                                        font.pixelSize: 15
                                                        color: theme.accent
                                                    }
                                                }
                                            }
                                        }

                                        // Additional Descriptions (<DodatkowyOpis>)
                                        Label {
                                            visible: (backend.selectedInvoice.additionalNotes || []).length > 0
                                            text: qsTr("Additional information")
                                            font.bold: true
                                            font.pixelSize: 13
                                        }

                                        Repeater {
                                            model: backend.selectedInvoice.additionalNotes || []
                                            delegate: Rectangle {
                                                required property var modelData
                                                Layout.fillWidth: true
                                                implicitHeight: noteCol.implicitHeight + 16
                                                radius: Math.min(4, theme.radius)
                                                color: theme.colors.lighter_background || theme.background

                                                ColumnLayout {
                                                    id: noteCol
                                                    anchors.fill: parent
                                                    anchors.margins: 8
                                                    spacing: 2

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.lineNumber > 0
                                                              ? modelData.key + " (#" + modelData.lineNumber + ")"
                                                              : modelData.key
                                                        font.bold: true
                                                        font.pixelSize: 11
                                                        opacity: 0.75
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.value
                                                        wrapMode: Text.Wrap
                                                        font.pixelSize: 12
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Tab 1: Raw FA(2)/FA(3) XML Viewer
                            Item {
                                ScrollView {
                                    anchors.fill: parent
                                    TextArea {
                                        readOnly: true
                                        selectByMouse: true
                                        wrapMode: TextEdit.WrapAnywhere
                                        font.family: "monospace"
                                        font.pixelSize: 12
                                        text: backend.selectedInvoice.rawXml || ""
                                    }
                                }
                            }

                            // Tab 2: Official UPO Confirmation Viewer
                            Item {
                                ColumnLayout {
                                    anchors.fill: parent
                                    spacing: 10

                                    Rectangle {
                                        Layout.fillWidth: true
                                        implicitHeight: upoGrid.implicitHeight + 20
                                        radius: theme.radius
                                        color: theme.colors.lighter_background || theme.background

                                        GridLayout {
                                            id: upoGrid
                                            anchors.fill: parent
                                            anchors.margins: 10
                                            columns: 2
                                            columnSpacing: 16
                                            rowSpacing: 4

                                            Label { text: qsTr("Session reference"); opacity: 0.7; font.pixelSize: 12 }
                                            Label {
                                                Layout.fillWidth: true
                                                text: backend.selectedInvoice.upoReference || "-"
                                                font.family: "monospace"
                                                font.pixelSize: 12
                                                elide: Text.ElideMiddle
                                            }

                                            Label { text: qsTr("Received at"); opacity: 0.7; font.pixelSize: 12 }
                                            Label { text: backend.selectedInvoice.upoTimestamp || "-"; font.pixelSize: 12 }

                                            Label { text: qsTr("Document SHA-256"); opacity: 0.7; font.pixelSize: 12 }
                                            Label {
                                                Layout.fillWidth: true
                                                text: backend.selectedInvoice.upoHash || "-"
                                                font.family: "monospace"
                                                font.pixelSize: 11
                                                elide: Text.ElideMiddle
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Item { Layout.fillWidth: true }
                                        Button {
                                            Material.roundedScale: theme.radius
                                            text: qsTr("Export UPO XML")
                                            onClicked: backend.exportUpoXml(backend.selectedInvoice.ksefNumber)
                                        }
                                    }

                                    ScrollView {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        TextArea {
                                            readOnly: true
                                            selectByMouse: true
                                            wrapMode: TextEdit.WrapAnywhere
                                            font.family: "monospace"
                                            font.pixelSize: 12
                                            text: backend.selectedInvoice.upoXml || ""
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Dialog: Add Managed Property Account
    Dialog {
        id: addAccountDialog
        objectName: "addAccountDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Add managed property (NIP)")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || "#444"
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            accNameField.text = ""
            accNipField.text = ""
            accTokenField.text = ""
            accExpiryField.text = ""
            accAuthCombo.currentIndex = 0
            accEnvCombo.currentIndex = 0
            accNameField.forceActiveFocus()
        }

        onAccepted: {
            const auth = accAuthCombo.currentIndex === 0 ? "master_cert" : "ksef_token"
            const envs = backend.testServerEnabled ? ["prod", "test", "demo"] : ["prod", "demo"]
            const env = envs[accEnvCombo.currentIndex] || "prod"
            backend.addAccount(accNameField.text, accNipField.text, auth, env, accTokenField.text, accExpiryField.text)
        }

        ColumnLayout {
            implicitWidth: 420
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: accNameField
                objectName: "accNameField"
                Layout.fillWidth: true
                Layout.preferredWidth: 420
                placeholderText: qsTr("Property / Entity name (e.g. WM ul. Kwiatowa 5)")
            }

            TextField {
                id: accNipField
                objectName: "accNipField"
                Layout.fillWidth: true
                placeholderText: qsTr("10-digit NIP")
            }

            Label {
                visible: accNipField.text.length > 0 && !backend.validateNip(accNipField.text)
                text: qsTr("Invalid Polish NIP checksum")
                color: theme.colors.red || "#ef4444"
                font.pixelSize: 11
            }

            ComboBox {
                id: accAuthCombo
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                model: [
                    qsTr("Master Certificate Type 1 (no 2FA, recommended)"),
                    qsTr("Per-account KSeF Token (encrypted)")
                ]
            }

            ComboBox {
                id: accEnvCombo
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                model: backend.testServerEnabled
                       ? [
                           qsTr("KSeF Production (api.ksef.mf.gov.pl)"),
                           qsTr("KSeF Test (api-test.ksef.mf.gov.pl)"),
                           qsTr("Demo / Mock mode (offline simulation)")
                         ]
                       : [
                           qsTr("KSeF Production (api.ksef.mf.gov.pl)"),
                           qsTr("Demo / Mock mode (offline simulation)")
                         ]
            }

            TextField {
                id: accTokenField
                Layout.fillWidth: true
                visible: accAuthCombo.currentIndex === 1
                echoMode: TextInput.Password
                placeholderText: qsTr("KSeF Token (stored encrypted with AES-256-GCM)")
            }

            TextField {
                id: accExpiryField
                Layout.fillWidth: true
                placeholderText: qsTr("Expiry date YYYY-MM-DD (optional)")
            }
        }
    }

    // Dialog: Configure Master Certificate Type 1
    Dialog {
        id: masterCertDialog
        objectName: "masterCertDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Master KSeF Certificate (Type 1)")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || "#444"
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            certLabelField.text = backend.masterCert.label || ""
            certNipField.text = backend.masterCert.ownerNip || ""
            certExpiryField.text = backend.masterCert.expiryDate || ""
            certPemField.text = ""
            certKeyField.text = ""
            certPassField.text = ""
            certLabelField.forceActiveFocus()
        }

        onAccepted: {
            backend.configureMasterCert(certLabelField.text, certNipField.text,
                                        certPemField.text, certKeyField.text,
                                        certPassField.text, certExpiryField.text)
        }

        ColumnLayout {
            implicitWidth: 460
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                opacity: 0.8
                text: qsTr("One KSeF Certificate Type 1 authenticates all properties that granted permissions to your company NIP — valid up to 2 years with zero 2FA.")
            }

            TextField {
                id: certLabelField
                Layout.fillWidth: true
                Layout.preferredWidth: 460
                placeholderText: qsTr("Certificate label (e.g. Property Manager Co.)")
            }

            TextField {
                id: certNipField
                Layout.fillWidth: true
                placeholderText: qsTr("Property manager NIP (10 digits)")
            }

            TextField {
                id: certExpiryField
                Layout.fillWidth: true
                placeholderText: qsTr("Expiry date YYYY-MM-DD (default: +2 years)")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                TextField {
                    id: certPemField
                    Layout.fillWidth: true
                    placeholderText: qsTr("X.509 Certificate (.crt / .pem file path or PEM)")
                }
                Button {
                    Material.roundedScale: theme.radius
                    text: qsTr("Choose file...")
                    onClicked: {
                        certFilePicker.targetField = certPemField
                        certFilePicker.open()
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                TextField {
                    id: certKeyField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Private Key (.key / .pem file path or PEM)")
                }
                Button {
                    Material.roundedScale: theme.radius
                    text: qsTr("Choose file...")
                    onClicked: {
                        keyFilePicker.targetField = certKeyField
                        keyFilePicker.open()
                    }
                }
            }

            TextField {
                id: certPassField
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: qsTr("Private key passphrase (if key is encrypted)")
            }
        }
    }

    // Context Menu: Right-Click on a Managed Property
    Menu {
        id: accountContextMenu
        objectName: "accountContextMenu"
        property string targetId: ""
        property string targetName: ""

        MenuItem {
            text: qsTr("Rename")
            onTriggered: {
                renameAccountDialog.targetId = accountContextMenu.targetId
                renameAccountDialog.initialName = accountContextMenu.targetName
                renameAccountDialog.open()
            }
        }
        MenuItem {
            text: qsTr("Sync account")
            onTriggered: {
                if (accountContextMenu.targetId.length > 0)
                    backend.syncAccount(accountContextMenu.targetId)
            }
        }
        MenuItem {
            text: qsTr("Remove property")
            onTriggered: {
                removeAccountDialog.targetId = accountContextMenu.targetId
                removeAccountDialog.targetName = accountContextMenu.targetName
                removeAccountDialog.open()
            }
        }
    }

    // Dialog: Rename Managed Property
    Dialog {
        id: renameAccountDialog
        objectName: "renameAccountDialog"
        anchors.centerIn: Overlay.overlay
        width: 420
        modal: true
        title: qsTr("Rename managed property")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || "#444"
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel

        property string targetId: ""
        property string initialName: ""

        onOpened: {
            renameField.text = initialName
            renameField.forceActiveFocus()
            renameField.selectAll()
        }

        onAccepted: {
            if (targetId.length > 0 && renameField.text.trim().length > 0)
                backend.renameAccount(targetId, renameField.text)
        }

        TextField {
            id: renameField
            objectName: "renameField"
            width: renameAccountDialog.availableWidth
            placeholderText: qsTr("New property name")
            onAccepted: renameAccountDialog.accept()
        }
    }

    // Dialog: Confirm Remove Managed Property
    Dialog {
        id: removeAccountDialog
        objectName: "removeAccountDialog"
        anchors.centerIn: Overlay.overlay
        width: 420
        modal: true
        title: qsTr("Remove managed property")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || "#444"
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel

        property string targetId: ""
        property string targetName: ""

        onAccepted: {
            if (targetId.length > 0)
                backend.removeAccount(targetId)
        }

        Label {
            width: removeAccountDialog.availableWidth
            wrapMode: Text.Wrap
            text: qsTr("Remove %1 and its cached invoices from this workstation?").arg(removeAccountDialog.targetName)
        }
    }

    // Dialog: Pull Authorized NIPs from KSeF 2.0
    Dialog {
        id: discoverNipsDialog
        objectName: "discoverNipsDialog"
        anchors.centerIn: Overlay.overlay
        width: 460
        modal: true
        title: qsTr("Pull authorized NIPs from KSeF")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || "#444"
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel

        onAccepted: {
            const env = backend.testServerEnabled && discoverEnvCombo.currentIndex === 1 ? "test" : "prod"
            backend.discoverNipsFromKsef(env)
        }

        ColumnLayout {
            width: discoverNipsDialog.availableWidth
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                opacity: 0.85
                text: qsTr("Authenticates with your Master Certificate (Type 1) and queries KSeF 2.0 (/v2/permissions/query/entities/grants) for every entity NIP that granted you InvoiceRead or InvoiceWrite permissions.")
            }

            ComboBox {
                id: discoverEnvCombo
                visible: backend.testServerEnabled
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                model: [
                    qsTr("KSeF Production (api.ksef.mf.gov.pl)"),
                    qsTr("KSeF Test (api-test.ksef.mf.gov.pl)")
                ]
            }
        }
    }

    // First-Run Onboarding Wizard (3 steps)
    Dialog {
        id: onboardingDialog
        objectName: "onboardingDialog"
        anchors.centerIn: Overlay.overlay
        width: 640
        modal: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Welcome to KSeF Station")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.accent
            border.width: 1
            radius: theme.radius
        }

        property int step: 0
        property bool liveSetup: false

        onOpened: {
            step = 0
            liveSetup = false
            obCertLabel.text = backend.masterCert.label || ""
            obCertNip.text = backend.masterCert.ownerNip || ""
            obCertExpiry.text = backend.masterCert.expiryDate || ""
            obCertPem.text = ""
            obCertKey.text = ""
            obCertPass.text = ""
            obAccName.text = ""
            obAccNip.text = ""
            obAccToken.text = ""
            obAccAuth.currentIndex = 0
            obAccEnv.currentIndex = 0
        }

        ColumnLayout {
            width: onboardingDialog.availableWidth
            spacing: 14
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            // Step Progress Indicator
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Repeater {
                    model: [
                        qsTr("1. Start"),
                        qsTr("2. Certificate"),
                        qsTr("3. First NIP")
                    ]
                    delegate: Rectangle {
                        required property int index
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        radius: Math.min(4, theme.radius)
                        color: onboardingDialog.step === index
                               ? theme.accent
                               : (onboardingDialog.step > index ? (theme.colors.selection || "#333")
                                                                : (theme.colors.lighter_background || theme.background))

                        Label {
                            anchors.centerIn: parent
                            text: modelData
                            font.pixelSize: 12
                            font.bold: onboardingDialog.step === index
                            color: onboardingDialog.step === index ? theme.accentForeground : theme.foreground
                        }
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 590
                Layout.preferredHeight: 375
                clip: true
                currentIndex: onboardingDialog.step

                // Step 0: Welcome & Choose Demo vs Live Setup
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 12

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 14
                            font.bold: true
                            text: qsTr("Manage all property KSeF accounts from one screen — without repeated 2FA")
                        }

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            opacity: 0.85
                            text: qsTr("KSeF 2.0 API allows one Master Certificate (Type 1) or encrypted KSeF tokens to synchronize invoices for every managed NIP automatically. All secrets stay encrypted locally with AES-256-GCM.")
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: modeCol.implicitHeight + 20
                            radius: theme.radius
                            color: theme.colors.lighter_background || theme.background
                            border.color: !onboardingDialog.liveSetup ? theme.accent : (theme.colors.selection || "#444")

                            ColumnLayout {
                                id: modeCol
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 4
                                RadioButton {
                                    objectName: "onboardingDemoRadio"
                                    Layout.fillWidth: true
                                    checked: !onboardingDialog.liveSetup
                                    text: qsTr("Quick start with Demo data (5 sample Polish properties)")
                                    onClicked: onboardingDialog.liveSetup = false
                                }
                                Label {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 32
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 11
                                    opacity: 0.75
                                    text: qsTr("Explore unified invoices, FA(2) XML, UPO confirmations, and expiry alerts right away.")
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: liveCol.implicitHeight + 20
                            radius: theme.radius
                            color: theme.colors.lighter_background || theme.background
                            border.color: onboardingDialog.liveSetup ? theme.accent : (theme.colors.selection || "#444")

                            ColumnLayout {
                                id: liveCol
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 4
                                RadioButton {
                                    objectName: "onboardingLiveRadio"
                                    Layout.fillWidth: true
                                    checked: onboardingDialog.liveSetup
                                    text: qsTr("Configure my real KSeF 2.0 accounts")
                                    onClicked: onboardingDialog.liveSetup = true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 32
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 11
                                    opacity: 0.75
                                    text: qsTr("Start clean, set up your Master Certificate Type 1, and add your first property NIP.")
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 11
                            font.bold: true
                            color: theme.colors.yellow || "#eab308"
                            text: qsTr("BETA software (v0.1.0-beta.8) — please test in Demo mode before production use.")
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: qsTr("Interface language:")
                                font.pixelSize: 12
                                opacity: 0.8
                            }
                            Button {
                                flat: !translator.language.startsWith("pl")
                                Material.roundedScale: theme.radius
                                text: "Polski"
                                onClicked: translator.setOverrideLanguage("pl")
                            }
                            Button {
                                flat: translator.language.startsWith("pl")
                                Material.roundedScale: theme.radius
                                text: "English"
                                onClicked: translator.setOverrideLanguage("en")
                            }
                            Item { Layout.fillWidth: true }
                        }

                        Item { Layout.fillHeight: true }
                    }
                }

                // Step 1: Master Certificate Type 1 Setup
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            opacity: 0.85
                            text: qsTr("One-time setup: each property grants permissions to your company NIP (in KSeF or via ZAW-FA). Then paste your single Master Certificate Type 1 below (valid up to 2 years, no 2FA).")
                        }

                        TextField {
                            id: obCertLabel
                            Layout.fillWidth: true
                            placeholderText: qsTr("Certificate label (e.g. Property Manager Co.)")
                        }

                        TextField {
                            id: obCertNip
                            Layout.fillWidth: true
                            placeholderText: qsTr("Property manager NIP (10 digits)")
                        }

                        Label {
                            visible: obCertNip.text.length > 0 && !backend.validateNip(obCertNip.text)
                            text: qsTr("Invalid Polish NIP checksum")
                            color: theme.colors.red || "#ef4444"
                            font.pixelSize: 11
                        }

                        TextField {
                            id: obCertExpiry
                            Layout.fillWidth: true
                            placeholderText: qsTr("Expiry date YYYY-MM-DD (default: +2 years)")
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            TextField {
                                id: obCertPem
                                Layout.fillWidth: true
                                placeholderText: qsTr("X.509 Certificate (.crt / .pem file path or PEM)")
                            }
                            Button {
                                Material.roundedScale: theme.radius
                                text: qsTr("Choose file...")
                                onClicked: {
                                    certFilePicker.targetField = obCertPem
                                    certFilePicker.open()
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            TextField {
                                id: obCertKey
                                Layout.fillWidth: true
                                placeholderText: qsTr("Private Key (.key / .pem file path or PEM)")
                            }
                            Button {
                                Material.roundedScale: theme.radius
                                text: qsTr("Choose file...")
                                onClicked: {
                                    keyFilePicker.targetField = obCertKey
                                    keyFilePicker.open()
                                }
                            }
                        }

                        TextField {
                            id: obCertPass
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            placeholderText: qsTr("Private key passphrase (if key is encrypted)")
                        }

                        Item { Layout.fillHeight: true }
                    }
                }

                // Step 2: Add First Property NIP
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            opacity: 0.85
                            text: qsTr("Add your first managed property (NIP). You can add unlimited properties later with the N shortcut.")
                        }

                        TextField {
                            id: obAccName
                            Layout.fillWidth: true
                            placeholderText: qsTr("Property / Entity name (e.g. WM ul. Kwiatowa 5)")
                        }

                        TextField {
                            id: obAccNip
                            Layout.fillWidth: true
                            placeholderText: qsTr("10-digit NIP")
                        }

                        Label {
                            visible: obAccNip.text.length > 0 && !backend.validateNip(obAccNip.text)
                            text: qsTr("Invalid Polish NIP checksum")
                            color: theme.colors.red || "#ef4444"
                            font.pixelSize: 11
                        }

                        ComboBox {
                            id: obAccAuth
                            Layout.fillWidth: true
                            Material.roundedScale: theme.radius
                            model: [
                                qsTr("Master Certificate Type 1 (no 2FA, recommended)"),
                                qsTr("Per-account KSeF Token (encrypted)")
                            ]
                        }

                        ComboBox {
                            id: obAccEnv
                            Layout.fillWidth: true
                            Material.roundedScale: theme.radius
                            model: backend.testServerEnabled
                                   ? [
                                       qsTr("KSeF Production (api.ksef.mf.gov.pl)"),
                                       qsTr("KSeF Test (api-test.ksef.mf.gov.pl)"),
                                       qsTr("Demo / Mock mode (offline simulation)")
                                     ]
                                   : [
                                       qsTr("KSeF Production (api.ksef.mf.gov.pl)"),
                                       qsTr("Demo / Mock mode (offline simulation)")
                                     ]
                        }

                        TextField {
                            id: obAccToken
                            Layout.fillWidth: true
                            visible: obAccAuth.currentIndex === 1
                            echoMode: TextInput.Password
                            placeholderText: qsTr("KSeF Token (stored encrypted with AES-256-GCM)")
                        }

                        Item { Layout.fillHeight: true }
                    }
                }
            }

            // Wizard Footer Navigation
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Button {
                    flat: true
                    Material.roundedScale: theme.radius
                    text: qsTr("Skip")
                    onClicked: {
                        backend.completeOnboarding()
                        onboardingDialog.close()
                    }
                }

                Item { Layout.fillWidth: true }

                Button {
                    visible: onboardingDialog.step > 0
                    Material.roundedScale: theme.radius
                    text: qsTr("Back")
                    onClicked: onboardingDialog.step -= 1
                }

                Button {
                    id: onboardingNextButton
                    objectName: "onboardingNextButton"
                    highlighted: true
                    leftPadding: 18
                    rightPadding: 18
                    Material.roundedScale: theme.radius
                    background: Rectangle {
                        implicitHeight: 36
                        radius: theme.radius
                        color: theme.accent
                        opacity: onboardingNextButton.pressed ? 0.85 : 1.0
                    }
                    contentItem: Label {
                        text: onboardingDialog.step === 0 && !onboardingDialog.liveSetup
                              ? qsTr("Start with Demo")
                              : (onboardingDialog.step < 2 ? qsTr("Next") : qsTr("Finish setup"))
                        color: theme.accentForeground
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: {
                        if (onboardingDialog.step === 0) {
                            if (!onboardingDialog.liveSetup) {
                                backend.loadDemoWorkspace()
                                backend.completeOnboarding()
                                onboardingDialog.close()
                            } else {
                                backend.startFreshWorkspace()
                                onboardingDialog.step = 1
                            }
                        } else if (onboardingDialog.step === 1) {
                            if (obCertLabel.text.trim().length > 0 && backend.validateNip(obCertNip.text)) {
                                if (!backend.configureMasterCert(obCertLabel.text, obCertNip.text,
                                                                 obCertPem.text, obCertKey.text,
                                                                 obCertPass.text, obCertExpiry.text)) {
                                    return
                                }
                            }
                            onboardingDialog.step = 2
                        } else {
                            if (obAccName.text.trim().length > 0 && backend.validateNip(obAccNip.text)) {
                                const auth = obAccAuth.currentIndex === 0 ? "master_cert" : "ksef_token"
                                const envs = backend.testServerEnabled ? ["prod", "test", "demo"] : ["prod", "demo"]
                                backend.addAccount(obAccName.text, obAccNip.text, auth,
                                                   envs[obAccEnv.currentIndex] || "prod", obAccToken.text, "")
                            }
                            backend.completeOnboarding()
                            onboardingDialog.close()
                        }
                    }
                }
            }
        }
    }

    // Keyboard Shortcuts Help Overlay
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: parent
        modal: true
        focus: true
        padding: 24
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || "#444"
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label { text: qsTr("Keyboard shortcuts"); font.pixelSize: 16; font.bold: true }
            Label { text: qsTr("Space — Sync all KSeF accounts") }
            Label { text: qsTr("N — Add managed property (NIP)") }
            Label { text: qsTr("C — Configure Master Certificate Type 1") }
            Label { text: qsTr("O — Open setup wizard") }
            Label { text: qsTr("1 / 2 / 3 — Switch Preview / FA XML / UPO") }
            Label { text: qsTr("Ctrl+P — Print selected invoice") }
            Label { text: qsTr("/ — Search invoices") }
            Label { text: qsTr("? — Toggle this help") }
            Label { text: qsTr("Q — Quit") }
        }
    }
}
