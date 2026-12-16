// SPDX-FileCopyrightText: 2017-2023 Jolla Ltd.
// SPDX-FileCopyrightText: 2024-2025 Jolla Mobile Ltd
//
// SPDX-License-Identifier: BSD-3-Clause

import QtQuick 2.0
import Sailfish.Silica 1.0
import Sailfish.Silica.private 1.0
import Sailfish.Gallery 1.0
import Sailfish.Gallery.private 1.0
import Sailfish.Ambience 1.0
import Sailfish.Share 1.0
import Nemo.FileManager 1.0

/*!
  \inqmlmodule Sailfish.Gallery
*/
Item {
    id: overlay

    property QtObject player
    property bool active: true
    property bool viewerOnlyMode

    property alias toolbar: toolbar
    property alias additionalActions: additionalActionsLoader.sourceComponent
    property alias detailsButton: detailsButton
    // local == allow file operations and info
    property bool localFile: fileInfo.localFile
    property alias editingAllowed: editButton.visible
    property alias deletingAllowed: deleteButton.visible
    property alias sharingAllowed: shareButton.visible
    property alias ambienceAllowed: ambienceButton.visible
    readonly property bool allowed: isImage || localFile
    readonly property bool playing: player && player.playing
    property alias topFade: topFade
    property alias fadeOpacity: topFade.fadeOpacity

    /*! \internal */
    readonly property Item softKeyMenu: ContextMenu {
        MenuItem {
            //% "Delete"
            text: qsTrId("components_gallery-me-delete")
            visible: overlay.deletingAllowed
            onClicked: overlay.remove()
        }

        MenuItem {
            //% "Share"
            text: qsTrId("components_gallery-me-share")
            visible: overlay.sharingAllowed
            onClicked: overlay.triggerAction("share")
        }

        MenuItem {
            //% "Edit"
            text: qsTrId("components_gallery-me-edit")
            visible: overlay.editingAllowed
            onClicked: overlay.triggerAction("edit")
        }

        MenuItem {
            //% "Details"
            text: qsTrId("components_gallery-me-details")
            visible: overlay.localFile
            onClicked: overlay._showDetails()
        }

        MenuItem {
            //% "Create ambience"
            text: qsTrId("components_gallery-me-create_ambience")
            visible: overlay.ambienceAllowed
            enabled: !overlay._creatingAmbience
            onClicked: overlay._createAmbience()
        }
    }

    property url source
    property string itemId
    property bool isImage
    property bool error
    property int duration: 1
    /*! \internal */
    readonly property int _duration: {
        if (player && player.loaded) {
            return player.duration / 1000
        } else {
            return duration
        }
    }
    /*! \internal */
    property Item _remorsePopup
    /*! \internal */
    property bool _creatingAmbience

    /*! \internal */
    function _focusSlider() {
        if (isImage || error) {
            return false
        }
        active = true
        positionSlider.forceActiveFocus()
        return true
    }

    /*! \internal */
    function _showDetails() {
        pageStack.animatorPush("DetailsPage.qml",
                               { 'source': overlay.source, 'isImage': overlay.isImage })
    }

    /*! \internal */
    function _createAmbience() {
        if (_creatingAmbience)
            return
        _creatingAmbience = true
        Ambience.create(overlay.source, function(ambienceId) {
            pageStack.animatorPush("com.jolla.gallery.ambience.AmbienceSettingsDialog",
                                   { contentId: ambienceId })
            overlay._creatingAmbience = false
        })
    }

    function remorseAction(text, action) {
        if (!_remorsePopup) {
            _remorsePopup = remorsePopupComponent.createObject(overlay)
        }
        if (!_remorsePopup.active) {
            _remorsePopup.execute(text, action)
        }
    }

    function seekForward() {
        seek(10000, true /*relative*/)
    }

    function seekBackward() {
        seek(-10000, true /*relative*/)
    }

    function triggerAction(action, immediately) {
        if (action === "edit") {
            if (!editPageLoader.active && pageStack.currentPage !== editPageLoader.item) {
                editPageLoader.active = true
                pageStack.animatorPush(editPageLoader.item,
                                       {},
                                       immediately ? PageStackAction.Immediate : PageStackAction.Animated)
            }
        } else if (action === "share") {
            if (player && player.playing) {
                player.pause()
            }
            if (fileInfo.localFile) {
                shareAction.resources = [overlay.source.toString()]
            } else {
                shareAction.resources = [{ "type": "text/x-url", "status": overlay.source.toString() }]
            }
            shareAction.trigger()
        }
    }

    ShareAction {
        id: shareAction

        mimeType: fileInfo.localFile ? fileInfo.mimeType : "text/x-url"
    }

    Connections {
        id: delayedRelativeSeek

        property bool pending
        property int position
        target: player
        onLoadedChanged: {
            if (pending) {
                overlay.seek(position, true /* relative */)
                pending = false
            }
        }
    }

    function seek(position, relative) {
        // don't hide controls just yet if user is seeking
        if (hideOverlayTimer.running) {
            hideOverlayTimer.restart()
        }

        if (!player) createPlayer()
        var loaded = player.loaded
        if (!loaded) {
            player.pause() // force load
        }

        player.busy = true

        if (relative) {
            if (!loaded) {
                // cannot jump 10s before knowing the duration of the clip
                delayedRelativeSeek.pending = true
                delayedRelativeSeek.position = position
            } else {
                seekTimer.position = Math.max(Math.min(player.position + position, _duration * 1000), 0)
            }
        } else {
            seekTimer.position = position
        }
        seekTimer.restart()
    }

    Timer {
        id: seekTimer

        property int position

        interval: 16
        onTriggered: {
            if (player.loaded) {
                player.seek(position)
            } else {
                restart()
            }
        }
    }

    signal createPlayer
    signal remove
    signal edited(string image)

    onSourceChanged: if (_remorsePopup && _remorsePopup.active) _remorsePopup.trigger()

    enabled: active && allowed && source != "" && !(_remorsePopup && _remorsePopup.active)
    Behavior on opacity { FadeAnimator {}}
    opacity: enabled ? 1.0 : 0.0

    FadeGradient {
        id: topFade

        width: parent.width
        height: detailsButton.height + 2 * detailsButton.y
        topDown: true
        visible: !overlay.SoftKeys.active
    }

    // Bottom fade
    FadeGradient {
        fadeOpacity: topFade.fadeOpacity
        width: parent.width
        height: toolbar.height + 2 * toolbarParent.anchors.bottomMargin
        anchors.bottom: parent.bottom
        visible: !overlay.SoftKeys.active || (!overlay.isImage && !overlay.error)
    }

    IconButton {
        id: detailsButton

        x: Theme.horizontalPageMargin
        y: Theme.paddingLarge
        icon.source: "image://theme/icon-m-about"
        visible: overlay.localFile && !overlay.SoftKeys.active
        onClicked: overlay._showDetails()
    }

    Timer {
        id: hideOverlayTimer

        interval: 4000
        running: overlay.active && playing
        onTriggered: {
            if (positionSlider.pressed || positionSlider.activeFocus) {
                restart()
            } else {
                overlay.active = false
            }
        }
    }

    Column {
        id: toolbarParent

        width: parent.width
        anchors  {
            bottom: parent.bottom
            bottomMargin: parent.height/20
        }
        height: (isImage ? 0 : sliderRow.height) + (toolbar.shown ? toolbar.height : 0)
        Behavior on height { NumberAnimation { duration: 200; easing.type: Easing.InOutQuad }}

        Row {
            id: sliderRow

            visible: !isImage
            width: parent.width

            Slider {
                id: positionSlider

                enabled: !overlay.error
                opacity: overlay.error ? 0.0 : 1.0
                rightMargin: Theme.paddingLarge
                width: parent.width - downIcon.width - Theme.horizontalPageMargin

                handleVisible: false
                minimumValue: 0
                maximumValue: 1

                valueText: {
                    var position = overlay._duration * value
                    return Format.formatDuration(position, position >= 3600
                                                 ? Format.DurationLong
                                                 : Format.DurationShort)
                }

                onPressed: {
                    if (!overlay.player) {
                        overlay.createPlayer()
                    }

                    if (!overlay.player.loaded) {
                        overlay.player.pause()
                    }
                }

                // An absolute value will be assigned to an object property and the actual seek delayed.
                onReleased: {
                    var relativePosition = value
                    seek(Qt.binding(function() { return relativePosition * Math.max(0, overlay.player.duration) }))
                }

                Connections {
                    target: player
                    onPositionChanged: {
                        if (!positionSlider.pressed && player.duration > 0 && !seekTimer.running) {
                            positionSlider.value = player.position / player.duration
                        }
                    }
                    onSourceChanged: positionSlider.value = 0
                }

                Timer {
                    interval: 500
                    repeat: true
                    running: player && player.busy && Qt.application.active
                    onRunningChanged: positionSlider.progressOpacity = 1.0
                    onTriggered: positionSlider.progressOpacity = positionSlider.progressOpacity >= 0.99
                                 ? Theme.highlightBackgroundOpacity : 1.0
                }

                property real progressOpacity: 1.0
                Behavior on progressOpacity {
                    NumberAnimation { duration: 400; easing.type: Easing.InOutQuad }
                }

                Binding {
                    target: positionSlider._progressBarItem
                    property: "opacity"
                    value: positionSlider.progressOpacity
                }

            }

            IconButton {
                id: downIcon

                visible: (!overlay.error || (fileInfo.localFile && fileInfo.exists))
                         && !overlay.SoftKeys.active
                onClicked: toolbar.expanded = !toolbar.expanded
                icon.source: "image://theme/icon-m-change-type"
                icon.rotation: toolbar.expanded ? 0 : 180
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: positionSlider._valueLabel.height/4
            }
        }

        Row {
            id: toolbar

            property int expanded: isImage
            // Hidden by opacity, because the *Allowed properties alias its buttons' visible.
            readonly property bool shown: expanded && !overlay.SoftKeys.active

            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Theme.paddingLarge
            opacity: shown ? 1.0 : 0.0
            Behavior on opacity { FadeAnimator {}}
            enabled: shown

            Loader {
                id: additionalActionsLoader

                anchors.verticalCenter: parent.verticalCenter
            }

            IconButton {
                visible: !isImage
                icon.source: "image://theme/icon-m-10s-back"
                anchors.verticalCenter: parent.verticalCenter
                enabled: !overlay.error && (player && player.position !== 0)
                opacity: overlay.error ? 0.0 : 1.0

                onClicked: seekBackward()
            }

            IconButton {
                visible: !isImage
                icon.source: "image://theme/icon-m-10s-forward"
                anchors.verticalCenter: parent.verticalCenter
                enabled: !overlay.error && (!player || player.position !== player.duration)
                opacity: overlay.error ? 0.0 : 1.0

                onClicked: seekForward()
            }

            // next subtitle track, then none, without interrupting playback
            IconButton {
                id: subtitlesButton

                visible: !isImage && mediaStreams.textTracks.length > 0
                icon.source: "image://theme/icon-m-chat"
                highlighted: down || mediaStreams.currentText < 0
                anchors.verticalCenter: parent.verticalCenter
                enabled: !overlay.error && mediaStreams.ready

                onClicked: {
                    mediaStreams.nextText()
                    streamLabel.audio = false
                    streamLabelTimer.restart()
                    if (hideOverlayTimer.running) hideOverlayTimer.restart()
                }
            }

            // next audio track, wrapping around, without interrupting playback
            IconButton {
                id: audioTrackButton

                visible: !isImage && mediaStreams.audioTracks.length > 1
                icon.source: "image://theme/icon-m-speaker-on"
                anchors.verticalCenter: parent.verticalCenter
                enabled: !overlay.error && mediaStreams.ready

                onClicked: {
                    mediaStreams.nextAudio()
                    streamLabel.audio = true
                    streamLabelTimer.restart()
                    if (hideOverlayTimer.running) hideOverlayTimer.restart()
                }
            }

            IconButton {
                id: deleteButton

                icon.source: "image://theme/icon-m-delete"
                visible: overlay.localFile && fileInfo.exists
                anchors.verticalCenter: parent.verticalCenter
                onClicked: overlay.remove()
            }

            IconButton {
                id: editButton

                icon.source: "image://theme/icon-m-edit"
                visible: !overlay.error && isImage && !viewerOnlyMode
                         && ImageWriter.isMimeTypeSupported(fileInfo.mimeType)
                anchors.verticalCenter: parent.verticalCenter
                onClicked: {
                    overlay.triggerAction("edit")
                }

                Loader {
                    id: editPageLoader

                    active: false
                    sourceComponent: ImageEditDialog {
                        source: overlay.source
                        onEdited: overlay.edited(target)
                        onFinished: editPageLoader.active = false

                        Rectangle {
                            z: 1000
                            color: "black"
                            anchors.fill: parent
                            enabled: editInProgress || editSuccessful
                            opacity: enabled ? 1.0 : 0.0
                            parent: overlay
                            BusyIndicator {
                                size: BusyIndicatorSize.Large
                                anchors.centerIn: parent
                                running: editInProgress
                            }
                            TouchBlocker {
                                anchors.fill: parent
                            }
                        }
                    }
                }
            }

            IconButton {
                id: shareButton

                icon.source: "image://theme/icon-m-share"
                visible: !overlay.error
                anchors.verticalCenter: parent.verticalCenter
                onClicked: {
                    overlay.triggerAction("share")
                }
            }

            IconButton {
                id: ambienceButton

                visible: isImage && !overlay.error
                icon.source: "image://theme/icon-m-ambience"
                anchors.verticalCenter: parent.verticalCenter
                onClicked: overlay._createAmbience()
            }
        }
    }

    MediaStreams {
        id: mediaStreams
        player: !isImage ? overlay.player : null
    }

    Label {
        id: streamLabel

        property bool audio   // last button tapped: audio track (true) or subtitles (false)

        anchors {
            horizontalCenter: parent.horizontalCenter
            bottom: toolbarParent.top
            bottomMargin: Theme.paddingLarge
        }
        width: Math.min(implicitWidth, parent.width - 2 * Theme.horizontalPageMargin)
        truncationMode: TruncationMode.Fade
        horizontalAlignment: Text.AlignHCenter
        color: Theme.highlightColor
        text: audio
              //: Shown when switching the audio track of a video, %1 is the track name
              //% "Audio: %1"
              ? qsTrId("components_gallery-la-audio-track").arg(mediaStreams.currentAudioLabel)
              //: Shown when switching the subtitles of a video, %1 is the track name or None
              //% "Subtitles: %1"
              : qsTrId("components_gallery-la-subtitles").arg(mediaStreams.currentTextLabel)
        opacity: streamLabelTimer.running ? 1.0 : 0.0
        Behavior on opacity { FadeAnimator {} }

        Timer {
            id: streamLabelTimer
            interval: 2500
        }
    }

    FileInfo {
        id: fileInfo
        url: overlay.source
    }

    Component {
        id: remorsePopupComponent
        RemorsePopup {}
    }
}
