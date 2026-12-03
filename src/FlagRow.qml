import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A toggle that explains itself: the name, the switch, and one line on what the
// flag actually does to the machine.
Item {
    id: flag
    property string label: ""
    property string description: ""
    property bool checked: false
    property bool enabledFlag: true
    signal toggled(bool value)

    implicitHeight: Math.max(46, text.implicitHeight + 22)

    Rectangle {
        anchors.fill: parent
        radius: Math.min(6, theme.radius)
        color: theme.darkBackground
        border.width: 1
        border.color: flag.checked ? Qt.rgba(0.48, 0.64, 0.97, 0.45) : theme.lighterBackground
    }

    CheckBox {
        id: box
        anchors.left: parent.left
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        checked: flag.checked
        enabled: flag.enabledFlag
        Material.accent: theme.accent
        onClicked: flag.toggled(checked)
    }

    Column {
        id: text
        anchors.left: box.right
        anchors.leftMargin: 2
        anchors.right: parent.right
        anchors.rightMargin: 12
        anchors.verticalCenter: parent.verticalCenter
        spacing: 3

        Text {
            width: parent.width
            text: flag.label
            font.family: theme.fontFamily
            font.pixelSize: 13
            color: flag.enabledFlag ? theme.brightForeground : theme.muted
        }
        Text {
            width: parent.width
            text: flag.description
            wrapMode: Text.WordWrap
            font.family: theme.fontFamily
            font.pixelSize: 11
            color: theme.muted
        }
    }
}
