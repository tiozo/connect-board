import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    required property QtObject api
    signal closeRequested()
    color: "#f8f5ec"

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.height + 48
        clip: true

        Column {
            id: column
            x: 20; y: 24
            width: parent.width - 40
            spacing: 12

            Row {
                spacing: 12
                Button {
                    objectName: "composeBack"
                    text: "Back"
                    Accessible.name: "Back to board"
                    onClicked: root.closeRequested()
                }
                Text {
                    text: "New post"
                    color: "#233c37"
                    font { pixelSize: 28; bold: true }
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
            Text {
                text: "Send to one friend"
                color: "#516962"
                font { pixelSize: 12; letterSpacing: 1 }
            }
            ComboBox {
                id: recipientCombo
                objectName: "recipient"
                width: parent.width
                model: root.api.friends
                textRole: "displayName"
                enabled: root.api.friends.length > 0
                Accessible.name: "Recipient"
            }
            Text {
                width: parent.width
                visible: root.api.friends.length === 0
                text: "Add a friend before sending a post."
                color: "#8f2f2f"
                wrapMode: Text.Wrap
            }
            TextArea {
                id: noteArea
                objectName: "note"
                width: parent.width
                height: 130
                placeholderText: "Write a note (optional when attaching media)"
                wrapMode: TextEdit.Wrap
                Accessible.name: "Note"
            }
            TextField {
                id: attachmentField
                objectName: "attachment"
                width: parent.width
                placeholderText: "Attachment path (.jpg, .png, .gif)"
                Accessible.name: "Attachment file path"
            }
            Row {
                spacing: 10
                Button {
                    objectName: "sendPost"
                    text: root.api.sendStatus === "pending" ? "Sending..." : "Send"
                    enabled: root.api.signedIn && root.api.sendStatus !== "pending" && root.api.friends.length > 0
                    Accessible.name: root.api.sendStatus === "pending" ? "Sending" : "Send post"
                    onClicked: {
                        const friend = root.api.friends[recipientCombo.currentIndex]
                        if (friend)
                            root.api.sendPost(friend.accountId, noteArea.text, attachmentField.text)
                    }
                }
                Button {
                    objectName: "retryPost"
                    visible: root.api.sendStatus === "failed"
                    text: "Retry"
                    Accessible.name: "Retry failed send"
                    onClicked: root.api.retrySend()
                }
            }
            Text {
                width: parent.width
                text: root.api.sendStatus === "pending" ? "Sending..."
                    : root.api.sendStatus === "success" ? "Delivered"
                    : root.api.sendStatus === "failed" ? "Not delivered. Retry uses the same request key."
                    : ""
                color: root.api.sendStatus === "failed" ? "#8f2f2f" : "#233c37"
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                visible: root.api.lastError.length > 0 && root.api.sendStatus === "failed"
                text: root.api.lastError
                color: "#8f2f2f"
                wrapMode: Text.Wrap
            }
        }
    }
}
