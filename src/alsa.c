/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "alsa.h"
#include <alsa/asoundlib.h>
#include <glib-unix.h>
#include <errno.h>

typedef struct {
    char *card, *pcm;
    snd_ctl_t *ctl;
    snd_pcm_t *playback, *capture;
    GArray *watches;
    GSourceFunc lost;
    gpointer lost_data;
} Alsa;

static gboolean failure(GError **error, const char *operation, int rc)
{
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s：%s", operation, snd_strerror(rc));
    return FALSE;
}
static gboolean ctl_ready(gint fd, GIOCondition condition, gpointer data)
{
    Alsa *a = data;
    gboolean gone = condition & (G_IO_ERR | G_IO_HUP | G_IO_NVAL);
    if (!gone) {
        snd_ctl_event_t *event;
        snd_ctl_event_alloca(&event);
        int rc;
        while ((rc = snd_ctl_read(a->ctl, event)) > 0) {
            if (snd_ctl_event_get_type(event) == SND_CTL_EVENT_ELEM &&
                snd_ctl_event_elem_get_mask(event) == SND_CTL_EVENT_MASK_REMOVE) {
                gone = TRUE;
                break;
            }
        }
        if (rc <= 0 && rc != -EAGAIN) gone = TRUE;
    }
    if (gone) { a->lost(a->lost_data); return G_SOURCE_REMOVE; }
    return G_SOURCE_CONTINUE;
}
static gboolean pcm_ready(gint fd, GIOCondition condition, gpointer data)
{
    Alsa *a = data;
    a->lost(a->lost_data);
    return G_SOURCE_REMOVE;
}
static gboolean watch_fds(Alsa *a, snd_pcm_t *pcm, GError **error)
{
    int count = pcm ? snd_pcm_poll_descriptors_count(pcm) : snd_ctl_poll_descriptors_count(a->ctl);
    if (count <= 0) return failure(error, "音声デバイスの監視を開始できません", count ? count : -ENODEV);
    g_autofree struct pollfd *fds = g_new0(struct pollfd, count);
    int rc = pcm ? snd_pcm_poll_descriptors(pcm, fds, count) : snd_ctl_poll_descriptors(a->ctl, fds, count);
    if (rc < 0) return failure(error, "音声デバイスの監視を開始できません", rc);
    for (int i = 0; i < rc; i++) {
        /* Hostless PCMs must never be watched for normal read/write readiness. */
        GIOCondition events = G_IO_ERR | G_IO_HUP | G_IO_NVAL;
        if (!pcm) events |= G_IO_IN;
        guint id = g_unix_fd_add(fds[i].fd, events, pcm ? pcm_ready : ctl_ready, a);
        g_array_append_val(a->watches, id);
    }
    return TRUE;
}
static void stop(gpointer data)
{
    Alsa *a = data;
    /* Remove watches before closing descriptors to avoid fd reuse. */
    for (guint i = 0; i < a->watches->len; i++) g_source_remove(g_array_index(a->watches, guint, i));
    g_array_set_size(a->watches, 0);
    if (a->capture) { snd_pcm_close(a->capture); a->capture = NULL; }
    if (a->playback) { snd_pcm_close(a->playback); a->playback = NULL; }
}
static void disconnect(gpointer data)
{
    Alsa *a = data;
    stop(a);
    if (a->ctl) { snd_ctl_close(a->ctl); a->ctl = NULL; }
}
static gboolean connect_card(gpointer data, GError **error)
{
    Alsa *a = data;
    int rc = snd_ctl_open(&a->ctl, a->card, SND_CTL_NONBLOCK);
    if (rc < 0) return failure(error, "音声カードを開けません", rc);
    rc = snd_ctl_subscribe_events(a->ctl, 1);
    if (rc < 0) { failure(error, "音声カードを監視できません", rc); disconnect(a); return FALSE; }
    if (!watch_fds(a, NULL, error)) { disconnect(a); return FALSE; }
    return TRUE;
}
static int info_for(Alsa *a, const char *name, snd_ctl_elem_info_t *info)
{
    snd_ctl_elem_info_set_interface(info, SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_info_set_name(info, name);
    return snd_ctl_elem_info(a->ctl, info);
}
static gboolean supported(snd_ctl_elem_type_t type)
{
    return type == SND_CTL_ELEM_TYPE_BOOLEAN || type == SND_CTL_ELEM_TYPE_INTEGER ||
           type == SND_CTL_ELEM_TYPE_INTEGER64 || type == SND_CTL_ELEM_TYPE_ENUMERATED;
}
static GVariant *read_control(gpointer data, const char *name, GError **error)
{
    Alsa *a = data;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_value_t *value;
    snd_ctl_elem_info_alloca(&info);
    snd_ctl_elem_value_alloca(&value);
    int rc = info_for(a, name, info);
    if (rc < 0) { failure(error, name, rc); return NULL; }
    snd_ctl_elem_type_t type = snd_ctl_elem_info_get_type(info);
    if (!supported(type)) { failure(error, name, -EINVAL); return NULL; }
    snd_ctl_elem_value_set_numid(value, snd_ctl_elem_info_get_numid(info));
    rc = snd_ctl_elem_read(a->ctl, value);
    if (rc < 0) { failure(error, name, rc); return NULL; }
    GVariantBuilder values;
    g_variant_builder_init(&values, G_VARIANT_TYPE("ax"));
    for (guint i = 0; i < snd_ctl_elem_info_get_count(info); i++) {
        gint64 v = 0;
        switch (type) {
        case SND_CTL_ELEM_TYPE_BOOLEAN: v = snd_ctl_elem_value_get_boolean(value, i); break;
        case SND_CTL_ELEM_TYPE_INTEGER: v = snd_ctl_elem_value_get_integer(value, i); break;
        case SND_CTL_ELEM_TYPE_INTEGER64: v = snd_ctl_elem_value_get_integer64(value, i); break;
        case SND_CTL_ELEM_TYPE_ENUMERATED: v = snd_ctl_elem_value_get_enumerated(value, i); break;
        default: g_assert_not_reached();
        }
        g_variant_builder_add(&values, "x", v);
    }
    return g_variant_ref_sink(g_variant_builder_end(&values));
}
static gboolean write_control(gpointer data, const char *name, GVariant *values, GError **error)
{
    Alsa *a = data;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_value_t *value;
    snd_ctl_elem_info_alloca(&info);
    snd_ctl_elem_value_alloca(&value);
    int rc = info_for(a, name, info);
    if (rc < 0) return failure(error, name, rc);
    snd_ctl_elem_type_t type = snd_ctl_elem_info_get_type(info);
    if (!supported(type) || g_variant_n_children(values) != snd_ctl_elem_info_get_count(info))
        return failure(error, name, -EINVAL);
    snd_ctl_elem_value_set_numid(value, snd_ctl_elem_info_get_numid(info));
    for (guint i = 0; i < snd_ctl_elem_info_get_count(info); i++) {
        gint64 v;
        g_variant_get_child(values, i, "x", &v);
        switch (type) {
        case SND_CTL_ELEM_TYPE_BOOLEAN: snd_ctl_elem_value_set_boolean(value, i, v); break;
        case SND_CTL_ELEM_TYPE_INTEGER: snd_ctl_elem_value_set_integer(value, i, v); break;
        case SND_CTL_ELEM_TYPE_INTEGER64: snd_ctl_elem_value_set_integer64(value, i, v); break;
        case SND_CTL_ELEM_TYPE_ENUMERATED: snd_ctl_elem_value_set_enumerated(value, i, v); break;
        default: g_assert_not_reached();
        }
    }
    rc = snd_ctl_elem_write(a->ctl, value);
    return rc >= 0 || failure(error, name, rc);
}
static gboolean set_control(gpointer data, const char *name, const char *choice, long v, GError **error)
{
    Alsa *a = data;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_info_alloca(&info);
    int rc = info_for(a, name, info);
    if (rc < 0) return failure(error, name, rc);
    snd_ctl_elem_type_t type = snd_ctl_elem_info_get_type(info);
    if (choice) {
        if (type != SND_CTL_ELEM_TYPE_ENUMERATED) return failure(error, name, -EINVAL);
        gboolean found = FALSE;
        guint items = snd_ctl_elem_info_get_items(info);
        for (guint i = 0; i < items; i++) {
            snd_ctl_elem_info_set_item(info, i);
            rc = snd_ctl_elem_info(a->ctl, info);
            if (rc < 0) return failure(error, name, rc);
            if (g_str_equal(snd_ctl_elem_info_get_item_name(info), choice)) { v = i; found = TRUE; break; }
        }
        if (!found) return failure(error, name, -EINVAL);
    } else if ((type == SND_CTL_ELEM_TYPE_INTEGER &&
                (v < snd_ctl_elem_info_get_min(info) || v > snd_ctl_elem_info_get_max(info))) ||
               (type == SND_CTL_ELEM_TYPE_BOOLEAN && v != 0 && v != 1) ||
               (type != SND_CTL_ELEM_TYPE_INTEGER && type != SND_CTL_ELEM_TYPE_BOOLEAN)) {
        return failure(error, name, -EINVAL);
    }
    GVariantBuilder values;
    g_variant_builder_init(&values, G_VARIANT_TYPE("ax"));
    for (guint i = 0; i < snd_ctl_elem_info_get_count(info); i++) g_variant_builder_add(&values, "x", (gint64)v);
    g_autoptr(GVariant) value = g_variant_ref_sink(g_variant_builder_end(&values));
    return write_control(a, name, value, error);
}
static gboolean configure(snd_pcm_t *pcm, GError **error)
{
    snd_pcm_hw_params_t *params;
    snd_pcm_hw_params_alloca(&params);
    int rc;
    unsigned int rate = 8000;
    if ((rc = snd_pcm_hw_params_any(pcm, params)) < 0 ||
        (rc = snd_pcm_hw_params_set_access(pcm, params, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0 ||
        (rc = snd_pcm_hw_params_set_format(pcm, params, SND_PCM_FORMAT_S16_LE)) < 0 ||
        (rc = snd_pcm_hw_params_set_channels(pcm, params, 1)) < 0 ||
        (rc = snd_pcm_hw_params_set_rate(pcm, params, rate, 0)) < 0 ||
        (rc = snd_pcm_hw_params(pcm, params)) < 0)
        return failure(error, "通話PCMを設定できません", rc);
    /* Hostless: the DSP carries the audio and nothing is written or read. ALSA refuses
     * to start an empty playback stream (EPIPE) unless the stop threshold is the
     * boundary, which also keeps either stream from stopping on an xrun. */
    snd_pcm_sw_params_t *sw;
    snd_pcm_sw_params_alloca(&sw);
    snd_pcm_uframes_t boundary;
    if ((rc = snd_pcm_sw_params_current(pcm, sw)) < 0 ||
        (rc = snd_pcm_sw_params_get_boundary(sw, &boundary)) < 0 ||
        (rc = snd_pcm_sw_params_set_stop_threshold(pcm, sw, boundary)) < 0 ||
        (rc = snd_pcm_sw_params(pcm, sw)) < 0)
        return failure(error, "通話PCMを設定できません", rc);
    return TRUE;
}
static gboolean start(gpointer data, GError **error)
{
    Alsa *a = data;
    int rc;
    if ((rc = snd_pcm_open(&a->playback, a->pcm, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK)) < 0 ||
        (rc = snd_pcm_open(&a->capture, a->pcm, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK)) < 0)
        return failure(error, "通話PCMを開けません", rc);
    if (!configure(a->playback, error) || !configure(a->capture, error)) return FALSE;
    if ((rc = snd_pcm_prepare(a->playback)) < 0 || (rc = snd_pcm_prepare(a->capture)) < 0 ||
        (rc = snd_pcm_start(a->playback)) < 0 || (rc = snd_pcm_start(a->capture)) < 0)
        return failure(error, "通話PCMを開始できません", rc);
    return watch_fds(a, a->playback, error) && watch_fds(a, a->capture, error);
}
/* Only the service reports failures, once per availability transition. */
static void quiet_alsa(const char *file, int line, const char *function, int err, const char *fmt, ...)
{
}
AudioBackend *alsa_backend_new(const char *card, const char *pcm, GSourceFunc lost, gpointer data)
{
    snd_lib_error_set_handler(quiet_alsa);
    Alsa *a = g_new0(Alsa, 1);
    a->card = g_strdup(card);
    a->pcm = g_strdup(pcm);
    a->lost = lost;
    a->lost_data = data;
    a->watches = g_array_new(FALSE, FALSE, sizeof(guint));
    AudioBackend *b = g_new0(AudioBackend, 1);
    *b = (AudioBackend) { a, connect_card, disconnect, read_control, write_control, set_control, start, stop };
    return b;
}
void alsa_backend_free(AudioBackend *b)
{
    Alsa *a = b->data;
    disconnect(a);
    g_array_unref(a->watches);
    g_free(a->card);
    g_free(a->pcm);
    g_free(a);
    g_free(b);
}
