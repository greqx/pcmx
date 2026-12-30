// Copyright (c) 2026 Greg
import QtQuick

// Контурные и залитые иконки на сетке 24 единицы, поэтому приложению не нужно
// зависеть от наличия глифа в шрифте рабочего стола или от перекраски SVG.
Canvas {
    id: root

    property string name: "play"
    property color color: theme.foreground
    property real size: 18

    implicitWidth: size
    implicitHeight: size
    width: size
    height: size

    onNameChanged: requestPaint()
    onColorChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d");
        ctx.clearRect(0, 0, width, height);
        if (width <= 0 || height <= 0)
            return;

        const scale = Math.min(width, height) / 24;
        ctx.save();
        ctx.translate((width - 24 * scale) / 2, (height - 24 * scale) / 2);
        ctx.scale(scale, scale);
        ctx.strokeStyle = String(root.color);
        ctx.fillStyle = String(root.color);
        ctx.lineWidth = 2;
        ctx.lineCap = "butt";
        ctx.lineJoin = "miter";

        const line = function(x1, y1, x2, y2) {
            ctx.beginPath();
            ctx.moveTo(x1, y1);
            ctx.lineTo(x2, y2);
            ctx.stroke();
        };
        const polyline = function(points) {
            ctx.beginPath();
            ctx.moveTo(points[0], points[1]);
            for (let i = 2; i < points.length; i += 2)
                ctx.lineTo(points[i], points[i + 1]);
            ctx.stroke();
        };
        const polygon = function(points) {
            ctx.beginPath();
            ctx.moveTo(points[0], points[1]);
            for (let i = 2; i < points.length; i += 2)
                ctx.lineTo(points[i], points[i + 1]);
            ctx.closePath();
            ctx.fill();
        };

        if (name === "play") {
            polygon([8, 5, 19, 12, 8, 19]);
        } else if (name === "pause") {
            ctx.fillRect(6.5, 5, 3.5, 14);
            ctx.fillRect(14, 5, 3.5, 14);
        } else if (name === "next") {
            polygon([5, 5, 15, 12, 5, 19]);
            ctx.fillRect(16.5, 5, 2.5, 14);
        } else if (name === "previous") {
            polygon([19, 5, 9, 12, 19, 19]);
            ctx.fillRect(5, 5, 2.5, 14);
        } else if (name === "repeat") {
            polyline([5, 11, 5, 6, 19, 6]);
            polyline([15.5, 2.5, 19, 6, 15.5, 9.5]);
            polyline([19, 13, 19, 18, 5, 18]);
            polyline([8.5, 14.5, 5, 18, 8.5, 21.5]);
        } else if (name === "plus") {
            line(12, 5, 12, 19);
            line(5, 12, 19, 12);
        } else if (name === "close") {
            line(6, 6, 18, 18);
            line(18, 6, 6, 18);
        } else if (name === "folder" || name === "folderPlus") {
            polyline([3, 19, 3, 6, 10, 6, 12, 9, 21, 9, 21, 19, 3, 19]);
            if (name === "folderPlus") {
                line(12, 11.5, 12, 16.5);
                line(9.5, 14, 14.5, 14);
            }
        } else if (name === "volume") {
            polygon([3, 9, 8, 9, 13, 5, 13, 19, 8, 15, 3, 15]);
            ctx.beginPath();
            ctx.arc(13, 12, 4.5, -0.9, 0.9);
            ctx.stroke();
            ctx.beginPath();
            ctx.arc(13, 12, 8, -0.9, 0.9);
            ctx.stroke();
        } else if (name === "drag") {
            for (let row = 0; row < 3; ++row) {
                for (let col = 0; col < 2; ++col) {
                    ctx.beginPath();
                    ctx.arc(8 + col * 8, 6 + row * 6, 1.4, 0, Math.PI * 2);
                    ctx.fill();
                }
            }
        } else if (name === "music") {
            polygon([10, 15.5, 10, 5, 19, 3, 19, 13.5, 17.5, 13.5, 17.5, 6.5, 11.5, 7.8, 11.5, 15.5]);
            ctx.beginPath();
            ctx.arc(8.5, 17, 2.3, 0, Math.PI * 2);
            ctx.fill();
            ctx.beginPath();
            ctx.arc(16, 15, 2.3, 0, Math.PI * 2);
            ctx.fill();
        } else if (name === "search") {
            ctx.beginPath();
            ctx.arc(10.5, 10.5, 5.5, 0, Math.PI * 2);
            ctx.stroke();
            line(14.5, 14.5, 19, 19);
        }
        ctx.restore();
    }
}
