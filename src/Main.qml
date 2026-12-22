import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The app's single window. Layout and keys live here; the payload comparison,
// the deployment read and every process live in Status (src/status.cpp).
ApplicationWindow {
    id: window

    width: 1040
    height: 780
    // Low on purpose: this is tiled on a tiling compositor, and a minimum that
    // fights the layout gets the window clipped instead of reported.
    minimumWidth: 720
    minimumHeight: 520
    visible: true
    title: qsTr("huru replay")
    color: theme.background

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius > 0 ? Material.Medium : Material.NotRounded

    property bool noTheme: backend.lastNoTheme
    property bool noReload: backend.lastNoReload
    property bool onlyChanges: true
    property bool showLog: true

    // --tab, for the offscreen renders in docs/ and for jumping straight to a
    // section when a box only needs one of them.
    Component.onCompleted: {
        tabs.currentIndex = Math.max(0, Math.min(2, initialTab))
        backend.refresh()
        welcome.refresh()
    }

    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; onActivated: window.runReplay() }
    Shortcut { sequence: "P"; context: Qt.ApplicationShortcut; onActivated: if (!backend.scanning) backend.refresh() }
    Shortcut { sequence: "U"; context: Qt.ApplicationShortcut; onActivated: window.onlyChanges = !window.onlyChanges }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; onActivated: window.showLog = !window.showLog }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }

    function runReplay() {
        if (!backend.payloadPresent || backend.running || backend.scanning || backend.scanFailed)
            return
        backend.replay(window.noTheme, window.noReload)
        window.showLog = true
    }

    // Rows the list shows: everything, or only what the replay would touch.
    property var visibleEntries: {
        const all = backend.entries
        if (!window.onlyChanges)
            return all
        const out = []
        for (let i = 0; i < all.length; ++i)
            if (all[i].action !== "identical")
                out.push(all[i])
        return out
    }

    // Three sections, one window: the replay this app has always done, the
    // flatpak pick the image used to install for you, and what changed between
    // deployments. The replay page is untouched -- it is wrapped, not rewritten.
    header: TabBar {
        id: tabs
        width: window.width
        TabButton { text: qsTr("Replay") }
        TabButton { text: qsTr("Flatpaks") }
        TabButton { text: qsTr("What's new") }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        Item {
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12

            // ---------------------------------------------------------------- header
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Text {
                    text: qsTr("huru replay")
                    font.family: theme.pixelFontFamily
                    font.pixelSize: 26
                    color: theme.brightForeground
                }

                Text {
                    text: qsTr("image payload → $HOME")
                    font.family: theme.fontFamily
                    font.pixelSize: 12
                    color: theme.muted
                    Layout.alignment: Qt.AlignBottom
                    Layout.bottomMargin: 5
                }

                Item { Layout.fillWidth: true }

                Rectangle {
                    radius: Math.min(4, theme.radius)
                    color: theme.darkBackground
                    border.width: 1
                    border.color: theme.lighterBackground
                    implicitWidth: imageLabel.implicitWidth + 20
                    implicitHeight: 24

                    Text {
                        id: imageLabel
                        anchors.centerIn: parent
                        text: backend.imageVersion !== "" ? backend.imageVersion
                                                          : qsTr("reading deployment…")
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: backend.imageChanged ? theme.yellow : theme.foreground
                    }

                    ToolTip.visible: hover.hovered
                    ToolTip.text: qsTr("%1\nbooted %2").arg(backend.imageDigest).arg(backend.imageBootedAt)
                    HoverHandler { id: hover }
                }

                ActionButton {
                    label: backend.scanning ? qsTr("Scanning…") : qsTr("Rescan  (P)")
                    enabledFlag: !backend.scanning && !backend.running
                    onClicked: backend.refresh()
                }
            }

            // ---------------------------------------------------------------- banner
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: banner.implicitHeight + 32
                radius: Math.min(8, theme.radius)
                color: theme.darkBackground
                border.width: 1
                border.color: backend.needsReplay ? Qt.rgba(1, 0.55, 0, 0.55)
                            : !backend.payloadPresent ? theme.red
                            : theme.lighterBackground

                RowLayout {
                    id: banner
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 16

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Text {
                            Layout.fillWidth: true
                            // Status itself reports scanning / scan-failed
                            // headlines, so there is no empty-headline case.
                            text: backend.headline
                            wrapMode: Text.WordWrap
                            font.family: theme.fontFamily
                            font.pixelSize: 20
                            font.bold: true
                            color: backend.needsReplay ? theme.yellow
                                 : !backend.payloadPresent ? theme.red
                                 : theme.green
                        }

                        Text {
                            Layout.fillWidth: true
                            text: backend.detail
                            wrapMode: Text.WordWrap
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            lineHeight: 1.25
                            color: theme.foreground
                        }
                    }

                    ColumnLayout {
                        spacing: 8

                        ActionButton {
                            label: backend.running ? qsTr("Replaying…")
                                 : backend.needsReplay ? qsTr("Replay now  (R)")
                                 : qsTr("Replay anyway  (R)")
                            primary: true
                            enabledFlag: backend.payloadPresent && !backend.running && !backend.scanning && !backend.scanFailed
                            onClicked: window.runReplay()
                            Layout.minimumWidth: 176
                        }

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: backend.running ? qsTr("running…")
                                                  : qsTr("cmd  %1").arg(backend.commandTextOf(window.noTheme, window.noReload))
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            color: theme.muted
                        }
                    }
                }
            }

            // ----------------------------------------------------------------- flags
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                FlagRow {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    enabledFlag: !backend.running
                    label: qsTr("--no-theme")
                    description: qsTr("Seed the config files only. Keeps the theme and wallpaper you "
                                      + "have now; without it the replay re-applies theme.conf and "
                                      + "advances the wallpaper.")
                    checked: window.noTheme
                    onToggled: (value) => {
                        window.noTheme = value
                        backend.rememberFlags(window.noTheme, window.noReload)
                    }
                }

                FlagRow {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    enabledFlag: !backend.running
                    label: qsTr("--no-reload")
                    description: qsTr("Do not ask the running shell or Hyprland to reload afterwards. "
                                      + "Use it when you intend to restart the session anyway.")
                    checked: window.noReload
                    onToggled: (value) => {
                        window.noReload = value
                        backend.rememberFlags(window.noTheme, window.noReload)
                    }
                }
            }

            // ---------------------------------------------------------------- content
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12

                // Payload files
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    // The side column's cards carry long sentences, and an unbounded
                    // implicitWidth there used to squeeze this panel to nothing.
                    Layout.minimumWidth: 380
                    radius: Math.min(8, theme.radius)
                    color: theme.darkBackground
                    border.width: 1
                    border.color: theme.lighterBackground

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true

                            Text {
                                text: window.onlyChanges
                                      ? qsTr("%1 to write").arg(backend.createCount + backend.backupCount)
                                      : qsTr("%1 payload files").arg(backend.totalCount)
                                font.family: theme.pixelFontFamily
                                font.pixelSize: 14
                                color: theme.brightForeground
                            }
                            Item { Layout.fillWidth: true }
                            Text {
                                text: qsTr("identical %1").arg(backend.identicalCount)
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.muted
                            }
                            CheckBox {
                                text: qsTr("only changes")
                                checked: window.onlyChanges
                                Material.accent: theme.accent
                                onToggled: window.onlyChanges = checked
                                font.pixelSize: 11
                            }
                        }

                        ListView {
                            id: entries
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            model: window.visibleEntries
                            spacing: 1
                            ScrollBar.vertical: ScrollBar { }
                            delegate: PayloadRow {
                                width: entries.width
                                action: modelData.action
                                path: modelData.rel
                            }

                            Text {
                                anchors.centerIn: parent
                                visible: entries.count === 0
                                text: backend.scanning ? qsTr("reading…")
                                      : backend.needsReplay ? qsTr("nothing to list")
                                      : qsTr("everything matches the image")
                                font.family: theme.fontFamily
                                font.pixelSize: 12
                                color: theme.muted
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Files that already match are left alone. A differing file is "
                                       + "copied aside as <name>.pre-hurunagus-<stamp> before the "
                                       + "image's version is written, so every replay is reversible.")
                            wrapMode: Text.WordWrap
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            color: theme.muted
                        }
                    }
                }

                // Side column: what the replay would switch off, and what it did last.
                // A Flickable, not a bare column: the cards are tall, and a column that
                // refuses to shrink pushes the footer off the bottom of a short window.
                Flickable {
                    id: sideScroll
                    Layout.fillHeight: true
                    Layout.preferredWidth: 320
                    Layout.minimumWidth: 260
                    Layout.maximumWidth: 340
                    clip: true
                    contentWidth: width
                    contentHeight: sideColumn.implicitHeight
                    flickableDirection: Flickable.VerticalFlick
                    ScrollBar.vertical: ScrollBar { }

                    ColumnLayout {
                        id: sideColumn
                        width: sideScroll.width - 10
                        spacing: 12

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: risky.implicitHeight + 24
                        radius: Math.min(8, theme.radius)
                        color: theme.darkBackground
                        border.width: 1
                        border.color: backend.riskyPlugins.length > 0 ? Qt.rgba(1, 0.55, 0, 0.45)
                                                                      : theme.lighterBackground

                        ColumnLayout {
                            id: risky
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 6

                            Text {
                                text: qsTr("would be switched off")
                                font.family: theme.pixelFontFamily
                                font.pixelSize: 13
                                color: theme.brightForeground
                            }
                            Text {
                                Layout.fillWidth: true
                                text: backend.riskyPlugins.length > 0
                                      ? qsTr("The replay writes shell.json whole, so these local-only "
                                             + "plugins lose their reference in it:")
                                      : qsTr("Nothing local-only is enabled — the payload's shell.json "
                                             + "already names everything this machine runs.")
                                wrapMode: Text.WordWrap
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.muted
                            }
                            Repeater {
                                model: backend.riskyPlugins
                                delegate: Text {
                                    Layout.fillWidth: true
                                    text: "• " + modelData.id + "   →  omarchy plugin enable " + modelData.id
                                    wrapMode: Text.WordWrap
                                    font.family: theme.fontFamily
                                    font.pixelSize: 11
                                    color: theme.yellow
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: recent.implicitHeight + 24
                        radius: Math.min(8, theme.radius)
                        color: theme.darkBackground
                        border.width: 1
                        border.color: theme.lighterBackground

                        ColumnLayout {
                            id: recent
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 6

                            Text {
                                text: qsTr("recent replays")
                                font.family: theme.pixelFontFamily
                                font.pixelSize: 13
                                color: theme.brightForeground
                            }
                            Text {
                                Layout.fillWidth: true
                                text: backend.backups.length > 0
                                      ? qsTr("Backups still on disk, by the stamp in their name:")
                                      : qsTr("No .pre-hurunagus-* backups yet.")
                                wrapMode: Text.WordWrap
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.muted
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: backend.lastReplayAt !== ""
                                text: qsTr("last replay from this app: %1").arg(
                                          Qt.formatDateTime(new Date(backend.lastReplayAt), "d MMM HH:mm"))
                                wrapMode: Text.WordWrap
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.green
                            }
                            Repeater {
                                model: backend.backups
                                delegate: Text {
                                    Layout.fillWidth: true
                                    text: "• " + modelData.when + "  ·  " + modelData.count
                                          + (modelData.count === 1 ? qsTr(" file") : qsTr(" files"))
                                    font.family: theme.fontFamily
                                    font.pixelSize: 11
                                    color: theme.foreground
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: themeCard.implicitHeight + 24
                        radius: Math.min(8, theme.radius)
                        color: theme.darkBackground
                        border.width: 1
                        border.color: theme.lighterBackground

                        ColumnLayout {
                            id: themeCard
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 5

                            Text {
                                text: qsTr("theme.conf")
                                font.family: theme.pixelFontFamily
                                font.pixelSize: 13
                                color: theme.brightForeground
                            }
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("theme  %1\nwallpaper  %2")
                                      .arg(backend.themeName !== "" ? backend.themeName : "—")
                                      .arg(backend.background !== "" ? backend.background : "—")
                                wrapMode: Text.WordWrap
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.foreground
                            }
                            Text {
                                Layout.fillWidth: true
                                text: window.noTheme
                                      ? qsTr("--no-theme is on: neither is applied.")
                                      : qsTr("Applied after the files are seeded.")
                                wrapMode: Text.WordWrap
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.muted
                            }
                        }
                    }

                    }
                }
            }

            // ------------------------------------------------------------------- log
            Rectangle {
                Layout.fillWidth: true
                visible: window.showLog && (backend.logText !== "" || backend.running)
                // Fixed, not content-sized: the text lives in a Flickable, which
                // reports no implicit height, so a content-sized card collapsed to
                // its header and hid the output.
                Layout.preferredHeight: 190
                Layout.minimumHeight: 120
                radius: Math.min(8, theme.radius)
                color: theme.darkerBackground
                border.width: 1
                border.color: backend.logIsError ? theme.red : theme.lighterBackground

                ColumnLayout {
                    id: logColumn
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: backend.running ? qsTr("replay running")
                                                  : backend.scanFailed ? qsTr("could not read payload")
                                                  : backend.logIsError ? qsTr("replay failed")
                                                                       : qsTr("replay output")
                            font.family: theme.pixelFontFamily
                            font.pixelSize: 13
                            color: backend.logIsError ? theme.red : theme.brightForeground
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: qsTr("updated %1").arg(backend.updatedAt)
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            color: theme.muted
                        }
                    }

                    Flickable {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        contentHeight: logText.implicitHeight
                        flickableDirection: Flickable.VerticalFlick
                        ScrollBar.vertical: ScrollBar { }

                        TextEdit {
                            id: logText
                            width: parent.width
                            text: backend.logText
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                            font.family: "monospace"
                            font.pixelSize: 11
                            color: backend.logIsError ? theme.red : theme.foreground
                        }
                    }
                }
            }

            // ---------------------------------------------------------------- footer
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("R replay  ·  P rescan  ·  U only-changes  ·  L log  ·  Q quit")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.muted
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: qsTr("payload  %1").arg(backend.payloadDir)
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.muted
                }
            }
        }
        }

        // StackLayout itself shows only the current page; binding visible
        // here too would fight the layout manager for the same property.
        FlatpaksPage { }

        WhatsNewPage { }
    }

}
