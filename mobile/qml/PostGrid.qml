import QtQuick
import QtQuick.Controls.Basic

Item {
    id: root
    required property QtObject board
    required property string heading
    required property string subheading
    required property string emptyText
    property alias gridName: grid.objectName
    property alias actions: actionRow.data

    Text {
        id: title
        x: 20; y: 24
        width: actionRow.x - x - 8
        text: root.heading
        color: "#233c37"
        font { pixelSize: 32; bold: true }
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 20
    }
    Text {
        id: subtitle
        anchors { left: title.left; top: title.bottom; topMargin: 2 }
        text: root.subheading
        color: "#516962"
        font { pixelSize: 11; letterSpacing: 1 }
    }
    Row {
        id: actionRow
        anchors { right: parent.right; rightMargin: 20; verticalCenter: title.verticalCenter }
        spacing: 8
    }

    Rectangle {
        id: errorBanner
        anchors { left: parent.left; right: parent.right; top: subtitle.bottom; leftMargin: 20; rightMargin: 20; topMargin: 10 }
        height: Math.max(errorText.implicitHeight, retry.height) + 16
        visible: root.board.errorMessage.length > 0
        radius: 12
        color: "#fbe6e0"
        Text {
            id: errorText
            anchors { left: parent.left; right: retry.left; verticalCenter: parent.verticalCenter; margins: 12 }
            text: root.board.errorMessage
            color: "#8f2f2f"
            wrapMode: Text.Wrap
        }
        AppButton {
            id: retry
            anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 8 }
            text: "Retry"
            Accessible.name: "Retry loading posts"
            onClicked: root.board.refresh()
        }
    }

    GridView {
        id: grid
        anchors {
            left: parent.left; right: parent.right
            top: errorBanner.visible ? errorBanner.bottom : subtitle.bottom
            bottom: footer.visible ? footer.top : parent.bottom
            leftMargin: 14; rightMargin: 14; topMargin: 12
        }
        clip: true
        cellWidth: width / Math.max(1, Math.floor(width / 145))
        cellHeight: cellWidth * 1.15
        model: root.board.grid
        onContentYChanged: {
            if (contentY > originY && contentY + height > originY + contentHeight - 240)
                root.board.loadMore()
        }
        // Pull to refresh.
        onDragEnded: {
            if (contentY < originY - 60)
                root.board.refresh()
        }
        delegate: Item {
            id: cell
            required property int index
            required property var post
            readonly property string picture: post.preview || post.gif || ""
            readonly property bool hasMedia: picture !== "" || !!(post.media && post.media.kind)
            readonly property bool isGif: !!post.gif || !!(post.media && post.media.kind === "gif")
            readonly property color ink: index % 4 === 0 ? "white" : "#233c37"
            width: grid.cellWidth
            height: grid.cellHeight

            Button {
                id: card
                anchors { fill: parent; margins: 6 }
                padding: 14
                Accessible.name: (cell.post.title || "Post") + ", " + (cell.post.time || "") + ", "
                    + (cell.post.note || (cell.isGif ? "Animated GIF" : "Picture"))
                onClicked: root.board.selected = cell.index
                background: Rectangle {
                    radius: 18
                    color: ["#233c37", "#ffdbb6", "#d9e4c6", "#e1dbf3"][Math.max(0, cell.index) % 4]
                    border.width: card.visualFocus ? 3 : 0
                    border.color: "#ff805e"
                    opacity: card.down ? 0.75 : 1
                }
                contentItem: Item {
                    Text {
                        id: from
                        width: parent.width
                        text: cell.post.title || ""
                        textFormat: Text.PlainText
                        color: cell.ink
                        font { pixelSize: 13; bold: true }
                        elide: Text.ElideRight
                    }
                    Text {
                        id: when
                        anchors.top: from.bottom
                        width: parent.width
                        text: cell.post.time || ""
                        color: cell.ink
                        opacity: 0.85
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    Image {
                        anchors {
                            left: parent.left; right: parent.right
                            top: when.bottom; bottom: caption.top
                            topMargin: 6; bottomMargin: 6
                        }
                        fillMode: Image.PreserveAspectFit
                        source: cell.picture
                        visible: cell.picture !== ""
                        smooth: !!cell.post.preview
                    }
                    Text {
                        id: caption
                        anchors.bottom: parent.bottom
                        width: parent.width
                        color: cell.ink
                        text: cell.post.note || (cell.isGif ? "Play GIF" : cell.hasMedia ? "Photo" : "")
                        textFormat: Text.PlainText
                        font { pixelSize: cell.hasMedia ? 14 : 17; bold: true }
                        wrapMode: Text.Wrap
                        maximumLineCount: cell.hasMedia ? 2 : 4
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }

    Text {
        anchors.centerIn: grid
        width: parent.width - 48
        visible: root.board.count === 0 && !root.board.loading && root.board.errorMessage.length === 0
        text: root.emptyText
        color: "#516962"
        font.pixelSize: 15
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
    }

    Item {
        id: footer
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 56
        visible: root.board.hasMore || (root.board.loading && root.board.count === 0)
        AppButton {
            anchors.centerIn: parent
            text: root.board.loading ? "Loading..." : "Load more"
            enabled: !root.board.loading
            onClicked: root.board.loadMore()
        }
    }
}
