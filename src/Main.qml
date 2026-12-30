// Copyright (c) 2026 Greg
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1080
    height: 700
    minimumWidth: 820
    minimumHeight: 560
    visible: true
    title: "pcmx"
    color: theme.background

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color lineColor: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
    readonly property color faintFill: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
    readonly property color accentFill: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.13)
    readonly property color hoverFill: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
    readonly property var selectedInfo: backend.selectedPlaylist >= 0 && backend.selectedPlaylist < backend.playlists.length
                                        ? backend.playlists[backend.selectedPlaylist] : null
    readonly property bool hasSelection: selectedInfo !== null
    readonly property bool searchable: hasSelection && !selectedInfo.missing
                                       && (selectedInfo.count > 0 || backend.filter.length > 0)
    readonly property bool isEmptyFolder: hasSelection && !selectedInfo.scanning && !selectedInfo.missing && selectedInfo.count === 0
    readonly property bool showTracks: hasSelection && !selectedInfo.scanning && !selectedInfo.missing && backend.tracks.length > 0
    readonly property bool noMatches: hasSelection && !selectedInfo.scanning && !selectedInfo.missing
                                      && selectedInfo.count > 0 && backend.tracks.length === 0
                                      && backend.filter.length > 0
    readonly property bool typing: searchInput.activeFocus
    readonly property real positionFraction: backend.duration > 0 ? backend.position / backend.duration : 0

    function clearSearch() {
        leaveSearch();
        backend.filter = "";
    }

    function leaveSearch() {
        if (searchInput.activeFocus)
            searchInput.focus = false;
    }

    function formatTime(seconds) {
        if (!isFinite(seconds) || seconds < 0)
            seconds = 0;
        const total = Math.floor(seconds);
        const hours = Math.floor(total / 3600);
        const minutes = Math.floor((total % 3600) / 60);
        const rest = total % 60;
        const two = function(value) { return value < 10 ? "0" + value : String(value); };
        return hours > 0 ? hours + ":" + two(minutes) + ":" + two(rest) : minutes + ":" + two(rest);
    }

    // Пока в поле поиска набирают текст, однобуквенные сочетания и пробел
    // принадлежат полю: иначе запрос с буквой q закрывал бы окно.
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "F5"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Escape"; enabled: help.opened; onActivated: help.close() }
    Shortcut {
        sequence: "Escape"
        enabled: !help.opened && (win.typing || backend.filter.length > 0)
        onActivated: win.clearSearch()
    }
    Shortcut { sequence: "/"; enabled: !help.opened && !win.typing && win.searchable; onActivated: searchInput.forceActiveFocus() }
    Shortcut {
        sequence: "Ctrl+F"
        enabled: !help.opened && win.searchable
        onActivated: {
            searchInput.forceActiveFocus();
            searchInput.selectAll();
        }
    }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: !help.opened && !win.typing; onActivated: backend.togglePlay() }
    Shortcut { sequence: "Ctrl+O"; enabled: !help.opened; onActivated: backend.chooseFolder() }
    Shortcut { sequence: "L"; enabled: !help.opened && !win.typing; onActivated: if (backend.selectedPlaylist >= 0) backend.toggleRepeat(backend.selectedPlaylist) }
    Shortcut { sequence: "D"; enabled: !help.opened && !win.typing; onActivated: backend.toggleDiscord() }
    Shortcut { sequence: "Left"; enabled: !help.opened && !win.typing; onActivated: backend.seekRelative(-5) }
    Shortcut { sequence: "Right"; enabled: !help.opened && !win.typing; onActivated: backend.seekRelative(5) }
    Shortcut { sequence: "Up"; enabled: !help.opened && !win.typing; onActivated: backend.adjustVolume(5) }
    Shortcut { sequence: "Down"; enabled: !help.opened && !win.typing; onActivated: backend.adjustVolume(-5) }
    Shortcut { sequence: "Ctrl+Up"; enabled: !help.opened; onActivated: backend.stepPlaylist(-1) }
    Shortcut { sequence: "Ctrl+Down"; enabled: !help.opened; onActivated: backend.stepPlaylist(1) }
    Shortcut { sequence: "Return"; enabled: !help.opened && !win.typing; onActivated: backend.playSelected() }
    Shortcut { sequence: "Ctrl+R"; enabled: !help.opened; onActivated: backend.rescan() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // Боковая панель: добавить папку, плейлисты-папки, у каждой свой повтор.
            Rectangle {
                Layout.preferredWidth: 280
                Layout.fillHeight: true
                color: theme.colors.dark_background

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    Rectangle {
                        id: addFolderButton
                        objectName: "addFolderButton"
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        Layout.preferredHeight: 38
                        color: addFolderMouse.containsMouse ? theme.accent : "transparent"
                        border.width: 1
                        border.color: theme.accent

                        RowLayout {
                            anchors.centerIn: parent
                            spacing: 8
                            Icon {
                                name: "plus"
                                size: 14
                                color: addFolderMouse.containsMouse ? theme.accentForeground : theme.accent
                            }
                            Text {
                                text: qsTr("Add folder")
                                color: addFolderMouse.containsMouse ? theme.accentForeground : theme.accent
                                font.pixelSize: 12
                                font.bold: true
                                font.letterSpacing: 0.5
                            }
                        }

                        MouseArea {
                            id: addFolderMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.chooseFolder()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 22
                        Layout.bottomMargin: 8
                        Layout.leftMargin: 18
                        Layout.rightMargin: 16
                        spacing: 8

                        Text {
                            text: qsTr("PLAYLISTS")
                            color: theme.colors.muted
                            font.pixelSize: 10
                            font.bold: true
                            font.letterSpacing: 1.5
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: backend.playlists.length > 0 ? String(backend.playlists.length) : ""
                            color: theme.colors.muted
                            font.pixelSize: 10
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: playlistList
                            objectName: "playlistList"
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            clip: true
                            spacing: 2
                            model: backend.playlists
                            currentIndex: backend.selectedPlaylist
                            boundsBehavior: Flickable.StopAtBounds

                            delegate: Rectangle {
                                id: playlistRow
                                required property int index
                                required property var modelData

                                width: ListView.view.width
                                height: 62
                                color: index === backend.selectedPlaylist ? theme.colors.selection
                                     : playlistHover.hovered ? theme.colors.lighter_background
                                     : "transparent"

                                HoverHandler { id: playlistHover }

                                Rectangle {
                                    visible: playlistRow.modelData.playing
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 3
                                    height: 24
                                    color: theme.accent
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        win.leaveSearch();
                                        backend.selectPlaylist(playlistRow.index);
                                    }
                                    onDoubleClicked: backend.playPlaylist(playlistRow.index)
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 13
                                    anchors.rightMargin: 2
                                    spacing: 2

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3

                                        Text {
                                            Layout.fillWidth: true
                                            text: playlistRow.modelData.name
                                            color: theme.foreground
                                            font.pixelSize: 13
                                            font.bold: playlistRow.index === backend.selectedPlaylist
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: playlistRow.modelData.scanning ? qsTr("Scanning…")
                                                : playlistRow.modelData.missing ? qsTr("Folder not found")
                                                : qsTr("%Ln tracks", "", playlistRow.modelData.count)
                                            color: playlistRow.modelData.missing && !playlistRow.modelData.scanning
                                                   ? theme.colors.red : theme.colors.muted
                                            font.pixelSize: 11
                                            elide: Text.ElideRight
                                        }
                                    }

                                    SquareButton {
                                        objectName: "repeatButton" + playlistRow.index
                                        icon: "repeat"
                                        buttonSize: 30
                                        iconSize: 14
                                        iconColor: theme.colors.muted
                                        hoverColor: win.hoverFill
                                        toggled: playlistRow.modelData.repeat
                                        tooltip: playlistRow.modelData.repeat ? qsTr("Stop repeating this folder")
                                                                              : qsTr("Repeat this folder")
                                        onClicked: backend.toggleRepeat(playlistRow.index)
                                    }
                                    SquareButton {
                                        icon: "close"
                                        buttonSize: 30
                                        iconSize: 12
                                        iconColor: theme.colors.muted
                                        hoverColor: win.hoverFill
                                        tooltip: qsTr("Remove from library (files stay on disk)")
                                        onClicked: backend.removePlaylist(playlistRow.index)
                                    }
                                }
                            }
                        }

                        Text {
                            visible: backend.playlists.length === 0
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.top: parent.top
                            anchors.topMargin: 14
                            width: Math.min(parent.width - 36, 230)
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            text: qsTr("Folders you add become playlists here.")
                            color: theme.colors.muted
                            font.pixelSize: 12
                            lineHeight: 1.3
                        }
                    }

                    Rectangle {
                        objectName: "shortcutsButton"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 38
                        color: shortcutsMouse.containsMouse ? win.hoverFill : "transparent"

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 18
                            anchors.rightMargin: 16
                            spacing: 8

                            Text {
                                text: "?"
                                color: theme.accent
                                font.pixelSize: 11
                                font.bold: true
                            }
                            Text {
                                text: qsTr("Shortcuts")
                                color: theme.colors.muted
                                font.pixelSize: 11
                            }
                            Item { Layout.fillWidth: true }
                            Text {
                                text: "F5"
                                color: theme.colors.muted
                                font.pixelSize: 10
                            }
                        }

                        MouseArea {
                            id: shortcutsMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: help.open()
                        }
                    }
                }
            }

            // Основная область: уведомление, выбранная папка, треки, транспорт.
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: theme.background

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    Rectangle {
                        visible: backend.notice.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: visible ? 38 : 0
                        color: Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.16)

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 24
                            anchors.rightMargin: 8
                            spacing: 10

                            Rectangle {
                                Layout.preferredWidth: 6
                                Layout.preferredHeight: 6
                                color: theme.colors.red
                            }
                            Text {
                                objectName: "noticeText"
                                Layout.fillWidth: true
                                text: backend.notice
                                color: theme.foreground
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                            SquareButton {
                                icon: "close"
                                buttonSize: 28
                                iconSize: 12
                                iconColor: theme.foreground
                                hoverColor: win.hoverFill
                                tooltip: qsTr("Dismiss message")
                                onClicked: backend.dismissNotice()
                            }
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.5)
                        }
                    }

                    Item {
                        visible: win.hasSelection
                        Layout.fillWidth: true
                        Layout.preferredHeight: visible ? 104 : 0

                        // Фильтр очищается из Backend при смене папки, поэтому
                        // поле берёт текст оттуда, а не хранит свою копию.
                        Connections {
                            target: backend
                            function onFilterChanged() {
                                if (searchInput.text !== backend.filter)
                                    searchInput.text = backend.filter;
                            }
                        }

                        RowLayout {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: 28
                            anchors.rightMargin: 24
                            anchors.bottomMargin: 10
                            spacing: 16

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Text {
                                    objectName: "folderTitle"
                                    Layout.fillWidth: true
                                    text: win.hasSelection ? win.selectedInfo.name : ""
                                    color: theme.foreground
                                    font.pixelSize: 26
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: win.hasSelection ? win.selectedInfo.path : ""
                                    color: theme.colors.muted
                                    font.pixelSize: 11
                                    elide: Text.ElideMiddle
                                }
                                Text {
                                    visible: win.hasSelection && !win.selectedInfo.scanning && !win.selectedInfo.missing
                                    text: win.hasSelection ? qsTr("%Ln tracks", "", win.selectedInfo.count) : ""
                                    color: theme.colors.muted
                                    font.pixelSize: 11
                                    font.letterSpacing: 0.5
                                }
                            }

                            Rectangle {
                                id: searchBox
                                Layout.preferredWidth: 220
                                Layout.preferredHeight: 34
                                Layout.alignment: Qt.AlignVCenter
                                enabled: win.searchable
                                opacity: enabled ? 1 : 0.4
                                color: "transparent"
                                border.width: 1
                                border.color: searchInput.activeFocus ? theme.accent : win.lineColor

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 3
                                    spacing: 8

                                    Icon {
                                        name: "search"
                                        size: 13
                                        color: searchInput.activeFocus ? theme.accent : theme.colors.muted
                                    }

                                    TextInput {
                                        id: searchInput
                                        objectName: "searchField"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        color: theme.foreground
                                        selectionColor: theme.accent
                                        selectedTextColor: theme.background
                                        font.pixelSize: 12
                                        verticalAlignment: TextInput.AlignVCenter
                                        clip: true
                                        selectByMouse: true
                                        onTextChanged: if (backend.filter !== text) backend.filter = text
                                        onAccepted: {
                                            if (backend.tracks.length > 0) {
                                                backend.playTrack(backend.trackIndexAt(0));
                                                win.leaveSearch();
                                            }
                                        }

                                        Text {
                                            anchors.fill: parent
                                            verticalAlignment: Text.AlignVCenter
                                            visible: searchInput.text.length === 0
                                            text: qsTr("Search tracks")
                                            color: theme.colors.muted
                                            font.pixelSize: 12
                                            elide: Text.ElideRight
                                        }
                                    }

                                    SquareButton {
                                        visible: searchInput.text.length > 0
                                        buttonSize: 26
                                        iconSize: 10
                                        icon: "close"
                                        iconColor: theme.colors.muted
                                        hoverColor: win.hoverFill
                                        tooltip: qsTr("Clear search")
                                        onClicked: win.clearSearch()
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        visible: win.hasSelection
                        Layout.fillWidth: true
                        Layout.preferredHeight: visible ? 1 : 0
                        color: win.lineColor
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        // Папок пока нет.
                        ColumnLayout {
                            visible: backend.playlists.length === 0
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 64, 380)
                            spacing: 0

                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 88
                                Layout.preferredHeight: 88
                                color: "transparent"
                                border.width: 1
                                border.color: win.lineColor

                                Icon {
                                    anchors.centerIn: parent
                                    name: "folderPlus"
                                    size: 42
                                    color: theme.accent
                                }
                            }
                            Item { Layout.preferredHeight: 24 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Your music, folder by folder")
                                color: theme.foreground
                                font.pixelSize: 22
                                font.bold: true
                                wrapMode: Text.WordWrap
                            }
                            Item { Layout.preferredHeight: 10 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                text: qsTr("Add a folder and it becomes a playlist. Turn on repeat for it alone, and it never pulls in another folder.")
                                color: theme.colors.muted
                                font.pixelSize: 13
                                lineHeight: 1.35
                            }
                            Item { Layout.preferredHeight: 24 }
                            Rectangle {
                                objectName: "emptyAddButton"
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 176
                                Layout.preferredHeight: 42
                                color: emptyAddMouse.containsMouse ? Qt.lighter(theme.accent, 1.12) : theme.accent

                                RowLayout {
                                    anchors.centerIn: parent
                                    spacing: 8
                                    Icon {
                                        name: "plus"
                                        size: 14
                                        color: theme.accentForeground
                                    }
                                    Text {
                                        text: qsTr("Add folder")
                                        color: theme.accentForeground
                                        font.pixelSize: 12
                                        font.bold: true
                                        font.letterSpacing: 0.5
                                    }
                                }

                                MouseArea {
                                    id: emptyAddMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.chooseFolder()
                                }
                            }
                        }

                        // Папка сканируется в фоне.
                        ColumnLayout {
                            visible: win.hasSelection && win.selectedInfo.scanning
                            anchors.centerIn: parent
                            spacing: 14

                            Row {
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 5
                                Rectangle { width: 8; height: 8; color: theme.accent }
                                Rectangle { width: 8; height: 8; color: theme.colors.muted; opacity: 0.65 }
                                Rectangle { width: 8; height: 8; color: theme.colors.muted; opacity: 0.3 }
                            }
                            Text {
                                text: qsTr("Scanning folder…")
                                color: theme.colors.muted
                                font.pixelSize: 13
                            }
                        }

                        // Папка исчезла или её нельзя прочитать.
                        ColumnLayout {
                            visible: win.hasSelection && !win.selectedInfo.scanning && win.selectedInfo.missing
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 64, 420)
                            spacing: 0

                            Icon {
                                Layout.alignment: Qt.AlignHCenter
                                name: "folder"
                                size: 38
                                color: theme.colors.muted
                            }
                            Item { Layout.preferredHeight: 16 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Folder not found")
                                color: theme.foreground
                                font.pixelSize: 18
                                font.bold: true
                            }
                            Item { Layout.preferredHeight: 8 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: win.hasSelection ? win.selectedInfo.path : ""
                                color: theme.colors.muted
                                font.pixelSize: 12
                                wrapMode: Text.WrapAnywhere
                            }
                            Item { Layout.preferredHeight: 20 }
                            RowLayout {
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 10
                                Rectangle {
                                    Layout.preferredWidth: 112
                                    Layout.preferredHeight: 36
                                    color: retryMissingMouse.containsMouse ? theme.accent : "transparent"
                                    border.width: 1
                                    border.color: theme.accent
                                    Text {
                                        anchors.centerIn: parent
                                        text: qsTr("Rescan")
                                        color: retryMissingMouse.containsMouse ? theme.accentForeground : theme.accent
                                        font.pixelSize: 12
                                        font.bold: true
                                    }
                                    MouseArea {
                                        id: retryMissingMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: backend.rescan()
                                    }
                                }
                                Rectangle {
                                    Layout.preferredWidth: 196
                                    Layout.preferredHeight: 36
                                    color: removeMissingMouse.containsMouse ? win.hoverFill : "transparent"
                                    border.width: 1
                                    border.color: win.lineColor
                                    Text {
                                        anchors.centerIn: parent
                                        text: qsTr("Remove from library")
                                        color: theme.foreground
                                        font.pixelSize: 12
                                    }
                                    MouseArea {
                                        id: removeMissingMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: backend.removePlaylist(backend.selectedPlaylist)
                                    }
                                }
                            }
                        }

                        // Папка есть, но поддерживаемой музыки в ней нет.
                        ColumnLayout {
                            visible: win.isEmptyFolder
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 64, 380)
                            spacing: 0

                            Icon {
                                Layout.alignment: Qt.AlignHCenter
                                name: "music"
                                size: 38
                                color: theme.colors.muted
                            }
                            Item { Layout.preferredHeight: 16 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("No music in this folder")
                                color: theme.foreground
                                font.pixelSize: 18
                                font.bold: true
                            }
                            Item { Layout.preferredHeight: 8 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                text: qsTr("Files are looked for in subfolders too: MP3, FLAC, OGG, Opus, M4A, AAC, WAV.")
                                color: theme.colors.muted
                                font.pixelSize: 12
                                lineHeight: 1.3
                            }
                        }

                        // Фильтр ничего не нашёл.
                        ColumnLayout {
                            visible: win.noMatches
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 64, 380)
                            spacing: 0

                            Icon {
                                Layout.alignment: Qt.AlignHCenter
                                name: "search"
                                size: 38
                                color: theme.colors.muted
                            }
                            Item { Layout.preferredHeight: 16 }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Nothing matches your search")
                                color: theme.foreground
                                font.pixelSize: 18
                                font.bold: true
                            }
                            Item { Layout.preferredHeight: 20 }
                            Rectangle {
                                objectName: "clearSearchButton"
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 136
                                Layout.preferredHeight: 36
                                color: clearSearchMouse.containsMouse ? theme.accent : "transparent"
                                border.width: 1
                                border.color: theme.accent

                                Text {
                                    anchors.centerIn: parent
                                    text: qsTr("Clear search")
                                    color: clearSearchMouse.containsMouse ? theme.accentForeground : theme.accent
                                    font.pixelSize: 12
                                    font.bold: true
                                }
                                MouseArea {
                                    id: clearSearchMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: win.clearSearch()
                                }
                            }
                        }

                        // Треки выбранной папки. Перетаскивание обрабатывает
                        // прозрачная область поверх списка: так строка не
                        // теряет захват, когда список прокручивается.
                        ListView {
                            id: trackList
                            objectName: "trackList"
                            visible: win.showTracks
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            clip: true
                            spacing: 0
                            model: backend.tracks
                            boundsBehavior: Flickable.StopAtBounds

                            readonly property int rowHeight: 56
                            readonly property int rowRightMargin: 16
                            readonly property int rowSpacing: 14
                            readonly property int dragSize: 14
                            readonly property int repeatSize: 28
                            readonly property real repeatLeft: width - rowRightMargin - dragSize
                                                                 - rowSpacing - repeatSize
                            readonly property real repeatRight: repeatLeft + repeatSize
                            property int hoverIndex: -1
                            property int hoverRepeatIndex: -1
                            property int dragIndex: -1
                            property int dropIndex: -1
                            property real dragViewportY: 0
                            property bool dragMoved: false
                            readonly property bool dragging: dragIndex >= 0
                            readonly property bool hoverRepeatOn: hoverRepeatIndex >= 0
                                                                  && hoverRepeatIndex < backend.tracks.length
                                                                  && backend.tracks[hoverRepeatIndex].repeat
                            readonly property real dropLineY: dropIndex < dragIndex
                                ? dropIndex * rowHeight
                                : (dropIndex + 1) * rowHeight

                            function rowAt(viewportY) {
                                if (count <= 0)
                                    return -1;
                                const y = contentY + Math.max(0, Math.min(height - 1, viewportY));
                                return Math.max(0, Math.min(count - 1, Math.floor(y / rowHeight)));
                            }
                            function isRepeatColumn(viewportX) {
                                return viewportX >= repeatLeft && viewportX <= repeatRight;
                            }
                            function cancelDrag() {
                                dragIndex = -1;
                                dropIndex = -1;
                            }
                            onVisibleChanged: {
                                if (!visible) {
                                    hoverIndex = -1;
                                    hoverRepeatIndex = -1;
                                    repeatTipDelay.stop();
                                    repeatTip.close();
                                    cancelDrag();
                                }
                            }
                            onHoverRepeatIndexChanged: {
                                repeatTipDelay.stop();
                                repeatTip.close();
                                if (hoverRepeatIndex >= 0 && !dragging && visible)
                                    repeatTipDelay.restart();
                            }
                            onDraggingChanged: {
                                if (dragging) {
                                    hoverRepeatIndex = -1;
                                    repeatTipDelay.stop();
                                    repeatTip.close();
                                }
                            }

                            delegate: Rectangle {
                                id: trackRow
                                required property int index
                                required property var modelData

                                readonly property bool active: backend.hasTrack
                                                                  && backend.playbackPlaylist === backend.selectedPlaylist
                                                                  && trackRow.modelData.index === backend.currentTrack
                                readonly property bool hovered: win.showTracks && !trackList.dragging
                                                                && trackRow.index === trackList.hoverIndex
                                readonly property bool repeatHovered: win.showTracks && !trackList.dragging
                                                                      && trackRow.index === trackList.hoverRepeatIndex

                                width: ListView.view.width
                                height: trackList.rowHeight
                                color: active ? win.accentFill : hovered ? win.faintFill : "transparent"
                                opacity: trackList.dragging && trackList.dragIndex === trackRow.index ? 0.35 : 1

                                Rectangle {
                                    visible: trackRow.active
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 3
                                    height: 28
                                    color: theme.accent
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: trackList.rowRightMargin
                                    spacing: trackList.rowSpacing

                                    Item {
                                        Layout.preferredWidth: 28
                                        Layout.preferredHeight: 28

                                        Text {
                                            visible: !trackRow.active
                                            anchors.centerIn: parent
                                            text: String(trackRow.index + 1).padStart(2, "0")
                                            color: theme.colors.muted
                                            font.pixelSize: 11
                                        }

                                        Row {
                                            visible: trackRow.active
                                            anchors.centerIn: parent
                                            spacing: 3
                                            Rectangle {
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 3
                                                height: !backend.playing ? 8 : 14
                                                color: theme.accent
                                            }
                                            Rectangle {
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 3
                                                height: 8
                                                color: theme.accent
                                            }
                                            Rectangle {
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 3
                                                height: !backend.playing ? 8 : 11
                                                color: theme.accent
                                            }
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3

                                        Text {
                                            Layout.fillWidth: true
                                            text: trackRow.modelData.title
                                            color: trackRow.active ? theme.accent : theme.foreground
                                            font.pixelSize: 13
                                            font.bold: trackRow.active
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            visible: trackRow.modelData.artist.length > 0
                                            Layout.fillWidth: true
                                            text: trackRow.modelData.artist
                                            color: theme.colors.muted
                                            font.pixelSize: 11
                                            elide: Text.ElideRight
                                        }
                                    }

                                    Text {
                                        text: win.formatTime(trackRow.modelData.duration)
                                        color: theme.colors.muted
                                        font.pixelSize: 11
                                    }

                                    Rectangle {
                                        id: repeatControl
                                        objectName: "trackRepeat" + trackRow.index
                                        readonly property bool repeating: trackRow.modelData.repeat
                                        Layout.preferredWidth: trackList.repeatSize
                                        Layout.preferredHeight: trackList.repeatSize
                                        color: trackRow.repeatHovered ? win.hoverFill : "transparent"
                                        border.width: repeating ? 1 : 0
                                        border.color: theme.accent

                                        Icon {
                                            anchors.centerIn: parent
                                            name: "repeat"
                                            size: 14
                                            color: repeatControl.repeating ? theme.accent : theme.colors.muted
                                            opacity: repeatControl.repeating || trackRow.hovered ? 1 : 0.6
                                        }
                                    }

                                    Icon {
                                        name: "drag"
                                        size: trackList.dragSize
                                        color: theme.colors.muted
                                        opacity: backend.filter.length > 0 ? 0.2 : 0.6
                                    }
                                }
                            }
                        }

                        Timer {
                            id: repeatTipDelay
                            interval: 600
                            onTriggered: {
                                if (trackList.hoverRepeatIndex >= 0 && !trackList.dragging && trackList.visible)
                                    repeatTip.open();
                            }
                        }

                        Popup {
                            id: repeatTip
                            objectName: "trackRepeatTip"
                            padding: 8
                            focus: false
                            modal: false
                            dim: false
                            closePolicy: Popup.NoAutoClose
                            x: Math.round(Math.max(trackList.x + 8,
                                Math.min(trackList.x + trackList.width - width - 8,
                                         trackList.x + trackList.repeatLeft + trackList.repeatSize / 2 - width / 2)))
                            y: Math.round(Math.max(trackList.y + 6,
                                Math.min(trackList.y + trackList.height - height - 6,
                                         trackList.y + trackList.hoverRepeatIndex * trackList.rowHeight
                                         - trackList.contentY + trackList.rowHeight / 2
                                         + trackList.repeatSize / 2 + 6)))
                            background: Rectangle {
                                color: theme.foreground
                            }
                            contentItem: Text {
                                text: trackList.hoverRepeatOn ? qsTr("Stop repeating this track")
                                                              : qsTr("Repeat this track")
                                color: theme.background
                                font.pixelSize: 11
                            }
                        }

                        Rectangle {
                            objectName: "trackDropIndicator"
                            visible: win.showTracks && trackList.dragging
                                     && trackList.dropIndex >= 0 && trackList.dropIndex !== trackList.dragIndex
                            z: 3
                            x: trackList.x
                            width: trackList.width
                            height: 2
                            color: theme.accent
                            y: trackList.y + Math.max(0, Math.min(trackList.height - height,
                                trackList.dropLineY - trackList.contentY - 1))
                        }

                        Timer {
                            id: dragScrollTimer
                            interval: 16
                            repeat: true
                            running: trackList.dragging
                            onTriggered: {
                                const edge = 36;
                                let step = 0;
                                if (trackList.dragViewportY < edge)
                                    step = -Math.min(12, Math.max(1, Math.ceil((edge - trackList.dragViewportY) / 3)));
                                else if (trackList.dragViewportY > trackList.height - edge)
                                    step = Math.min(12, Math.max(1, Math.ceil((trackList.dragViewportY - (trackList.height - edge)) / 3)));
                                if (step === 0)
                                    return;
                                const maxY = Math.max(0, trackList.contentHeight - trackList.height);
                                const nextY = Math.max(0, Math.min(maxY, trackList.contentY + step));
                                if (nextY === trackList.contentY)
                                    return;
                                trackList.contentY = nextY;
                                trackList.dropIndex = trackList.rowAt(trackList.dragViewportY);
                            }
                        }

                        MouseArea {
                            id: trackInput
                            objectName: "trackInput"
                            visible: win.showTracks
                            enabled: win.showTracks
                            anchors.fill: trackList
                            hoverEnabled: true
                            preventStealing: true
                            acceptedButtons: Qt.LeftButton
                            z: 4
                            property real pressY: 0
                            property int pressRow: -1
                            property bool pressRepeat: false

                            cursorShape: trackList.dragging ? Qt.ClosedHandCursor
                                       : trackList.hoverRepeatIndex >= 0 ? Qt.PointingHandCursor
                                       : trackList.hoverIndex >= 0 && backend.filter.length === 0 ? Qt.OpenHandCursor
                                       : Qt.ArrowCursor

                            onPressed: function(mouse) {
                                win.leaveSearch();
                                pressY = mouse.y;
                                pressRow = trackList.rowAt(mouse.y);
                                pressRepeat = pressRow >= 0 && trackList.isRepeatColumn(mouse.x);
                                trackList.dragMoved = false;
                            }
                            onPositionChanged: function(mouse) {
                                if (!pressed) {
                                    const row = trackList.rowAt(mouse.y);
                                    trackList.hoverIndex = row;
                                    trackList.hoverRepeatIndex = row >= 0 && trackList.isRepeatColumn(mouse.x)
                                                                  ? row : -1;
                                    return;
                                }
                                if (trackList.dragIndex < 0) {
                                    // Пока список отфильтрован, порядок строк не
                                    // совпадает с порядком папки, и переставлять нечего.
                                    if (pressRepeat || Math.abs(mouse.y - pressY) < 6 || pressRow < 0
                                        || backend.filter.length > 0)
                                        return;
                                    trackList.dragMoved = true;
                                    trackList.dragIndex = pressRow;
                                    trackList.dragViewportY = mouse.y;
                                    trackList.dropIndex = trackList.rowAt(mouse.y);
                                } else {
                                    trackList.dragViewportY = mouse.y;
                                    trackList.dropIndex = trackList.rowAt(mouse.y);
                                }
                            }
                            onReleased: function(mouse) {
                                if (trackList.dragIndex >= 0) {
                                    trackList.dragViewportY = mouse.y;
                                    trackList.dropIndex = trackList.rowAt(mouse.y);
                                    const from = trackList.dragIndex;
                                    const to = trackList.dropIndex;
                                    trackList.cancelDrag();
                                    if (to !== from && to >= 0 && to < trackList.count)
                                        backend.moveTrack(from, to);
                                } else if (!trackList.dragMoved && pressRepeat && pressRow >= 0
                                           && trackList.isRepeatColumn(mouse.x)) {
                                    backend.toggleTrackRepeat(backend.trackIndexAt(pressRow));
                                } else if (!trackList.dragMoved && pressRow >= 0
                                           && mouse.x >= 0 && mouse.x < width
                                           && mouse.y >= 0 && mouse.y < height) {
                                    backend.activateTrack(backend.trackIndexAt(pressRow));
                                }
                                pressRow = -1;
                                pressRepeat = false;
                            }
                            onCanceled: {
                                trackList.cancelDrag();
                                pressRow = -1;
                                pressRepeat = false;
                            }
                            onExited: {
                                if (!pressed) {
                                    trackList.hoverIndex = -1;
                                    trackList.hoverRepeatIndex = -1;
                                }
                            }
                            onWheel: function(wheel) {
                                const maxY = Math.max(0, trackList.contentHeight - trackList.height);
                                const step = wheel.angleDelta.y / 120 * trackList.rowHeight;
                                trackList.contentY = Math.max(0, Math.min(maxY, trackList.contentY - step));
                                wheel.accepted = true;
                            }
                        }
                    }

                    // Панель транспорта.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 96
                        color: theme.colors.dark_background

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            height: 1
                            color: win.lineColor
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 18

                            RowLayout {
                                spacing: 4

                                SquareButton {
                                    objectName: "previousButton"
                                    icon: "previous"
                                    enabled: backend.hasTrack
                                    hoverColor: win.hoverFill
                                    tooltip: qsTr("Previous track")
                                    onClicked: {
                                        win.leaveSearch();
                                        backend.previous();
                                    }
                                }
                                SquareButton {
                                    objectName: "playButton"
                                    icon: backend.playing ? "pause" : "play"
                                    active: true
                                    buttonSize: 44
                                    iconSize: 18
                                    enabled: backend.canPlay
                                    tooltip: backend.playing ? qsTr("Pause") : qsTr("Play")
                                    onClicked: {
                                        win.leaveSearch();
                                        backend.togglePlay();
                                    }
                                }
                                SquareButton {
                                    objectName: "nextButton"
                                    icon: "next"
                                    enabled: backend.hasTrack
                                    hoverColor: win.hoverFill
                                    tooltip: qsTr("Next track")
                                    onClicked: {
                                        win.leaveSearch();
                                        backend.next();
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.preferredWidth: 188
                                spacing: 4

                                Text {
                                    objectName: "nowPlayingTitle"
                                    Layout.fillWidth: true
                                    text: backend.hasTrack ? backend.currentTitle : qsTr("Nothing playing")
                                    color: backend.hasTrack ? theme.foreground : theme.colors.muted
                                    font.pixelSize: 13
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: backend.hasTrack
                                          ? (backend.currentArtist.length > 0
                                             ? backend.currentArtist + " · " + backend.currentPlaylistName
                                             : backend.currentPlaylistName)
                                          : qsTr("Pick a folder to begin")
                                    color: theme.colors.muted
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                SeekBar {
                                    objectName: "positionBar"
                                    Layout.fillWidth: true
                                    value: win.positionFraction
                                    barEnabled: backend.hasTrack && backend.duration > 0
                                                && (backend.playing || backend.paused)
                                    onMoved: function(fraction) {
                                        backend.seek(fraction * backend.duration);
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Text {
                                        objectName: "positionText"
                                        text: win.formatTime(backend.position)
                                        color: theme.colors.muted
                                        font.pixelSize: 11
                                    }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: win.formatTime(backend.duration)
                                        color: theme.colors.muted
                                        font.pixelSize: 11
                                    }
                                }
                            }

                            RowLayout {
                                spacing: 8

                                Icon {
                                    name: "volume"
                                    size: 16
                                    color: theme.colors.muted
                                }
                                SeekBar {
                                    objectName: "volumeBar"
                                    Layout.preferredWidth: 84
                                    value: backend.volume / 100
                                    onMoved: function(fraction) {
                                        backend.setVolume(Math.round(fraction * 100));
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Папку из файлового менеджера можно перетащить прямо в окно.
    Rectangle {
        anchors.fill: parent
        visible: folderDrop.containsDrag
        z: 20
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.08)
        border.width: 2
        border.color: theme.accent

        Rectangle {
            anchors.centerIn: parent
            width: dropLabel.implicitWidth + 40
            height: 48
            color: theme.background
            border.width: 1
            border.color: theme.accent

            Text {
                id: dropLabel
                anchors.centerIn: parent
                text: qsTr("Drop a folder to add it")
                color: theme.foreground
                font.pixelSize: 13
                font.bold: true
            }
        }
    }

    DropArea {
        id: folderDrop
        objectName: "folderDrop"
        anchors.fill: parent
        z: 21
        onDropped: function(drop) {
            const urls = drop.urls;
            for (let i = 0; i < urls.length; ++i)
                backend.addFolder(urls[i]);
            drop.accept(Qt.CopyAction);
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 26
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            color: theme.background
            border.width: 1
            border.color: theme.colors.selection
        }

        ColumnLayout {
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            RowLayout {
                Layout.fillWidth: true
                spacing: 16

                Text {
                    text: qsTr("Keyboard shortcuts")
                    color: theme.foreground
                    font.pixelSize: 15
                    font.bold: true
                }
                Item { Layout.fillWidth: true }
                SquareButton {
                    icon: "close"
                    buttonSize: 28
                    iconSize: 12
                    iconColor: theme.colors.muted
                    hoverColor: win.hoverFill
                    tooltip: qsTr("Close")
                    onClicked: help.close()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: win.lineColor
            }

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Play or pause") },
                    { keys: "/", action: qsTr("Search tracks") },
                    { keys: "← / →", action: qsTr("Seek 5 seconds") },
                    { keys: "↑ / ↓", action: qsTr("Volume up or down") },
                    { keys: "Ctrl+↑ / Ctrl+↓", action: qsTr("Previous or next folder") },
                    { keys: "Return", action: qsTr("Play selected folder") },
                    { keys: "L", action: qsTr("Toggle repeat for selected folder") },
                    { keys: "D", action: qsTr("Toggle Discord Rich Presence") },
                    { keys: "Ctrl+O", action: qsTr("Add folder") },
                    { keys: "Ctrl+R", action: qsTr("Rescan folders") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 22

                    Text {
                        Layout.preferredWidth: 112
                        text: modelData.keys
                        color: theme.accent
                        font.pixelSize: 12
                        font.bold: true
                    }
                    Text {
                        Layout.fillWidth: true
                        text: modelData.action
                        color: theme.foreground
                        font.pixelSize: 12
                    }
                }
            }
        }
    }
}
