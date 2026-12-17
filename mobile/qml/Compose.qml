import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

Item {
    id: root
    required property QtObject api
    // The chosen account, not a list position: the friend list can reload and reorder.
    property string recipientId: ""
    property string attachment: ""
    property string attachmentName: ""
    property string attachmentError: ""
    readonly property string recipientName: nameOf(recipientId, api.friends)
    readonly property int noteSize: api.noteLength(noteArea.text)
    readonly property bool sending: api.sendStatus === "pending"
    signal openFriendsRequested()

    function nameOf(accountId, people) {
        for (let index = 0; index < people.length; ++index) {
            if (people[index].accountId === accountId)
                return people[index].displayName
        }
        return ""
    }
    function chooseRecipient(accountId) { recipientId = accountId }
    function attach(path) {
        const info = api.inspectAttachment(path)
        attachment = info.ok ? path : ""
        attachmentName = info.ok ? info.name : ""
        attachmentError = info.error
        draftEdited()
    }
    function removeAttachment() {
        attachment = ""
        attachmentName = ""
        attachmentError = ""
    }
    function clearDraft() {
        noteArea.clear()
        removeAttachment()
    }
    // Starting a new draft dismisses the previous send's result.
    function draftEdited() {
        if (api.sendStatus !== "idle" && (noteArea.length > 0 || attachment !== ""))
            api.resetSendStatus()
    }

    Connections {
        target: root.api
        function onSendSucceeded() { root.clearDraft() }
        function onAccountChanged() {
            if (!root.api.signedIn) {
                root.recipientId = ""
                root.clearDraft()
            }
        }
        function onFriendsChanged() {
            const people = root.api.friends
            if (root.nameOf(root.recipientId, people) === "")
                root.recipientId = people.length === 1 ? people[0].accountId : ""
        }
    }
    FileDialog {
        id: picker
        objectName: "picturePicker"
        title: "Choose a picture"
        nameFilters: ["Pictures (*.jpg *.jpeg *.png *.gif)"]
        onAccepted: root.attach(selectedFile.toString())
    }

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.height + 48
        clip: true

        Column {
            id: column
            x: 20; y: 24
            width: parent.width - 40
            spacing: 14

            Text {
                text: "New post"
                color: "#233c37"
                font { pixelSize: 32; bold: true }
            }
            Text {
                width: parent.width
                visible: root.api.friends.length === 0
                text: "Add a friend before sending a post."
                color: "#516962"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
            AppButton {
                visible: root.api.friends.length === 0
                primary: true
                text: "Add a friend"
                onClicked: root.openFriendsRequested()
            }
            ComboBox {
                id: recipientBox
                leftPadding: 12
                font.pixelSize: 15
                background: Rectangle {
                    radius: 12
                    border.width: recipientBox.visualFocus ? 2 : 1
                    border.color: recipientBox.visualFocus ? "#233c37" : "#d9d4c6"
                }
                objectName: "recipient"
                width: parent.width
                height: 44
                visible: root.api.friends.length > 0
                enabled: !root.sending
                model: root.api.friends
                textRole: "displayName"
                valueRole: "accountId"
                displayText: root.recipientName === "" ? "Choose a friend" : "To " + root.recipientName
                Accessible.name: "Recipient, " + displayText
                onActivated: index => root.chooseRecipient(valueAt(index))
            }
            TextArea {
                id: noteArea
                objectName: "note"
                width: parent.width
                height: Math.max(140, implicitHeight)
                enabled: !root.sending
                placeholderText: "Write a note (optional with a picture)"
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.PlainText
                font.pixelSize: 16
                color: "#233c37"
                padding: 12
                background: Rectangle {
                    radius: 12
                    border.width: noteArea.activeFocus ? 2 : 1
                    border.color: noteArea.activeFocus ? "#233c37" : "#d9d4c6"
                }
                Accessible.name: "Note"
                onTextChanged: root.draftEdited()
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignRight
                text: root.noteSize + " / 2000"
                color: root.noteSize > 2000 ? "#8f2f2f" : "#516962"
                font.pixelSize: 12
            }
            Text {
                width: parent.width
                text: "Posts disappear for both of you after 24 hours."
                color: "#516962"
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
            Image {
                objectName: "attachmentPreview"
                visible: root.attachment !== ""
                width: parent.width
                height: 180
                fillMode: Image.PreserveAspectFit
                sourceSize.height: 360
                source: root.attachment
                Accessible.name: "Selected picture, " + root.attachmentName
            }
            Row {
                spacing: 10
                AppButton {
                    objectName: "pickAttachment"
                    enabled: !root.sending
                    text: root.attachment === "" ? "Add a picture" : "Change picture"
                    onClicked: picker.open()
                }
                AppButton {
                    objectName: "removeAttachment"
                    visible: root.attachment !== ""
                    enabled: !root.sending
                    text: "Remove"
                    Accessible.name: "Remove picture"
                    onClicked: root.removeAttachment()
                }
            }
            Text {
                objectName: "attachmentError"
                width: parent.width
                visible: text !== ""
                text: root.attachmentError
                color: "#8f2f2f"
                wrapMode: Text.Wrap
            }
            Row {
                spacing: 10
                AppButton {
                    objectName: "sendPost"
                    primary: true
                    text: root.sending ? "Sending..." : "Send"
                    enabled: !root.sending && root.recipientName !== "" && root.noteSize <= 2000
                        && (noteArea.text.trim() !== "" || root.attachment !== "")
                    onClicked: root.api.sendPost(root.recipientId, noteArea.text, root.attachment)
                }
                AppButton {
                    objectName: "retryPost"
                    visible: root.api.sendStatus === "failed"
                    text: "Retry"
                    Accessible.name: "Retry failed send"
                    onClicked: root.api.retrySend()
                }
            }
            Text {
                objectName: "sendResult"
                width: parent.width
                visible: text !== ""
                text: root.api.sendStatus === "success" ? "Delivered"
                    : root.api.sendStatus === "failed" ? "Not delivered. " + root.api.lastError
                    : root.api.sendStatus === "invalid" ? root.api.lastError
                    : ""
                color: root.api.sendStatus === "success" ? "#233c37" : "#8f2f2f"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
        }
    }
}
