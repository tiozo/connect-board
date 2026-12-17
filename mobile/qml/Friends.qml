import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    required property QtObject api
    signal closeRequested()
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
                    objectName: "friendsBack"
                    text: "Back"
                    Accessible.name: "Back to board"
                    onClicked: root.closeRequested()
                }
                Text {
                    text: "Friends"
                    color: "#233c37"
                    font { pixelSize: 28; bold: true }
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
            Row {
                spacing: 10
                Button {
                    objectName: "refreshFriends"
                    text: "Refresh"
                    Accessible.name: "Refresh friends"
                    onClicked: root.api.loadFriends()
                }
                Button {
                    objectName: "friendsCompose"
                    text: "Compose"
                    enabled: root.api.friends.length > 0
                    Accessible.name: "Compose a post"
                    onClicked: root.openComposeRequested()
                }
            }
            Text {
                width: parent.width
                visible: root.api.lastError.length > 0
                text: root.api.lastError
                color: "#8f2f2f"
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                visible: root.api.friends.length === 0
                text: "No friends yet. Share an invite code to connect."
                color: "#516962"
                wrapMode: Text.Wrap
            }
            Repeater {
                model: root.api.friends
                Rectangle {
                    width: parent.width
                    height: friendRow.height + 16
                    radius: 12
                    color: "#ffffff"
                    Row {
                        id: friendRow
                        x: 12; y: 8
                        width: parent.width - 24
                        spacing: 8
                        Text {
                            width: parent.width - removeButton.width - blockButton.width - 16
                            text: modelData.displayName
                            color: "#233c37"
                            font { pixelSize: 18; bold: true }
                            elide: Text.ElideRight
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Button {
                            id: removeButton
                            text: "Remove"
                            Accessible.name: "Remove " + modelData.displayName
                            onClicked: root.api.removeFriend(modelData.accountId)
                        }
                        Button {
                            id: blockButton
                            text: "Block"
                            Accessible.name: "Block " + modelData.displayName
                            onClicked: root.api.blockAccount(modelData.accountId)
                        }
                    }
                }
            }
            Rectangle {
                width: parent.width
                height: 1
                color: "#d9d4c6"
            }
            Button {
                objectName: "friendsCreateInvitation"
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
                        width: parent.width - cancelInviteButton.width - 8
                        text: modelData.code + "  ·  expires " + modelData.expiresAt
                        color: "#233c37"
                        elide: Text.ElideRight
                    }
                    Button {
                        id: cancelInviteButton
                        text: "Cancel"
                        Accessible.name: "Cancel invitation code"
                        onClicked: root.api.cancelInvitation(modelData.id)
                    }
                }
            }
        }
    }
}
