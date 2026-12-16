// SPDX-FileCopyrightText: 2026 Stéphane COLIN
//
// SPDX-License-Identifier: BSD-3-Clause

#include "declarativemediastreams.h"

#include <QMediaObject>
#include <QMediaService>
#include <QLocale>
#include <QTimer>
#include <QLoggingCategory>
#include <cstring>
#include <private/qgstreamermessage_p.h>

Q_LOGGING_CATEGORY(lcMediaStreams, "org.sailfishos.gallery.mediastreams", QtWarningMsg)

static const guint GstPlayFlagText = 0x4;

// With subtitles enabled, playsink inserts a subtitle overlay (videoconvert + textoverlay)
// in front of droideglsink, and the converter allocates its output from the pool proposed
// by the sink, which is limited to 2 buffers. On a flushing seek the renderer still holds
// one buffer and the sink the other one, so the converter blocks in
// gst_buffer_pool_acquire_buffer() while the seek waits for its streaming thread:
// the whole UI freezes. Raise the maximum proposed by the video sink.
static const guint SinkPoolMaxBuffers = 6;

static GstPadProbeReturn sinkAllocationProbe(GstPad *, GstPadProbeInfo *info, gpointer)
{
    if (!(GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_PULL)) // sink answer only
        return GST_PAD_PROBE_OK;
    GstQuery *query = GST_PAD_PROBE_INFO_QUERY(info);
    if (!query || GST_QUERY_TYPE(query) != GST_QUERY_ALLOCATION)
        return GST_PAD_PROBE_OK;
    const guint count = gst_query_get_n_allocation_pools(query);
    for (guint i = 0; i < count; ++i) {
        GstBufferPool *pool = nullptr;
        guint size = 0, min = 0, max = 0;
        gst_query_parse_nth_allocation_pool(query, i, &pool, &size, &min, &max);
        if (max != 0 && max < SinkPoolMaxBuffers) {
            gst_query_set_nth_allocation_pool(query, i, pool, size, min, SinkPoolMaxBuffers);
            qCDebug(lcMediaStreams) << "video sink pool" << max << "->" << SinkPoolMaxBuffers << "buffers";
        }
        if (pool)
            gst_object_unref(pool);
    }
    return GST_PAD_PROBE_OK;
}

static void hookVideoSink(GstElement *element)
{
    GstElementFactory *factory = gst_element_get_factory(element);
    if (!factory || std::strcmp(gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)), "droideglsink") != 0)
        return;
    if (g_object_get_data(G_OBJECT(element), "sailfish-gallery-pool-probe"))
        return;
    if (GstPad *pad = gst_element_get_static_pad(element, "sink")) {
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM, sinkAllocationProbe, nullptr, nullptr);
        g_object_set_data(G_OBJECT(element), "sailfish-gallery-pool-probe", GINT_TO_POINTER(1));
        gst_object_unref(pad);
    }
}

static void onDeepElementAdded(GstBin *, GstBin *, GstElement *element, gpointer)
{
    hookVideoSink(element);
}

static void hookExistingVideoSinks(GstElement *pipeline)
{
    GstIterator *it = gst_bin_iterate_recurse(GST_BIN(pipeline));
    GValue item = G_VALUE_INIT;
    while (gst_iterator_next(it, &item) == GST_ITERATOR_OK) {
        hookVideoSink(GST_ELEMENT(g_value_get_object(&item)));
        g_value_reset(&item);
    }
    g_value_unset(&item);
    gst_iterator_free(it);
}

DeclarativeMediaStreams::DeclarativeMediaStreams(QObject *parent)
    : QObject(parent)
{
}

DeclarativeMediaStreams::~DeclarativeMediaStreams()
{
    detach();
}

void DeclarativeMediaStreams::setPlayer(QObject *player)
{
    if (player == m_player)
        return;
    detach();
    m_player = player;
    emit playerChanged();
    // the Qt media service is created lazily
    QTimer::singleShot(0, this, &DeclarativeMediaStreams::attach);
}

void DeclarativeMediaStreams::attach()
{
    if (!m_player || m_busHelper)
        return;
    QMediaObject *mediaObject = qobject_cast<QMediaObject *>(m_player->property("mediaObject").value<QObject *>());
    QMediaService *service = mediaObject ? mediaObject->service() : nullptr;
    if (!service) {
        QTimer::singleShot(500, this, &DeclarativeMediaStreams::attach);
        return;
    }
    // QGstreamerPlayerService -> QGstreamerPlayerSession -> QGstreamerBusHelper (libqgsttools_p)
    const auto helpers = service->findChildren<QGstreamerBusHelper *>();
    if (helpers.isEmpty()) {
        qCWarning(lcMediaStreams) << "No GStreamer bus under" << service->metaObject()->className();
        return;
    }
    m_busHelper = helpers.first();
    static_cast<QGstreamerBusHelper *>(m_busHelper.data())->installMessageFilter(this);
}

void DeclarativeMediaStreams::detach()
{
    if (m_busHelper)
        static_cast<QGstreamerBusHelper *>(m_busHelper.data())->removeMessageFilter(this);
    m_busHelper = nullptr;
    setPipeline(nullptr);
}

void DeclarativeMediaStreams::setPipeline(GstElement *pipeline)
{
    if (pipeline == m_pipeline)
        return;
    if (m_pipeline) {
        if (m_deepElementAddedId)
            g_signal_handler_disconnect(m_pipeline, m_deepElementAddedId);
        m_deepElementAddedId = 0;
        gst_object_unref(m_pipeline);
    }
    m_pipeline = pipeline ? GST_ELEMENT(gst_object_ref(pipeline)) : nullptr;
    if (m_pipeline && GST_IS_BIN(m_pipeline)) {
        m_deepElementAddedId = g_signal_connect(m_pipeline, "deep-element-added",
                                                G_CALLBACK(onDeepElementAdded), nullptr);
        hookExistingVideoSinks(m_pipeline);
    }
    m_labels.clear();
    m_audioLabels.clear();
    m_textIds.clear();
    m_audioIds.clear();
    m_selectedOther.clear();
    m_selText = -1;
    m_selAudio = -1;
    m_wantText = -2;
    m_wantAudio = -2;
    m_sentAudio = -1;
    m_pending = false;
    m_haveSelection = false;
    m_silent = false;
    m_current = -1;
    m_curAudio = -1;
    emit readyChanged();
    emit tracksChanged();
    emit currentTextChanged();
    emit currentAudioChanged();
    if (m_pipeline)
        refresh();
}

bool DeclarativeMediaStreams::isPlaybin3() const
{
    return m_pipeline && !g_object_class_find_property(G_OBJECT_GET_CLASS(m_pipeline), "current-text");
}

static QString channelsSuffix(GstCaps *caps)
{
    if (!caps || gst_caps_get_size(caps) == 0)
        return QString();
    gint channels = 0;
    if (!gst_structure_get_int(gst_caps_get_structure(caps, 0), "channels", &channels) || channels <= 0)
        return QString();
    switch (channels) {
    case 1:
        //: Suffix of an audio track label, mono audio
        //% " (mono)"
        return qtTrId("components_gallery-la-audio-mono");
    case 2:
        //: Suffix of an audio track label, stereo audio
        //% " (stereo)"
        return qtTrId("components_gallery-la-audio-stereo");
    case 6:
        return QStringLiteral(" (5.1)");
    case 8:
        return QStringLiteral(" (7.1)");
    default:
        //: Suffix of an audio track label, %n is the number of audio channels
        //% " (%n channels)"
        return qtTrId("components_gallery-la-audio-channels", channels);
    }
}

bool DeclarativeMediaStreams::processBusMessage(const QGstreamerMessage &message)
{
    GstMessage *msg = message.rawMessage();
    if (!msg || !GST_MESSAGE_SRC(msg))
        return false;

    if (!m_pipeline) {
        // the top-level element is the playbin of the player
        GstObject *top = GST_OBJECT(gst_object_ref(GST_MESSAGE_SRC(msg)));
        while (GstObject *parent = gst_object_get_parent(top)) {
            gst_object_unref(top);
            top = parent;
        }
        if (g_str_has_prefix(G_OBJECT_TYPE_NAME(top), "GstPlayBin"))
            setPipeline(GST_ELEMENT(top));
        gst_object_unref(top);
    }

    switch (GST_MESSAGE_TYPE(msg)) {
    case GST_MESSAGE_STREAM_COLLECTION: {   // playbin3
        GstStreamCollection *collection = nullptr;
        gst_message_parse_stream_collection(msg, &collection);
        if (collection) {
            m_textIds.clear();
            m_labels.clear();
            m_audioIds.clear();
            m_audioLabels.clear();
            for (guint i = 0; i < gst_stream_collection_get_size(collection); ++i) {
                GstStream *stream = gst_stream_collection_get_stream(collection, i);
                const GstStreamType type = gst_stream_get_stream_type(stream);
                const bool text = type & GST_STREAM_TYPE_TEXT;
                const bool audio = type & GST_STREAM_TYPE_AUDIO;
                if (!text && !audio)
                    continue;
                GstTagList *tags = gst_stream_get_tags(stream);
                if (text) {
                    m_textIds << QString::fromUtf8(gst_stream_get_stream_id(stream));
                    m_labels << labelFromTags(tags, m_labels.size() + 1);
                } else {
                    m_audioIds << QString::fromUtf8(gst_stream_get_stream_id(stream));
                    GstCaps *caps = gst_stream_get_caps(stream);
                    m_audioLabels << labelFromTags(tags, m_audioLabels.size() + 1) + channelsSuffix(caps);
                    if (caps)
                        gst_caps_unref(caps);
                }
                if (tags)
                    gst_tag_list_unref(tags);
            }
            gst_object_unref(collection);
            qCDebug(lcMediaStreams) << "Audio tracks" << m_audioLabels << "subtitle tracks" << m_labels;
            emit tracksChanged();
        }
        break;
    }
    case GST_MESSAGE_STREAMS_SELECTED: {   // playbin3
        GstStreamCollection *collection = nullptr;
        gst_message_parse_streams_selected(msg, &collection);
        m_selectedOther.clear();
        int text = -1;
        int audio = -1;
        for (guint i = 0; i < gst_message_streams_selected_get_size(msg); ++i) {
            GstStream *stream = gst_message_streams_selected_get_stream(msg, i);
            const QString id = QString::fromUtf8(gst_stream_get_stream_id(stream));
            const GstStreamType type = gst_stream_get_stream_type(stream);
            if (type & GST_STREAM_TYPE_TEXT)
                text = m_textIds.indexOf(id);
            else if (type & GST_STREAM_TYPE_AUDIO)
                audio = m_audioIds.indexOf(id);
            else
                m_selectedOther << id;
            gst_object_unref(stream);
        }
        if (collection)
            gst_object_unref(collection);
        m_selText = text;
        m_selAudio = audio;
        m_haveSelection = true;
        m_pending = false;
        qCDebug(lcMediaStreams) << "Selected audio" << audio << "subtitles" << text;
        if (m_silent)
            applySilent();
        const int wantText = m_wantText;
        const int wantAudio = m_wantAudio;
        m_wantText = m_wantAudio = -2;
        if ((wantText >= 0 && wantText != m_selText) || (wantAudio >= 0 && wantAudio != m_selAudio)) {
            QTimer::singleShot(0, this, [this, wantText, wantAudio]() {
                sendSelect(wantText >= 0 ? wantText : m_selText, wantAudio >= 0 ? wantAudio : m_selAudio);
            });
        }
        updateCurrent();
        break;
    }
    case GST_MESSAGE_STATE_CHANGED:
    case GST_MESSAGE_ASYNC_DONE:
    case GST_MESSAGE_TAG:
        if (m_pipeline && GST_MESSAGE_SRC(msg) == GST_OBJECT(m_pipeline)) {
            if (!isPlaybin3())
                QTimer::singleShot(0, this, &DeclarativeMediaStreams::refresh);
            else if (m_silent && GST_MESSAGE_TYPE(msg) != GST_MESSAGE_TAG)
                QTimer::singleShot(0, this, [this]() { applySilent(); });
        }
        break;
    default:
        break;
    }
    return false;   // never consume the message, Qt handles it as usual
}

QString DeclarativeMediaStreams::labelFromTags(GstTagList *tags, int n)
{
    QString language;
    QString title;
    gchar *value = nullptr;
    if (tags && gst_tag_list_get_string(tags, GST_TAG_LANGUAGE_CODE, &value)) {
        language = QString::fromUtf8(value);
        g_free(value);
        // ISO 639-2 codes that are not a language
        if (language == QLatin1String("und") || language == QLatin1String("zxx") || language == QLatin1String("mis"))
            language.clear();
        const QLocale locale(language);
        if (!language.isEmpty() && locale.language() != QLocale::C) {
            const QString name = locale.nativeLanguageName();
            if (!name.isEmpty())
                language = name.left(1).toUpper() + name.mid(1);
        }
    }
    if (tags && gst_tag_list_get_string(tags, GST_TAG_TITLE, &value)) {
        title = QString::fromUtf8(value);
        g_free(value);
    }
    if (!language.isEmpty() && !title.isEmpty())
        return language + QStringLiteral(" — ") + title;
    if (!language.isEmpty() || !title.isEmpty())
        return language + title;
    //: Label of an audio or subtitle track without language nor title, %1 is the track number
    //% "Track %1"
    return qtTrId("components_gallery-la-track-number").arg(n);
}

QVariantList DeclarativeMediaStreams::toList(const QStringList &labels)
{
    QVariantList list;
    for (int i = 0; i < labels.size(); ++i)
        list << QVariantMap { { QStringLiteral("index"), i }, { QStringLiteral("label"), labels.at(i) } };
    return list;
}

// playbin: n-text / n-audio / get-*-tags / current-* / flags
void DeclarativeMediaStreams::refresh()
{
    if (!m_pipeline || isPlaybin3())
        return;
    gint textCount = 0, text = -1, audioCount = 0, audio = -1;
    guint flags = 0;
    g_object_get(m_pipeline, "n-text", &textCount, "current-text", &text, "n-audio", &audioCount,
                 "current-audio", &audio, "flags", &flags, NULL);
    QStringList labels;
    QStringList audioLabels;
    for (int i = 0; i < textCount; ++i) {
        GstTagList *tags = nullptr;
        g_signal_emit_by_name(m_pipeline, "get-text-tags", i, &tags);
        labels << labelFromTags(tags, i + 1);
        if (tags)
            gst_tag_list_unref(tags);
    }
    for (int i = 0; i < audioCount; ++i) {
        GstTagList *tags = nullptr;
        g_signal_emit_by_name(m_pipeline, "get-audio-tags", i, &tags);
        audioLabels << labelFromTags(tags, i + 1);
        if (tags)
            gst_tag_list_unref(tags);
    }
    if (labels != m_labels || audioLabels != m_audioLabels) {
        m_labels = labels;
        m_audioLabels = audioLabels;
        emit tracksChanged();
    }
    if (m_silent)
        applySilent();   // the text chain may have been rebuilt
    const int effectiveText = !m_silent && (flags & GstPlayFlagText) && text >= 0 && text < textCount ? text : -1;
    if (effectiveText != m_current) {
        m_current = effectiveText;
        emit currentTextChanged();
    }
    const int effectiveAudio = audio >= 0 && audio < audioCount ? audio : -1;
    if (effectiveAudio != m_curAudio) {
        m_curAudio = effectiveAudio;
        emit currentAudioChanged();
    }
}

QString DeclarativeMediaStreams::currentTextLabel() const
{
    if (m_current >= 0 && m_current < m_labels.size())
        return m_labels.at(m_current);
    //: No subtitles shown
    //% "None"
    return qtTrId("components_gallery-la-subtitles-none");
}

QString DeclarativeMediaStreams::currentAudioLabel() const
{
    return m_curAudio >= 0 && m_curAudio < m_audioLabels.size() ? m_audioLabels.at(m_curAudio) : QString();
}

void DeclarativeMediaStreams::selectText(int index)
{
    if (!m_pipeline)
        return;
    if (index >= m_labels.size())
        index = -1;

    if (isPlaybin3()) {
        // None <-> track only mutes or unmutes the overlays, the stream stays selected
        m_silent = index < 0;
        applySilent();
        if (index >= 0 && index != m_selText)
            request(index, -2);
        updateCurrent();
        return;
    }

    // Never toggle the TEXT flag during playback: playsink rebuilds the video chain, buffers are
    // dropped and the video freezes. "None" mutes the overlays instead.
    guint flags = 0;
    gint current = -1;
    g_object_get(m_pipeline, "flags", &flags, "current-text", &current, NULL);
    if (index < 0) {
        m_silent = true;
    } else {
        if (current != index)
            g_object_set(m_pipeline, "current-text", index, NULL);
        if (!(flags & GstPlayFlagText))
            g_object_set(m_pipeline, "flags", flags | GstPlayFlagText, NULL);
        m_silent = false;
    }
    applySilent();
    refresh();
}

void DeclarativeMediaStreams::selectAudio(int index)
{
    if (!m_pipeline || index < 0 || index >= m_audioLabels.size())
        return;
    if (isPlaybin3()) {
        if (index != m_selAudio || m_pending)
            request(-2, index);
        return;
    }
    g_object_set(m_pipeline, "current-audio", index, NULL);
    refresh();
}

void DeclarativeMediaStreams::request(int text, int audio)
{
    if (m_pending) {
        if (text != -2)
            m_wantText = text;
        if (audio != -2)
            m_wantAudio = audio;
        return;
    }
    sendSelect(text == -2 ? m_selText : text, audio == -2 ? m_selAudio : audio);
}

void DeclarativeMediaStreams::sendSelect(int text, int audio)
{
    if (!m_pipeline)
        return;
    if (!m_haveSelection) {
        // without the current video selection the video stream would be deselected
        qCWarning(lcMediaStreams) << "Current stream selection unknown, track change ignored";
        return;
    }
    if (text == m_selText && audio == m_selAudio)
        return;
    GList *ids = nullptr;
    for (const QString &id : m_selectedOther)
        ids = g_list_append(ids, g_strdup(id.toUtf8().constData()));
    if (audio >= 0 && audio < m_audioIds.size())
        ids = g_list_append(ids, g_strdup(m_audioIds.at(audio).toUtf8().constData()));
    if (text >= 0 && text < m_textIds.size())
        ids = g_list_append(ids, g_strdup(m_textIds.at(text).toUtf8().constData()));
    m_pending = true;
    m_sentAudio = audio;
    qCDebug(lcMediaStreams) << "select-streams audio" << audio << "subtitles" << text;
    gst_element_send_event(m_pipeline, gst_event_new_select_streams(ids));
    g_list_free_full(ids, g_free);
    // safety net in case GStreamer never confirms the selection
    QTimer::singleShot(3000, this, [this]() {
        if (m_pending) {
            qCWarning(lcMediaStreams) << "Stream selection not confirmed within 3 s";
            m_pending = false;
        }
    });
}

void DeclarativeMediaStreams::updateCurrent()
{
    const int effectiveText = m_silent ? -1 : m_selText;
    if (effectiveText != m_current) {
        m_current = effectiveText;
        emit currentTextChanged();
    }
    if (m_selAudio != m_curAudio) {
        m_curAudio = m_selAudio;
        emit currentAudioChanged();
    }
}

// Sets the silent property on the subtitle overlay elements, returns how many were found
int DeclarativeMediaStreams::applySilent()
{
    if (!m_pipeline || !GST_IS_BIN(m_pipeline))
        return 0;
    int count = 0;
    GstIterator *it = gst_bin_iterate_recurse(GST_BIN(m_pipeline));
    GValue item = G_VALUE_INIT;
    bool done = false;
    while (!done) {
        switch (gst_iterator_next(it, &item)) {
        case GST_ITERATOR_OK: {
            GstElement *element = GST_ELEMENT(g_value_get_object(&item));
            if (strstr(G_OBJECT_TYPE_NAME(element), "Overlay")
                    && g_object_class_find_property(G_OBJECT_GET_CLASS(element), "silent")) {
                g_object_set(element, "silent", m_silent ? TRUE : FALSE, NULL);
                ++count;
            }
            g_value_reset(&item);
            break;
        }
        case GST_ITERATOR_RESYNC:
            gst_iterator_resync(it);
            count = 0;
            break;
        default:
            done = true;
            break;
        }
    }
    g_value_unset(&item);
    gst_iterator_free(it);
    return count;
}

void DeclarativeMediaStreams::nextText()
{
    if (m_labels.isEmpty())
        return;
    selectText(m_current + 1 < m_labels.size() ? m_current + 1 : -1);
}

void DeclarativeMediaStreams::nextAudio()
{
    if (m_audioLabels.size() < 2)
        return;
    // while a selection is in progress, start from the requested track so that taps add up
    const int from = !m_pending ? m_curAudio : (m_wantAudio >= 0 ? m_wantAudio : m_sentAudio);
    selectAudio(from + 1 < m_audioLabels.size() ? from + 1 : 0);
}
