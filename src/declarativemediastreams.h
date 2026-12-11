// SPDX-FileCopyrightText: 2026 Stéphane COLIN
//
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DECLARATIVEMEDIASTREAMS_H
#define DECLARATIVEMEDIASTREAMS_H

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>
#include <gst/gst.h>
#include <private/qgstreamerbushelper_p.h>

// Lists and switches the subtitle and audio streams of a QML MediaPlayer during playback.
// Qt Multimedia 5.6 does not expose stream selection to QML, so this hooks onto the GStreamer
// bus of the player session and talks to the playbin / playbin3 element directly.
class DeclarativeMediaStreams : public QObject, public QGstreamerBusMessageFilter
{
    Q_OBJECT
    Q_INTERFACES(QGstreamerBusMessageFilter)
    Q_PROPERTY(QObject *player READ player WRITE setPlayer NOTIFY playerChanged)
    // [{ index: n, label: "Français — Full" }, ...]
    Q_PROPERTY(QVariantList textTracks READ textTracks NOTIFY tracksChanged)
    // index in textTracks, -1 when no subtitles are shown
    Q_PROPERTY(int currentText READ currentText NOTIFY currentTextChanged)
    Q_PROPERTY(QString currentTextLabel READ currentTextLabel NOTIFY currentTextChanged)
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
    Q_PROPERTY(int currentAudio READ currentAudio NOTIFY currentAudioChanged)
    Q_PROPERTY(QString currentAudioLabel READ currentAudioLabel NOTIFY currentAudioChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)

public:
    explicit DeclarativeMediaStreams(QObject *parent = nullptr);
    ~DeclarativeMediaStreams() override;

    QObject *player() const { return m_player; }
    void setPlayer(QObject *player);
    QVariantList textTracks() const { return toList(m_labels); }
    QVariantList audioTracks() const { return toList(m_audioLabels); }
    int currentText() const { return m_current; }
    QString currentTextLabel() const;
    int currentAudio() const { return m_curAudio; }
    QString currentAudioLabel() const;
    bool ready() const { return m_pipeline != nullptr; }

    Q_INVOKABLE void selectText(int index);   // -1 = none
    Q_INVOKABLE void nextText();              // next track, then none, then the first one again
    Q_INVOKABLE void selectAudio(int index);
    Q_INVOKABLE void nextAudio();             // next audio track, wrapping around

    bool processBusMessage(const QGstreamerMessage &message) override;

signals:
    void playerChanged();
    void tracksChanged();
    void currentTextChanged();
    void currentAudioChanged();
    void readyChanged();

private slots:
    void attach();
    void refresh();

private:
    void detach();
    void setPipeline(GstElement *pipeline);
    bool isPlaybin3() const;
    static QString labelFromTags(GstTagList *tags, int n);
    static QVariantList toList(const QStringList &labels);
    int applySilent();
    void request(int text, int audio);   // -2 = keep the current track
    void sendSelect(int text, int audio);
    void updateCurrent();

    QPointer<QObject> m_player;
    QPointer<QObject> m_busHelper;
    GstElement *m_pipeline = nullptr;
    QStringList m_labels;          // subtitles
    QStringList m_audioLabels;
    int m_current = -1;
    int m_curAudio = -1;
    // "None" mutes the subtitle overlays instead of deselecting the stream: toggling the TEXT flag
    // during playback rebuilds the video chain and freezes the video.
    bool m_silent = false;

    // playbin3. Only one select-streams request at a time: requests sent in a row freeze playbin3.
    QStringList m_textIds;
    QStringList m_audioIds;
    QStringList m_selectedOther;   // selected streams that are neither text nor audio (video)
    int m_selText = -1;            // streams actually selected by GStreamer
    int m_selAudio = -1;
    int m_wantText = -2;           // requests queued while a selection is in progress (-2 = none)
    int m_wantAudio = -2;
    int m_sentAudio = -1;          // audio stream of the request in progress
    bool m_pending = false;
    bool m_haveSelection = false;  // at least one STREAMS_SELECTED received
    gulong m_deepElementAddedId = 0;
};

#endif
