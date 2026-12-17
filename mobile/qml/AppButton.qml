import QtQuick
import QtQuick.Controls.Basic

Button {
    id: control
    property bool primary: false
    property bool danger: false
    // For buttons placed on the dark viewer background.
    property bool onDark: false
    readonly property color ink: danger ? (onDark ? "#ffb3a7" : "#8f2f2f") : (onDark ? "#f8f5ec" : "#233c37")

    implicitHeight: 44
    leftPadding: 14
    rightPadding: 14
    font.pixelSize: 15
    Accessible.name: text

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.primary ? "#f8f5ec" : control.ink
        opacity: control.enabled ? 1 : 0.45
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: 12
        color: control.primary ? "#233c37" : control.onDark ? "#33504a" : "#ffffff"
        border.width: control.visualFocus ? 3 : control.primary ? 0 : 1
        border.color: control.visualFocus ? "#ff805e" : control.onDark ? "#5d7a73" : "#d9d4c6"
        opacity: !control.enabled ? 0.5 : control.down ? 0.75 : 1
    }
}
