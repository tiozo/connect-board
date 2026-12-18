import QtQuick
import QtQuick.Controls.Basic

Item {
    id: root
    required property QtObject api
    required property QtObject confirm
    property string defaultServer: ""
    property string notice: ""
    // A device that joined one server can still join another with a code from there.
    property bool usingCode: false
    readonly property bool joining: !api.joined || usingCode
    // A pasted link names its server. Only a plain code needs the address typed in.
    readonly property var invite: api.readInvite(codeField.text)
    readonly property string server: joining && invite.server !== "" ? invite.server : serverField.text.trim()
    signal closeRequested()

    function submit() {
        notice = ""
        if (joining)
            api.join(server, invite.code, nicknameField.text)
        else
            api.signIn(server)
    }

    Connections {
        target: root.api
        function onAccountDeleted() { root.notice = "Your account was deleted." }
        function onAccountChanged() {
            if (!root.api.signedIn)
                return
            root.notice = ""
            root.usingCode = false
            codeField.clear()
            nicknameField.clear()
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
                text: root.api.signedIn ? "Account" : root.joining ? "Join" : "Welcome back"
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
                Text { visible: root.joining; text: "Invite link or code"; color: "#516962" }
                AppField {
                    id: codeField
                    objectName: "joinCode"
                    visible: root.joining
                    width: parent.width
                    placeholderText: "Paste what your friend sent you"
                    inputMethodHints: Qt.ImhNoPredictiveText
                    Accessible.name: "Invite link or code"
                }
                Text { visible: serverField.visible; text: "Server"; color: "#516962" }
                AppField {
                    id: serverField
                    objectName: "server"
                    visible: !root.joining || (root.invite.code !== "" && root.invite.server === "")
                    width: parent.width
                    text: root.api.baseUrl !== "" ? root.api.baseUrl : root.defaultServer
                    inputMethodHints: Qt.ImhUrlCharactersOnly
                    Accessible.name: "Server address"
                }
                Text { visible: root.joining; text: "Nickname"; color: "#516962" }
                AppField {
                    id: nicknameField
                    objectName: "nickname"
                    visible: root.joining
                    width: parent.width
                    maximumLength: 40
                    Accessible.name: "Nickname"
                    onAccepted: if (connect.enabled) root.submit()
                }
                Text {
                    width: parent.width
                    text: root.joining
                        ? "Your friends see this nickname. This device becomes your login: there is no password, and if you lose it you join again with a new code."
                        : "This device is your login, so there is nothing else to enter."
                    color: "#516962"
                    wrapMode: Text.Wrap
                }
                Row {
                    spacing: 10
                    AppButton {
                        id: connect
                        objectName: "connect"
                        primary: true
                        enabled: !root.api.connecting && root.server !== ""
                            && (!root.joining || (root.invite.code !== "" && nicknameField.text.trim() !== ""))
                        text: root.api.connecting ? "Connecting…" : root.joining ? "Join" : "Sign in"
                        onClicked: root.submit()
                    }
                    AppButton {
                        objectName: "accountBack"
                        text: "Back"
                        Accessible.name: "Back to board"
                        onClicked: root.closeRequested()
                    }
                }
                AppButton {
                    objectName: "useCode"
                    visible: root.api.joined && !root.api.connecting
                    text: root.usingCode ? "Sign in with this device" : "Use another invite"
                    onClicked: root.usingCode = !root.usingCode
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
                    text: "Deleting your account removes every post you sent or received, for both people. Your nickname and this device's login are erased too."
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
