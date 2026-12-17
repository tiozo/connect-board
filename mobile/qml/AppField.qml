import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: control
    implicitHeight: 44
    leftPadding: 12
    rightPadding: 12
    font.pixelSize: 15
    color: "#233c37"
    background: Rectangle {
        radius: 12
        border.width: control.activeFocus ? 2 : 1
        border.color: control.activeFocus ? "#233c37" : "#d9d4c6"
    }
}
