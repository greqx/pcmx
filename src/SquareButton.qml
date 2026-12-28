// Copyright (c) 2026 Greg
import QtQuick
import QtQuick.Controls

// Плоская квадратная кнопка с иконкой: без скруглений, без ripple, с
// заливкой при наведении и необязательной рамкой акцента для включённого
// состояния. Подсказка тоже квадратная; стандартная принесла бы свои
// скругления.
Rectangle {
    id: root

    property string icon: ""
    property string tooltip: ""
    property color iconColor: theme.foreground
    property color hoverColor: theme.colors.lighter_background
    property bool active: false
    property bool toggled: false
    property real iconSize: 18
    property int buttonSize: 36
    signal clicked()

    implicitWidth: buttonSize
    implicitHeight: buttonSize
    width: buttonSize
    height: buttonSize
    opacity: enabled ? 1 : 0.3
    color: !enabled ? "transparent"
         : active ? theme.accent
         : mouse.pressed ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.14)
         : hover.hovered ? hoverColor
         : "transparent"
    border.width: toggled ? 1 : 0
    border.color: theme.accent

    Icon {
        anchors.centerIn: parent
        name: root.icon
        size: root.iconSize
        color: root.active ? theme.accentForeground : root.toggled ? theme.accent : root.iconColor
    }

    HoverHandler {
        id: hover
        onHoveredChanged: {
            if (hovered && root.enabled && root.tooltip.length > 0)
                tipDelay.restart();
            else {
                tipDelay.stop();
                tip.close();
            }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        enabled: root.enabled
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }

    Timer {
        id: tipDelay
        interval: 600
        onTriggered: {
            if (hover.hovered && root.enabled && root.tooltip.length > 0)
                tip.open();
        }
    }

    Popup {
        id: tip
        objectName: "buttonTip"
        x: Math.round((root.width - width) / 2)
        y: root.height + 6
        padding: 8
        focus: false
        modal: false
        dim: false
        closePolicy: Popup.NoAutoClose
        background: Rectangle {
            color: theme.foreground
        }
        contentItem: Text {
            text: root.tooltip
            color: theme.background
            font.pixelSize: 11
        }
    }
}
