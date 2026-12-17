import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    required property QtObject board
    readonly property var post: board.current
    readonly property string postId: post.id || ""
    signal retractRequested()
    // Not tied to the picture itself: two posts can carry identical files.
    onPostIdChanged: {
        stillImage.resetZoom()
        animation.userPaused = false
    }
    color: "#233c37"
    focus: visible
    Keys.onEscapePressed: board.selected = -1
    Keys.onLeftPressed: board.previousPost()
    Keys.onRightPressed: board.nextPost()

    // Keep clicks from reaching the screen underneath.
    MouseArea { anchors.fill: parent }

    // The content area only scrolls vertically, so sideways drags change the post.
    DragHandler {
        target: null
        enabled: root.visible && stillImage.scale <= 1
        yAxis.enabled: false
        grabPermissions: PointerHandler.CanTakeOverFromAnything
        property real distance: 0
        onActiveTranslationChanged: if (active) distance = activeTranslation.x
        onActiveChanged: {
            if (active)
                distance = 0
            else if (distance < -60)
                root.board.nextPost()
            else if (distance > 60)
                root.board.previousPost()
        }
    }

    AppButton {
        id: back
        objectName: "back"
        x: 18; y: 24
        onDark: true
        text: "Back"
        Accessible.name: root.board.sentFeed ? "Back to sent posts" : "Back to board"
        onClicked: root.board.selected = -1
    }
    AppButton {
        objectName: "postAction"
        anchors { right: parent.right; rightMargin: 18; top: back.top }
        visible: root.board.signedIn
        onDark: true
        danger: root.board.sentFeed
        text: root.board.sentFeed ? "Retract" : "Hide"
        Accessible.name: root.board.sentFeed ? "Retract this post for both of you" : "Hide this post from my board"
        onClicked: {
            if (root.board.sentFeed)
                root.retractRequested()
            else
                root.board.hideSelected()
        }
    }

    Flickable {
        anchors {
            left: parent.left; right: parent.right
            top: back.bottom; bottom: errorText.top
            leftMargin: 20; rightMargin: 20; topMargin: 16; bottomMargin: 8
        }
        contentWidth: width
        contentHeight: detailColumn.height
        clip: true
        interactive: contentHeight > height && stillImage.scale <= 1
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: detailColumn
            width: parent.width
            spacing: 20
            Text {
                width: parent.width
                text: (root.post.title || "") + "  ·  " + (root.post.time || "")
                textFormat: Text.PlainText
                color: "#d9e4c6"
                font.pixelSize: 14
                wrapMode: Text.Wrap
            }
            Text {
                objectName: "expiry"
                width: parent.width
                visible: !!root.post.expires
                text: "Disappears " + (root.post.expires || "")
                color: "#d9e4c6"
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                visible: text.length > 0
                text: root.post.note || ""
                textFormat: Text.PlainText
                color: "white"
                font.pixelSize: 24
                wrapMode: Text.Wrap
            }
            AnimatedImage {
                id: animation
                objectName: "gif"
                property bool userPaused: false
                visible: root.visible && !!root.post.gif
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
                text: "This GIF can't be played."
                color: "white"
            }
            Item {
                id: stillFrame
                visible: root.visible && !root.post.gif && !!root.post.image
                width: parent.width
                height: width * 0.9
                clip: true

                Image {
                    id: stillImage
                    objectName: "still"
                    width: parent.width
                    height: parent.height
                    fillMode: Image.PreserveAspectFit
                    source: stillFrame.visible ? root.post.image : ""
                    Accessible.name: "Attached picture"
                    function toggleZoom() {
                        if (scale > 1)
                            resetZoom()
                        else
                            scale = 2.5
                    }
                    function resetZoom() {
                        scale = 1
                        x = 0
                        y = 0
                    }

                    TapHandler { onDoubleTapped: stillImage.toggleZoom() }
                    DragHandler {
                        enabled: stillImage.scale > 1
                        xAxis.minimum: -stillImage.width * (stillImage.scale - 1) / 2
                        xAxis.maximum: stillImage.width * (stillImage.scale - 1) / 2
                        yAxis.minimum: -stillImage.height * (stillImage.scale - 1) / 2
                        yAxis.maximum: stillImage.height * (stillImage.scale - 1) / 2
                    }
                }
                PinchHandler {
                    target: stillImage
                    minimumScale: 1
                    maximumScale: 4
                    rotationAxis.enabled: false
                    onActiveChanged: {
                        if (!active && stillImage.scale <= 1)
                            stillImage.resetZoom()
                    }
                }
            }
            Text {
                visible: !!(root.post.media && root.post.media.kind) && !root.post.gif && !root.post.image
                text: "Loading picture..."
                color: "#d9e4c6"
            }
            AppButton {
                objectName: "zoom"
                visible: stillFrame.visible && stillImage.status === Image.Ready
                onDark: true
                text: stillImage.scale > 1 ? "Zoom out" : "Zoom in"
                onClicked: stillImage.toggleZoom()
            }
            AppButton {
                objectName: "playback"
                visible: animation.visible && animation.status === Image.Ready
                onDark: true
                text: animation.userPaused ? "Resume" : "Pause"
                onClicked: animation.userPaused = !animation.userPaused
            }
        }
    }

    Text {
        id: errorText
        anchors {
            left: parent.left; right: parent.right; bottom: steps.top
            leftMargin: 20; rightMargin: 20; bottomMargin: 10
        }
        height: visible ? implicitHeight : 0
        visible: text.length > 0
        text: root.board.api.lastError
        color: "#ffb3a7"
        wrapMode: Text.Wrap
    }
    Row {
        id: steps
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 18 }
        height: 44
        spacing: 10
        AppButton {
            objectName: "previous"
            onDark: true
            enabled: root.board.canGoPrevious
            text: "Previous"
            Accessible.name: "Previous post"
            onClicked: root.board.previousPost()
        }
        AppButton {
            objectName: "next"
            onDark: true
            enabled: root.board.canGoNext
            text: "Next"
            Accessible.name: "Next post"
            onClicked: root.board.nextPost()
        }
    }
}
