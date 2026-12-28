// Copyright (c) 2026 Greg
import QtQuick

// Полоса перемотки с квадратным бегунком. Пока указатель зажат, показывается
// перетаскиваемая позиция, а применение происходит один раз при отпускании,
// чтобы не засыпать mpv запросами перемотки.
Item {
    id: root

    property real value: 0
    property bool barEnabled: true
    property bool dragging: false
    property real dragValue: 0
    signal moved(real fraction)

    readonly property real shownValue: Math.max(0, Math.min(1, dragging ? dragValue : value))
    implicitWidth: 140
    implicitHeight: 24
    opacity: barEnabled ? 1 : 0.35

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: 2
        color: theme.colors.selection
    }

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width * root.shownValue
        height: 2
        color: theme.accent
        visible: root.barEnabled
    }

    Rectangle {
        visible: root.barEnabled
        anchors.verticalCenter: parent.verticalCenter
        x: Math.max(0, Math.min(root.width - width, root.width * root.shownValue - width / 2))
        width: dragArea.containsMouse || root.dragging ? 10 : 8
        height: dragArea.containsMouse || root.dragging ? 20 : 16
        color: theme.accent
    }

    MouseArea {
        id: dragArea
        anchors.fill: parent
        anchors.topMargin: 2
        anchors.bottomMargin: 2
        enabled: root.barEnabled
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.PointingHandCursor

        function fractionAt(px) {
            return root.width > 0 ? Math.max(0, Math.min(1, px / root.width)) : 0;
        }

        onPressed: function(mouse) {
            root.dragging = true;
            root.dragValue = fractionAt(mouse.x);
        }
        onPositionChanged: function(mouse) {
            if (root.dragging)
                root.dragValue = fractionAt(mouse.x);
        }
        onReleased: function(mouse) {
            if (!root.dragging)
                return;
            const fraction = fractionAt(mouse.x);
            root.dragValue = fraction;
            root.dragging = false;
            root.moved(fraction);
        }
        onCanceled: root.dragging = false
    }
}
