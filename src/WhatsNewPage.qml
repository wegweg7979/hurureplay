import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What this image is and what changed in it.
//
// Two sources, deliberately different in kind: the changelog is written by hand
// in the payload (it can say why), the package delta is read from rpm-ostree (it
// cannot be wrong, and it disagrees with a hand-written summary the moment
// someone forgets). Neither pretends to be the other.
Item {
    id: page

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 10

        Label {
            text: welcome.changelogTitle.length > 0 ? welcome.changelogTitle : qsTr("This image")
            color: theme.foreground
            font.family: theme.fontFamily
            font.pixelSize: 15
            font.bold: true
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Label {
                text: backend.imageVersion
                color: theme.muted
                font.family: "monospace"
                font.pixelSize: 11
            }

            Label {
                text: welcome.changeSummary
                color: theme.muted
                font.family: theme.fontFamily
                font.pixelSize: 11
                Layout.fillWidth: true
                elide: Text.ElideRight
            }

            Button {
                text: qsTr("Reread")
                onClicked: welcome.refresh()
            }
        }

        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            ScrollView {
                SplitView.fillWidth: true
                SplitView.preferredWidth: page.width * 0.55
                clip: true

                TextArea {
                    id: notes
                    readOnly: true
                    // The payload ships markdown; showing it verbatim beats a
                    // half-implemented renderer that silently eats a line.
                    text: welcome.changelog.length > 0
                          ? welcome.changelog
                          : qsTr("No changelog.md on this image.")
                    color: theme.foreground
                    font.family: theme.fontFamily
                    font.pixelSize: 12
                    wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                }
            }

            // The delta of the booted deployment against the one before it:
            // the honest answer to "what did the last rebase do to me".
            ListView {
                SplitView.fillWidth: true
                SplitView.preferredWidth: page.width * 0.45
                clip: true
                model: welcome.changes
                spacing: 1

                ScrollBar.vertical: ScrollBar {}

                delegate: Item {
                    id: changeRow
                    required property var modelData
                    width: ListView.view.width
                    height: 24

                    readonly property string section: modelData.section
                    readonly property color tint: section === "added" ? theme.green
                                                    : section === "removed" ? theme.red
                                                    : theme.yellow

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        spacing: 8

                        Rectangle {
                            Layout.preferredWidth: 3
                            Layout.fillHeight: true
                            Layout.topMargin: 4
                            Layout.bottomMargin: 4
                            color: changeRow.tint
                            radius: 1
                        }

                        Label {
                            text: changeRow.modelData.name
                            color: theme.foreground
                            font.family: "monospace"
                            font.pixelSize: 11
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }

                        Label {
                            text: changeRow.modelData.detail
                            color: theme.muted
                            font.family: "monospace"
                            font.pixelSize: 10
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    }
}
