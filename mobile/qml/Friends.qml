import QtQuick
import QtQuick.Controls.Basic

Item {
    id: root
    required property QtObject api
    required property QtObject confirm
    // Accepting is only offered for the exact code whose sender was shown.
    property string previewedCode: ""
    property string inviteMessage: ""
    property bool inviteFailed: false

    function say(text, failed) {
        inviteMessage = text
        inviteFailed = failed
    }

    Connections {
        target: root.api
        function onInvitationPreviewed(ok, inviterName, expiresAt, code) {
            if (!ok || code !== codeField.text.trim())
                return
            root.previewedCode = code
            root.say("Invite from " + inviterName + ", valid until " + expiresAt, false)
        }
        function onInvitationAccepted(friendName) {
            codeField.clear()
            root.say("You and " + friendName + " are now friends.", false)
        }
        function onErrorOccurred(operation, code, message) {
            if (operation === "invitation-preview" || operation === "invitation-accept") {
                root.previewedCode = ""
                root.say(message, true)
            }
        }
        function onAccountChanged() {
            if (!root.api.signedIn) {
                codeField.clear()
                root.say("", false)
            }
        }
    }

    component SectionTitle: Text {
        color: "#516962"
        font { pixelSize: 12; letterSpacing: 1 }
        topPadding: 8
    }
    component PersonCard: Rectangle {
        id: person
        default property alias buttons: buttonRow.data
        property string name: ""
        width: parent ? parent.width : 0
        height: 64
        radius: 12
        color: "#ffffff"
        Text {
            anchors { left: parent.left; right: buttonRow.left; verticalCenter: parent.verticalCenter; leftMargin: 14; rightMargin: 8 }
            text: person.name
            textFormat: Text.PlainText
            color: "#233c37"
            font { pixelSize: 17; bold: true }
            elide: Text.ElideRight
        }
        Row {
            id: buttonRow
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 8
        }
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
            spacing: 12

            Text {
                text: "Friends"
                color: "#233c37"
                font { pixelSize: 32; bold: true }
            }
            Text {
                width: parent.width
                visible: root.api.lastError.length > 0 && !root.inviteFailed
                text: root.api.lastError
                color: "#8f2f2f"
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                visible: root.api.friends.length === 0
                text: "No friends yet. Share an invite code, or enter one you received."
                color: "#516962"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
            Repeater {
                model: root.api.friends
                PersonCard {
                    id: friendCard
                    required property var modelData
                    name: modelData.displayName
                    AppButton {
                        text: "Remove"
                        Accessible.name: "Remove " + friendCard.name
                        onClicked: {
                            const accountId = friendCard.modelData.accountId
                            root.confirm.ask(
                                "Remove " + friendCard.name + "?",
                                "You won't be able to send each other new posts. Existing posts stay.",
                                "Remove",
                                () => root.api.removeFriend(accountId))
                        }
                    }
                    AppButton {
                        danger: true
                        text: "Block"
                        Accessible.name: "Block " + friendCard.name
                        onClicked: {
                            const accountId = friendCard.modelData.accountId
                            root.confirm.ask(
                                "Block " + friendCard.name + "?",
                                "This ends the friendship and hides your posts from each other until you unblock.",
                                "Block",
                                () => root.api.blockAccount(accountId))
                        }
                    }
                }
            }

            SectionTitle { text: "HAVE A CODE?" }
            AppField {
                id: codeField
                objectName: "inviteCode"
                width: parent.width
                placeholderText: "Enter an invite code"
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhPreferUppercase
                Accessible.name: "Invite code"
                onTextChanged: {
                    root.previewedCode = ""
                    root.say("", false)
                }
                onAccepted: {
                    if (text.trim() !== "" && root.previewedCode === "")
                        root.api.previewInvitation(text.trim())
                }
            }
            Text {
                objectName: "inviteMessage"
                width: parent.width
                visible: text !== ""
                text: root.inviteMessage
                textFormat: Text.PlainText
                color: root.inviteFailed ? "#8f2f2f" : "#233c37"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
            AppButton {
                objectName: "previewInvitation"
                visible: root.previewedCode === ""
                enabled: codeField.text.trim() !== ""
                text: "Check code"
                Accessible.name: "Check who sent this code"
                onClicked: root.api.previewInvitation(codeField.text.trim())
            }
            AppButton {
                objectName: "acceptInvitation"
                visible: root.previewedCode !== ""
                primary: true
                text: "Accept invite"
                onClicked: root.api.acceptInvitation(root.previewedCode)
            }

            SectionTitle { text: "YOUR INVITE CODES" }
            Text {
                width: parent.width
                text: "Each code works once and expires after 24 hours."
                color: "#516962"
                wrapMode: Text.Wrap
            }
            Repeater {
                model: root.api.invitations
                Rectangle {
                    id: inviteCard
                    required property var modelData
                    width: parent.width
                    height: 100
                    radius: 12
                    color: "#ffffff"
                    TextEdit {
                        id: codeText
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                        text: inviteCard.modelData.code
                        readOnly: true
                        selectByMouse: true
                        color: "#233c37"
                        font { pixelSize: 17; bold: true }
                        Accessible.name: "Invite code " + text
                    }
                    Text {
                        anchors { left: codeText.left; right: inviteButtons.left; verticalCenter: inviteButtons.verticalCenter; rightMargin: 8 }
                        text: "Until " + inviteCard.modelData.expiresAt
                        color: "#516962"
                        elide: Text.ElideRight
                    }
                    Row {
                        id: inviteButtons
                        anchors { right: parent.right; bottom: parent.bottom; margins: 10 }
                        spacing: 8
                        AppButton {
                            text: "Copy"
                            Accessible.name: "Copy invite code"
                            onClicked: {
                                codeText.selectAll()
                                codeText.copy()
                                codeText.deselect()
                            }
                        }
                        AppButton {
                            text: "Cancel"
                            Accessible.name: "Cancel invite code"
                            onClicked: root.api.cancelInvitation(inviteCard.modelData.id)
                        }
                    }
                }
            }
            AppButton {
                objectName: "createInvitation"
                text: "Create invite code"
                onClicked: root.api.createInvitation()
            }

            SectionTitle {
                visible: root.api.blocks.length > 0
                text: "BLOCKED"
            }
            Repeater {
                model: root.api.blocks
                PersonCard {
                    id: blockedCard
                    required property var modelData
                    name: modelData.displayName
                    AppButton {
                        text: "Unblock"
                        Accessible.name: "Unblock " + blockedCard.name
                        onClicked: root.api.unblockAccount(blockedCard.modelData.accountId)
                    }
                }
            }
        }
    }
}
