import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    required property QtObject api
    signal closeRequested()
    signal openFriendsRequested()
    signal openComposeRequested()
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
                    objectName: "accountBack"
                    text: "Back"
                    Accessible.name: "Back to board"
                    onClicked: root.closeRequested()
                }
                Text {
                    text: "Account"
                    color: "#233c37"
                    font { pixelSize: 28; bold: true }
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Text {
                text: "Server and access token"
                color: "#516962"
                font { pixelSize: 12; letterSpacing: 1 }
            }
            TextField {
                id: serverField
                width: parent.width
                text: root.api.baseUrl.length > 0 ? root.api.baseUrl : "http://127.0.0.1:8080"
                placeholderText: "https://api.example"
                Accessible.name: "Server URL"
            }
            TextField {
                id: tokenField
                width: parent.width
                echoMode: TextInput.Password
                placeholderText: "OIDC access token"
                Accessible.name: "Access token"
            }
            Row {
                spacing: 10
                Button {
                    objectName: "signIn"
                    text: root.api.signedIn ? "Reconnect" : "Sign in"
                    Accessible.name: text
                    onClicked: root.api.signIn(serverField.text, tokenField.text)
                }
                Button {
                    objectName: "signOut"
                    visible: root.api.signedIn
                    text: "Sign out"
                    Accessible.name: "Sign out and clear local data"
                    onClicked: root.api.signOut()
                }
            }
            Text {
                width: parent.width
                visible: root.api.signedIn
                text: root.api.displayName + "  ·  " + root.api.email
                color: "#233c37"
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                visible: root.api.lastError.length > 0
                text: root.api.lastError
                color: "#8f2f2f"
                wrapMode: Text.Wrap
            }

            Row {
                visible: root.api.signedIn
                spacing: 10
                Button {
                    objectName: "accountFriends"
                    text: "Friends"
                    Accessible.name: "Open friends"
                    onClicked: root.openFriendsRequested()
                }
                Button {
                    objectName: "accountCompose"
                    text: "Compose"
                    Accessible.name: "Open compose"
                    onClicked: root.openComposeRequested()
                }
            }

            Rectangle {
                visible: root.api.signedIn
                width: parent.width
                height: 1
                color: "#d9d4c6"
            }

            Text {
                visible: root.api.signedIn
                text: "Invite codes"
                color: "#516962"
                font { pixelSize: 12; letterSpacing: 1 }
            }
            Button {
                objectName: "createInvitation"
                visible: root.api.signedIn
                text: "Create invite code"
                Accessible.name: "Create invite code"
                onClicked: root.api.createInvitation()
            }
            Repeater {
                model: root.api.invitations
                Row {
                    width: parent.width
                    spacing: 8
                    Text {
                        width: parent.width - cancelButton.width - 8
                        text: modelData.code + "  ·  expires " + modelData.expiresAt
                        color: "#233c37"
                        elide: Text.ElideRight
                    }
                    Button {
                        id: cancelButton
                        text: "Cancel"
                        Accessible.name: "Cancel invitation code"
                        onClicked: root.api.cancelInvitation(modelData.id)
                    }
                }
            }

            Text {
                visible: root.api.signedIn
                text: "Have a code?"
                color: "#516962"
                font { pixelSize: 12; letterSpacing: 1 }
            }
            TextField {
                id: inviteCodeField
                visible: root.api.signedIn
                width: parent.width
                placeholderText: "Invite code"
                Accessible.name: "Invite code"
            }
            Row {
                visible: root.api.signedIn
                spacing: 10
                Button {
                    objectName: "previewInvitation"
                    text: "Preview"
                    Accessible.name: "Preview invitation"
                    onClicked: root.api.previewInvitation(inviteCodeField.text.trim())
                }
                Button {
                    objectName: "acceptInvitation"
                    text: "Accept"
                    Accessible.name: "Accept invitation"
                    onClicked: root.api.acceptInvitation(inviteCodeField.text.trim())
                }
            }
            Text {
                id: invitationMessage
                width: parent.width
                color: "#233c37"
                wrapMode: Text.Wrap
            }
        }
    }

    Connections {
        target: root.api
        function onInvitationPreviewed(ok, inviterName, expiresAt, code) {
            if (ok)
                invitationMessage.text = "Invite from " + inviterName + ", expires " + expiresAt
            else
                invitationMessage.text = "That invitation is not available."
        }
        function onInvitationAccepted(friendName) {
            invitationMessage.text = "Now friends with " + friendName
            inviteCodeField.text = ""
        }
        function onInvitationCreated(code) {
            invitationMessage.text = "Created code " + code
        }
    }
}
