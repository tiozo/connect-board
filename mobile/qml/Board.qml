import QtQuick
import QtQuick.Controls.Basic

ApplicationWindow {
    id: root
    required property QtObject board
    required property QtObject sentBoard
    property string defaultServer: ""
    readonly property QtObject api: board.api
    readonly property QtObject feed: screen === "sent" ? sentBoard : board
    readonly property bool viewing: feed.selected >= 0
    property string screen: "board"
    visible: true
    width: 390
    height: 780
    minimumWidth: 320
    minimumHeight: 480
    color: "#f8f5ec"
    title: "Connect Board"

    function go(target) {
        api.clearError()
        feed.selected = -1
        if (target === "friends") {
            api.loadFriends()
            api.loadInvitations()
            api.loadBlocks()
        } else if (target === "compose") {
            api.loadFriends()
        }
        screen = target
    }

    // A device that joined before signs in by itself, so it starts there and not on the samples.
    Component.onCompleted: if (api.joined) screen = "account"

    // The Android back button arrives as a close request.
    onClosing: close => {
        if (viewing) {
            close.accepted = false
            feed.selected = -1
        } else if (screen !== "board") {
            close.accepted = false
            go("board")
        }
    }
    onViewingChanged: if (viewing) api.clearError()

    Connections {
        target: root.board
        function onSignedInChanged() {
            confirmDialog.close()
            root.screen = root.board.signedIn ? "board" : "account"
        }
    }
    Connections {
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive && !root.viewing)
                root.feed.refresh()
        }
    }

    Item {
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: nav.visible ? nav.top : parent.bottom }

        PostGrid {
            anchors.fill: parent
            visible: root.screen === "board" && !root.viewing
            gridName: "grid"
            board: root.board
            heading: "My board"
            subheading: root.board.signedIn ? "POSTS FROM FRIENDS" : "SAMPLE POSTS"
            emptyText: root.board.signedIn
                ? "No posts yet. Add a friend, or send the first note yourself."
                : "Join to see posts from your friends."
            actions: [
                AppButton {
                    objectName: "refreshBoard"
                    visible: root.board.signedIn
                    enabled: !root.board.loading
                    text: "Refresh"
                    onClicked: root.board.refresh()
                },
                AppButton {
                    objectName: "accountButton"
                    visible: !root.board.signedIn
                    primary: true
                    text: root.api.joined ? "Sign in" : "Join"
                    onClicked: root.go("account")
                }
            ]
        }
        PostGrid {
            anchors.fill: parent
            visible: root.screen === "sent" && !root.viewing
            gridName: "sentGrid"
            board: root.sentBoard
            heading: "Sent"
            subheading: "POSTS YOU SENT"
            emptyText: "Posts you send appear here."
            actions: AppButton {
                objectName: "refreshSent"
                enabled: !root.sentBoard.loading
                text: "Refresh"
                onClicked: root.sentBoard.refresh()
            }
        }
        Compose {
            objectName: "composeScreen"
            anchors.fill: parent
            visible: root.screen === "compose"
            api: root.api
            onOpenFriendsRequested: root.go("friends")
        }
        Friends {
            anchors.fill: parent
            visible: root.screen === "friends"
            api: root.api
            confirm: confirmDialog
        }
        Account {
            anchors.fill: parent
            visible: root.screen === "account"
            api: root.api
            confirm: confirmDialog
            defaultServer: root.defaultServer
            onCloseRequested: root.go("board")
        }
    }

    NavBar {
        id: nav
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: root.board.signedIn && !root.viewing
        current: root.screen
        onNavigate: screen => root.go(screen)
    }

    Viewer {
        objectName: "viewer"
        anchors.fill: parent
        visible: root.viewing
        board: root.feed
        onRetractRequested: confirmDialog.ask(
            "Retract this post?",
            "It disappears for both of you and can't be restored.",
            "Retract",
            () => root.sentBoard.retractSelected())
    }

    ConfirmDialog { id: confirmDialog }
}
