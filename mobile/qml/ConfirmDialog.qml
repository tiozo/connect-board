import QtQuick
import QtQuick.Controls.Basic

Dialog {
    id: root
    property string message: ""
    property string confirmText: "Confirm"
    property var action: null

    function ask(heading, text, button, callback) {
        title = heading
        message = text
        confirmText = button
        action = callback
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 40 : 320, 360)
    modal: true
    padding: 20
    topPadding: 10
    onClosed: action = null

    background: Rectangle { radius: 18; color: "#f8f5ec" }
    header: Text {
        text: root.title
        textFormat: Text.PlainText
        padding: 20
        bottomPadding: 0
        color: "#233c37"
        font { pixelSize: 20; bold: true }
        wrapMode: Text.Wrap
    }
    contentItem: Column {
        spacing: 18
        Text {
            width: parent.width
            text: root.message
            color: "#516962"
            font.pixelSize: 15
            wrapMode: Text.Wrap
        }
        Row {
            anchors.right: parent.right
            spacing: 10
            AppButton {
                objectName: "confirmCancel"
                text: "Cancel"
                onClicked: root.close()
            }
            AppButton {
                objectName: "confirmAccept"
                text: root.confirmText
                danger: true
                onClicked: {
                    const callback = root.action
                    root.close()
                    if (callback)
                        callback()
                }
            }
        }
    }
}
