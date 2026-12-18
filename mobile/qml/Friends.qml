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
    readonly property var invite: api.readInvite(codeField.text)

    function say(text, failed) {
        inviteMessage = text
        inviteFailed = failed
    }
    function check() {
        if (invite.server !== "" && invite.server !== api.baseUrl)
            say("This invite is for another server: " + invite.server, true)
        else
            api.previewInvitation(invite.code)
    }

    Connections {
        target: root.api
        function onInvitationPreviewed(ok, inviterName, expiresAt, code) {
            if (!ok || code !== root.invite.code)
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
                text: "No friends yet. Send someone an invite, or enter one you received."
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

            SectionTitle { text: "GOT AN INVITE?" }
            AppField {
                id: codeField
                objectName: "inviteCode"
                width: parent.width
                placeholderText: "Paste an invite link or code"
                inputMethodHints: Qt.ImhNoPredictiveText
                Accessible.name: "Invite link or code"
                onTextChanged: {
                    root.previewedCode = ""
                    root.say("", false)
                }
                onAccepted: {
                    if (root.invite.code !== "" && root.previewedCode === "")
                        root.check()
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
                enabled: root.invite.code !== ""
                text: "Check invite"
                Accessible.name: "Check who sent this invite"
                onClicked: root.check()
            }
            AppButton {
                objectName: "acceptInvitation"
                visible: root.previewedCode !== ""
                primary: true
                text: "Accept invite"
                onClicked: root.api.acceptInvitation(root.previewedCode)
            }

            SectionTitle { text: "INVITE A FRIEND" }
            Text {
                width: parent.width
                text: "Send the link in any chat, or let a friend scan the QR code. Each invite is for one person and expires after 24 hours."
                color: "#516962"
                wrapMode: Text.Wrap
            }
            Repeater {
                model: root.api.invitations
                Rectangle {
                    id: inviteCard
                    required property var modelData
                    property bool showingQr: false
                    width: parent.width
                    height: inviteColumn.height + 24
                    radius: 12
                    color: "#ffffff"
                    Column {
                        id: inviteColumn
                        x: 12; y: 12
                        width: parent.width - 24
                        spacing: 8
                        Image {
                            objectName: "inviteQr"
                            anchors.horizontalCenter: parent.horizontalCenter
                            visible: inviteCard.showingQr
                            source: inviteCard.showingQr ? root.api.inviteQrCode(inviteCard.modelData.code) : ""
                            width: Math.min(240, parent.width)
                            height: width
                            Accessible.name: "QR code with the invite link"
                        }
                        TextEdit {
                            id: linkText
                            objectName: "inviteLink"
                            width: parent.width
                            text: inviteCard.modelData.link
                            textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.WrapAnywhere
                            readOnly: true
                            selectByMouse: true
                            color: "#233c37"
                            font { pixelSize: 15; bold: true }
                            Accessible.name: "Invite link " + text
                        }
                        Text {
                            width: parent.width
                            text: "Until " + inviteCard.modelData.expiresAt
                            color: "#516962"
                            elide: Text.ElideRight
                        }
                        Row {
                            spacing: 8
                            AppButton {
                                objectName: "copyInvite"
                                primary: true
                                text: "Copy link"
                                onClicked: {
                                    linkText.selectAll()
                                    linkText.copy()
                                    linkText.deselect()
                                }
                            }
                            AppButton {
                                objectName: "toggleQr"
                                text: inviteCard.showingQr ? "Hide QR" : "QR code"
                                onClicked: inviteCard.showingQr = !inviteCard.showingQr
                            }
                            AppButton {
                                text: "Cancel"
                                Accessible.name: "Cancel invite"
                                onClicked: root.api.cancelInvitation(inviteCard.modelData.id)
                            }
                        }
                    }
                }
            }
            AppButton {
                objectName: "createInvitation"
                text: "New invite"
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
