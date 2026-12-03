import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// One payload file: what the replay would do to it, and its path.
Item {
    id: row
    property string action: ""
    property string path: ""
    property bool hovered: false

    implicitHeight: 26

    Rectangle {
        anchors.fill: parent
        radius: Math.min(4, theme.radius)
        color: row.hovered ? theme.lighterBackground : "transparent"
    }

    HoverHandler {
        onHoveredChanged: row.hovered = hovered
    }

    Rectangle {
        id: badge
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: parent.left
        anchors.leftMargin: 6
        width: 62
        height: 17
        radius: Math.min(4, theme.radius)
        color: row.action === "identical" ? "transparent" : Qt.rgba(
                   row.action === "create" ? 0.0 : 1.0,
                   row.action === "create" ? 0.78 : 0.55,
                   row.action === "create" ? 0.55 : 0.0,
                   row.action === "identical" ? 0 : 0.16)
        border.width: row.action === "identical" ? 0 : 1
        border.color: Qt.rgba(
                          row.action === "create" ? 0.0 : 1.0,
                          row.action === "create" ? 0.78 : 0.55,
                          row.action === "create" ? 0.55 : 0.0,
                          0.55)

        Text {
            anchors.centerIn: parent
            text: row.action
            font.family: theme.fontFamily
            font.pixelSize: 10
            font.letterSpacing: 0.6
            color: row.action === "identical" ? theme.muted
                 : row.action === "create" ? theme.green : theme.red
        }
    }

    Text {
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: badge.right
        anchors.leftMargin: 10
        anchors.right: parent.right
        anchors.rightMargin: 8
        text: row.path
        elide: Text.ElideMiddle
        font.family: theme.fontFamily
        font.pixelSize: 12
        color: row.action === "identical" ? theme.muted : theme.foreground
    }
}
