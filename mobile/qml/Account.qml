import QtQuick
import QtQuick.Controls.Basic

Item {
    id: root
    required property QtObject api
    required property QtObject confirm
    property string notice: ""
    signal closeRequested()

    function submit() {
        notice = ""
        api.signIn(serverField.text, tokenField.text)
        tokenField.clear()
    }

    Connections {
        target: root.api
        function onAccountDeleted() { root.notice = "Your account was deleted." }
        function onAccountChanged() {
            if (root.api.signedIn)
                root.notice = ""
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
            spacing: 14

            Text {
                text: root.api.signedIn ? "Account" : "Sign in"
                color: "#233c37"
                font { pixelSize: 32; bold: true }
            }
            Text {
                objectName: "accountNotice"
                width: parent.width
                visible: text !== ""
                text: root.notice
                color: "#233c37"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
            Text {
                objectName: "accountError"
                width: parent.width
                visible: text !== ""
                text: root.api.lastError
                color: "#8f2f2f"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }

            Column {
                width: parent.width
                spacing: 12
                visible: !root.api.signedIn
                Text { text: "Server"; color: "#516962" }
                AppField {
                    id: serverField
                    objectName: "server"
                    width: parent.width
                    text: root.api.baseUrl.length > 0 ? root.api.baseUrl : "http://127.0.0.1:8080"
                    inputMethodHints: Qt.ImhUrlCharactersOnly
                    Accessible.name: "Server address"
                }
                Text { text: "Access token"; color: "#516962" }
                AppField {
                    id: tokenField
                    objectName: "token"
                    width: parent.width
                    echoMode: TextInput.Password
                    Accessible.name: "Access token"
                    onAccepted: root.submit()
                }
                Row {
                    spacing: 10
                    AppButton {
                        objectName: "signIn"
                        primary: true
                        enabled: tokenField.text.trim() !== ""
                        text: "Sign in"
                        onClicked: root.submit()
                    }
                    AppButton {
                        objectName: "accountBack"
                        text: "Back"
                        Accessible.name: "Back to board"
                        onClicked: root.closeRequested()
                    }
                }
            }

            Column {
                width: parent.width
                spacing: 14
                visible: root.api.signedIn
                Rectangle {
                    width: parent.width
                    height: profile.height + 28
                    radius: 12
                    color: "#ffffff"
                    Column {
                        id: profile
                        x: 14; y: 14
                        width: parent.width - 28
                        spacing: 4
                        Text {
                            width: parent.width
                            text: root.api.displayName
                            textFormat: Text.PlainText
                            color: "#233c37"
                            font { pixelSize: 20; bold: true }
                            elide: Text.ElideRight
                        }
                        Text {
                            width: parent.width
                            text: root.api.email
                            textFormat: Text.PlainText
                            color: "#516962"
                            elide: Text.ElideRight
                        }
                    }
                }
                AppButton {
                    objectName: "signOut"
                    text: "Sign out"
                    Accessible.name: "Sign out and clear data on this device"
                    onClicked: root.api.signOut()
                }
                Rectangle { width: parent.width; height: 1; color: "#d9d4c6" }
                Text {
                    width: parent.width
                    text: "Deleting your account removes every post you sent or received, for both people."
                    color: "#516962"
                    wrapMode: Text.Wrap
                }
                AppButton {
                    objectName: "deleteAccount"
                    danger: true
                    text: "Delete account"
                    onClicked: root.confirm.ask(
                        "Delete your account?",
                        "All your posts and friendships are removed right away. This can't be undone.",
                        "Delete account",
                        () => root.api.deleteAccount())
                }
            }
        }
    }
}
