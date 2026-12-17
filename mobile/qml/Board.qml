import QtQuick
import QtQuick.Controls.Basic

ApplicationWindow {
    id: root
    required property QtObject board
    readonly property var post: board.selected >= 0 && board.selected < board.posts.length ? board.posts[board.selected] : null
    property string screen: "board"
    visible: true
    width: 390
    height: 780
    color: "#f8f5ec"
    title: "Connect Board"
    onClosing: close => {
        if (post) {
            close.accepted = false
            board.selected = -1
        }
    }

    Text {
        id: heading
        x: 20; y: 32
        text: "My board"
        color: "#233c37"
        font { pixelSize: 34; bold: true }
    }
    Text {
        x: 22; y: heading.y + heading.height + 4
        text: root.board.signedIn ? "CONNECT BOARD   /   PRIVATE POSTS" : "CONNECT BOARD   /   SAMPLE POSTS"
        color: "#516962"
        font { pixelSize: 11; letterSpacing: 1 }
    }

    Row {
        anchors { top: parent.top; right: parent.right; topMargin: 34; rightMargin: 14 }
        spacing: 6
        Button {
            objectName: "accountButton"
            text: root.board.signedIn ? (root.board.api.displayName || "Account") : "Sign in"
            Accessible.name: text
            onClicked: root.screen = "account"
        }
        Button {
            objectName: "friendsButton"
            text: "Friends"
            visible: root.board.signedIn
            Accessible.name: "Friends"
            onClicked: {
                root.board.api.loadFriends()
                root.screen = "friends"
            }
        }
        Button {
            objectName: "composeButton"
            text: "Compose"
            visible: root.board.signedIn
            Accessible.name: "Compose a post"
            onClicked: {
                root.board.api.loadFriends()
                root.screen = "compose"
            }
        }
    }

    GridView {
        id: grid
        objectName: "grid"
        anchors { fill: parent; topMargin: 118; leftMargin: 14; rightMargin: 14; bottomMargin: 52 }
        clip: true
        visible: !root.post && root.screen === "board"
        cellWidth: width / Math.max(1, Math.floor(width / 145))
        cellHeight: cellWidth * 1.15
        model: root.board.posts
        onContentYChanged: {
            if (contentY + height > contentHeight - 240)
                root.board.loadMore()
        }
        delegate: Item {
            required property int index
            required property var modelData
            width: grid.cellWidth
            height: grid.cellHeight
            Button {
                anchors { fill: parent; margins: 6 }
                padding: 14
                Accessible.name: (modelData.sender || "Post") + ", " + (modelData.time || "") + ", "
                    + (modelData.note || (modelData.media && modelData.media.kind === "gif" ? "Animated GIF" : "Image"))
                Accessible.role: Accessible.Button
                onClicked: root.board.selected = index
                background: Rectangle {
                    radius: 18
                    color: ["#233c37", "#ffdbb6", "#d9e4c6", "#e1dbf3"][index % 4]
                    opacity: parent.down ? 0.75 : 1
                }
                contentItem: Item {
                    readonly property color ink: index % 4 === 0 ? "white" : "#233c37"
                    Text {
                        width: parent.width
                        text: (modelData.sender || "") + "   " + (modelData.time || "")
                        color: parent.ink
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Image {
                        anchors.centerIn: parent
                        width: parent.width * 0.75
                        height: Math.min(parent.height * 0.45, width)
                        fillMode: Image.PreserveAspectFit
                        source: modelData.preview || modelData.gif || ""
                        visible: source !== ""
                        smooth: false
                    }
                    Text {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        color: parent.ink
                        text: modelData.note || (modelData.media ? (modelData.media.kind === "gif" ? "Play GIF" : "Photo") : "")
                        font { pixelSize: 17; bold: true }
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }

    Button {
        objectName: "loadMore"
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 10 }
        visible: !root.post && root.screen === "board" && root.board.hasMore
        text: root.board.loading ? "Loading..." : "Load more"
        enabled: !root.board.loading
        Accessible.name: text
        onClicked: root.board.loadMore()
    }

    Column {
        anchors.centerIn: parent
        width: parent.width - 48
        spacing: 8
        visible: root.screen === "board" && !root.post && root.board.posts.length === 0 && !root.board.loading
        Text {
            width: parent.width
            text: root.board.signedIn ? "No posts yet. Add a friend and send a note or photo." : "Sign in to see your posts."
            color: "#516962"
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
    }
    Column {
        anchors.centerIn: parent
        width: parent.width - 48
        spacing: 8
        visible: root.screen === "board" && !root.post && root.board.errorMessage.length > 0
        Text {
            width: parent.width
            text: root.board.errorMessage
            color: "#8f2f2f"
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        Button {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Retry"
            Accessible.name: "Retry loading posts"
            onClicked: root.board.refresh()
        }
    }
    Text {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 18 }
        visible: root.screen === "board" && !root.post && root.board.loading
        text: "Loading..."
        color: "#516962"
    }

    Rectangle {
        id: viewer
        anchors.fill: parent
        visible: !!root.post
        color: "#233c37"
        focus: visible
        Keys.onEscapePressed: root.board.selected = -1
        Keys.onLeftPressed: root.board.previousPost()
        Keys.onRightPressed: root.board.nextPost()

        MouseArea {
            anchors.fill: parent
            z: 0
            property real pressX: 0
            onPressed: mouse => pressX = mouse.x
            onReleased: mouse => {
                const dx = mouse.x - pressX
                if (dx < -60) {
                    root.board.nextPost()
                } else if (dx > 60) {
                    root.board.previousPost()
                }
            }
        }

        Button {
            objectName: "back"
            x: 18; y: 28
            z: 2
            text: "Back to board"
            Accessible.name: "Back to board"
            onClicked: root.board.selected = -1
        }

        Flickable {
            anchors { fill: parent; topMargin: 84; bottomMargin: 72; leftMargin: 20; rightMargin: 20 }
            z: 1
            contentWidth: width
            contentHeight: detailColumn.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: detailColumn
                width: parent.width
                spacing: 20
                Text {
                    width: parent.width
                    text: root.post ? (root.post.sender || "") + "   " + (root.post.time || "") : ""
                    color: "#d9e4c6"
                }
                Text {
                    width: parent.width
                    text: root.post ? (root.post.note || "") : ""
                    color: "white"
                    font.pixelSize: 26
                    wrapMode: Text.Wrap
                }
                AnimatedImage {
                    id: animation
                    objectName: "gif"
                    property bool userPaused: false
                    visible: !!root.post && !!root.post.gif
                    source: visible ? root.post.gif : ""
                    width: parent.width
                    height: Math.min(width, 360)
                    fillMode: Image.PreserveAspectFit
                    smooth: false
                    playing: visible
                    paused: userPaused || Qt.application.state !== Qt.ApplicationActive
                    onSourceChanged: userPaused = false
                    Accessible.name: "Animated image"
                }
                Text {
                    visible: animation.status === Image.Error
                    text: "GIF playback unavailable"
                    color: "white"
                }
                Item {
                    visible: !!root.post && !root.post.gif && !!root.post.image
                    width: parent.width
                    height: width * 0.75

                    Image {
                        id: stillImage
                        objectName: "still"
                        anchors.fill: parent
                        property real zoom: 1.0
                        fillMode: Image.PreserveAspectFit
                        source: visible ? root.post.image : ""
                        scale: zoom
                        smooth: true
                        Accessible.name: "Attached image"
                        onSourceChanged: zoom = 1.0
                    }
                    PinchArea {
                        anchors.fill: parent
                        pinch.target: stillImage
                        pinch.minimumScale: 1.0
                        pinch.maximumScale: 4.0
                        pinch.dragAxis: Pinch.XAndYAxis
                    }
                }
                Text {
                    visible: !!root.post && !!root.post.media && !root.post.gif && !root.post.image
                    text: "Loading media..."
                    color: "#d9e4c6"
                }
                Button {
                    objectName: "playback"
                    visible: animation.status === Image.Ready
                    text: animation.userPaused ? "Resume" : "Pause"
                    Accessible.name: text
                    onClicked: animation.userPaused = !animation.userPaused
                }
            }
        }

        Row {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 18 }
            z: 2
            spacing: 10
            Button {
                objectName: "previous"
                visible: root.board.canGoPrevious
                text: "Previous"
                Accessible.name: "Previous post"
                onClicked: root.board.previousPost()
            }
            Button {
                objectName: "next"
                visible: root.board.canGoNext
                text: "Next"
                Accessible.name: "Next post"
                onClicked: root.board.nextPost()
            }
            Button {
                objectName: "hide"
                visible: root.board.signedIn
                text: "Hide"
                Accessible.name: "Hide post from my board"
                onClicked: root.board.hideSelected()
            }
            Button {
                objectName: "retract"
                visible: root.board.signedIn
                text: "Retract"
                Accessible.name: "Retract sent post"
                onClicked: root.board.retractSelected()
            }
        }
    }

    Account {
        anchors.fill: parent
        visible: root.screen === "account"
        z: 5
        api: root.board.api
        onCloseRequested: root.screen = "board"
        onOpenFriendsRequested: {
            root.board.api.loadFriends()
            root.screen = "friends"
        }
        onOpenComposeRequested: {
            root.board.api.loadFriends()
            root.screen = "compose"
        }
    }
    Friends {
        anchors.fill: parent
        visible: root.screen === "friends"
        z: 5
        api: root.board.api
        onCloseRequested: root.screen = "board"
        onOpenComposeRequested: root.screen = "compose"
    }
    Compose {
        anchors.fill: parent
        visible: root.screen === "compose"
        z: 5
        api: root.board.api
        onCloseRequested: root.screen = "board"
    }
}
