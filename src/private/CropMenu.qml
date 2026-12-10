// SPDX-FileCopyrightText: 2018-2023 Jolla Ltd.
// SPDX-FileCopyrightText: 2024-2025 Jolla Mobile Ltd
//
// SPDX-License-Identifier: BSD-3-Clause

import QtQuick 2.0
import Sailfish.Silica 1.0
import Sailfish.Silica.private 1.0 as Private

Rectangle {
    id: root

    property bool active
    property string type: "original"
    property real ratio: -1

    property Item _highlightedItem
    property Item _selectedItem

    signal selected
    signal canceled

    onActiveChanged: if (active) _open()
    Component.onCompleted: if (active) _open()

    // The keys move _highlightedItem. With the focus here, the window reads this as an
    // open menu and offers Cancel and Select on the soft keys, which call these two.
    function _activatedMenuItem(item) {
        item.clicked()
        _selectedItem = item
    }

    function close() {
        canceled()
    }

    function _open() {
        if (!_selectedItem) {
            _selectedItem = repeater.itemAt(1)
        }
        highlightBar.highlight(_selectedItem, contentColumn)
        if (Private.KeyNavigationConfig.enabled) {
            _highlightedItem = _selectedItem
            forceActiveFocus()
        }
    }

    function _moveHighlight(step) {
        var index = -1
        for (var i = 0; i < repeater.count; ++i) {
            if (repeater.itemAt(i) === _highlightedItem) {
                index = i
            }
        }
        var next = repeater.itemAt(Math.max(0, Math.min(repeater.count - 1, index + step)))
        if (next) {
            _highlightedItem = next
            highlightBar.highlight(next, contentColumn)
            var centered = next.y + contentColumn.y + (next.height - flickable.height) / 2
            flickable.contentY = Math.max(0, Math.min(flickable.contentHeight - flickable.height, centered))
        }
    }

    Keys.onUpPressed: _moveHighlight(-1)
    Keys.onDownPressed: _moveHighlight(1)
    Keys.onEscapePressed: canceled()
    Keys.onPressed: Private.KeyNavigationConfig.acceptActivateKey(event, !!_highlightedItem, root)
    Keys.onReleased: {
        if (Private.KeyNavigationConfig.acceptActivateRelease(event, !!_highlightedItem, root)) {
            _activatedMenuItem(_highlightedItem)
        }
    }

    anchors.fill: parent
    color: Theme.colorScheme == Theme.LightOnDark ? Theme.rgba(Theme.highlightDimmerColor, Theme.opacityOverlay)
                                                  : Theme.rgba(Theme.lightPrimaryColor, Theme.opacityOverlay)

    MouseArea {
        anchors.fill: parent
        onClicked: root.canceled()
    }

    SilicaFlickable {
        id: flickable

        width: parent.width
        height: Math.min(parent.height, contentHeight)
        anchors.verticalCenter: parent.verticalCenter
        contentHeight: contentColumn.y + contentColumn.height + Theme.paddingLarge

        HighlightBar { id: highlightBar }

        Label {
            id: titleLabel

            //% "Aspect ratio"
            text: qsTrId("components_gallery-he-aspect_ratio")
            width: parent.width - x
            y: Theme.paddingLarge
            x: Theme.horizontalPageMargin
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: Theme.fontSizeExtraLarge
            color: Theme.highlightColor
            wrapMode: Text.Wrap
            height: Theme.itemSizeSmall
        }

        Column {
            id: contentColumn

            width: parent.width
            anchors.top: titleLabel.bottom

            Repeater {
                id: repeater

                model: AspectRatioModel {}
                MenuItem {
                    text: model.text
                    onClicked: {
                        root.type = model.type
                        root.ratio = model.ratio
                        root.selected()
                    }
                }
            }
        }

        MouseArea {
            parent: flickable
            enabled: root.active
            anchors.fill: parent

            function itemAt(yPos) {
                var pos = mapToItem(contentColumn, width/2, yPos)
                var item = contentColumn.childAt(pos.x, pos.y)
                return item && item.__silica_menuitem !== undefined ? item : null
            }
            function updateHighlight(yPos) {
                if (_highlightedItem && itemAt(yPos) !== _highlightedItem) {
                    clearHighlight()
                }
            }
            function clearHighlight() {
                if (_highlightedItem) {
                    highlightBar.clearHighlight()
                    _highlightedItem.down = false
                    _highlightedItem = null
                }
            }

            onPressed: {
                _highlightedItem = itemAt(mouse.y)
                if (_highlightedItem) {
                    highlightBar.highlight(_highlightedItem, contentColumn)
                    _highlightedItem.down = true
                }
            }
            onPositionChanged: updateHighlight(mouse.y)
            onClicked: {
                updateHighlight(mouse.y)
                if (_highlightedItem) {
                    _highlightedItem.clicked()
                    _selectedItem = _highlightedItem
                } else {
                    root.canceled()
                }
                clearHighlight()
            }
            onCanceled: {
                clearHighlight()
            }
        }
        VerticalScrollDecorator {}
    }
}
