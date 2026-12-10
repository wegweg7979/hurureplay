import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The flatpaks the image recommends, as a pick rather than a first-boot script.
// Installs are --user: no polkit prompt, nothing written into the image's
// /var/lib/flatpak, and uninstalling one is `flatpak uninstall --user <id>`.
Item {
    id: page

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Label {
                text: qsTr("Flatpaks the image suggests")
                color: theme.foreground
                font.family: theme.fontFamily
                font.pixelSize: 15
                font.bold: true
            }

            Label {
                text: welcome.listPresent
                      ? qsTr("%1 of %2 already installed").arg(welcome.installedCount).arg(welcome.flatpaks.length)
                      : qsTr("no flatpaks.list on this image")
                color: theme.muted
                font.family: theme.fontFamily
                font.pixelSize: 12
            }

            Item { Layout.fillWidth: true }

            Button {
                text: qsTr("Install selected")
                enabled: !welcome.busy && page.selection().length > 0
                onClicked: welcome.install(page.selection())
            }
        }

        // Selection lives here, not in the model: the model is re-read after an
        // install, and a tick box that forgets itself mid-transaction is worse
        // than no tick box.
        property var picked: ({})

        function selection() {
            const out = []
            for (const id in page.picked)
                if (page.picked[id])
                    out.push(id)
            return out
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: welcome.flatpaks
            spacing: 2

            ScrollBar.vertical: ScrollBar {}

            delegate: Item {
                id: row
                required property var modelData
                width: list.width
                height: 30

                readonly property bool installed: modelData.installed === true
                readonly property string appId: modelData.id

                Rectangle {
                    anchors.fill: parent
                    radius: Math.min(4, theme.radius)
                    color: hover.hovered ? theme.lighterBackground : "transparent"
                }
                HoverHandler { id: hover }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    spacing: 10

                    CheckBox {
                        checked: page.picked[row.appId] === true
                        enabled: !row.installed && !welcome.busy
                        onToggled: {
                            const next = Object.assign({}, page.picked)
                            next[row.appId] = checked
                            page.picked = next
                        }
                    }

                    Label {
                        text: row.appId
                        color: row.installed ? theme.muted : theme.foreground
                        font.family: theme.fontFamily
                        font.pixelSize: 13
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }

                    Label {
                        text: row.modelData.summary || ""
                        color: theme.muted
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        Layout.maximumWidth: list.width * 0.45
                        elide: Text.ElideRight
                    }

                    Label {
                        visible: row.installed
                        text: qsTr("installed")
                        color: theme.green
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                    }
                }
            }
        }

        // flatpak's own output, because a silent install is indistinguishable
        // from a hung one.
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 150 : 0
            visible: welcome.logText.length > 0
            clip: true

            TextArea {
                readOnly: true
                text: welcome.logText
                color: welcome.logIsError ? theme.red : theme.foreground
                font.family: "monospace"
                font.pixelSize: 11
                wrapMode: TextArea.WrapAnywhere
            }
        }
    }
}
