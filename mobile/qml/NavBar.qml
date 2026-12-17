import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    property string current: "board"
    signal navigate(string screen)
    height: 60
    color: "#ffffff"

    Rectangle { width: parent.width; height: 1; color: "#d9d4c6" }
    Row {
        anchors.fill: parent
        Repeater {
            model: [
                { screen: "board", label: "Board" },
                { screen: "sent", label: "Sent" },
                { screen: "compose", label: "Compose" },
                { screen: "friends", label: "Friends" },
                { screen: "account", label: "Account" }
            ]
            AbstractButton {
                id: tab
                required property var modelData
                readonly property bool active: root.current === modelData.screen
                objectName: "nav-" + modelData.screen
                width: root.width / 5
                height: root.height
                text: modelData.label
                Accessible.role: Accessible.PageTab
                Accessible.name: text
                Accessible.selected: active
                onClicked: root.navigate(modelData.screen)
                contentItem: Text {
                    text: tab.text
                    color: tab.active ? "#233c37" : "#516962"
                    font { pixelSize: 13; bold: tab.active }
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Item {
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 36; height: 4; radius: 2
                        color: "#ff805e"
                        visible: tab.active || tab.visualFocus
                    }
                }
            }
        }
    }
}
