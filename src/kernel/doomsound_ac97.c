/* KayaOS: Doom ses efektleri -> AC97 (kesintisiz DMA akisi + yazilim mikseri).
 * Doom SFX: DMX formati (8-bit isaretsiz mono, genelde 11025 Hz). 16 kanal,
 * dogrusal interpolasyonla 48 kHz'e yukseltilir, stereo panlama uygulanir. */
#include "doom/doomtype.h"
#include "doom/i_sound.h"
#include "doom/w_wad.h"
#include "doom/z_zone.h"
#include "kernel/driver/audio/ac97.h"

#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

extern void kserial_write(const char *s);

#define MIX_CHANNELS 16

typedef struct {
    const uint8_t *data;   /* 8-bit unsigned PCM (DMX dolgu bayt'lari atilmis) */
    uint32_t len;
    uint32_t rate;
} doom_sfx_t;

typedef struct {
    const doom_sfx_t *sfx;   /* NULL = bos kanal */
    uint32_t pos;            /* 16.16 sabit nokta: kaynak ornek konumu */
    uint32_t step;           /* 16.16: cikis cercevesi basina kaynak ornegi */
    int gain_l, gain_r;      /* 0..254 */
} mix_chan_t;

static mix_chan_t s_ch[MIX_CHANNELS];
static boolean s_use_prefix = true;
static boolean s_inited = false;
static uint32_t s_out_rate = 48000;

static snddevice_t s_devices[] = {
    SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS, SNDDEVICE_AWE32,
};

static void set_gain(mix_chan_t *c, int vol, int sep) {
    if (vol < 0) vol = 0;
    if (vol > 127) vol = 127;
    if (sep < 0) sep = 0;
    if (sep > 254) sep = 254;
    c->gain_l = ((254 - sep) * vol) / 127;
    c->gain_r = (sep * vol) / 127;
}

/* ---- AC97 akis ureticisi: 1024 cerceve (L,R) uretir ---- */
static void mix_producer(int16_t *out, uint32_t frames) {
    for (uint32_t i = 0; i < frames; i++) {
        int32_t l = 0, r = 0;

        for (int c = 0; c < MIX_CHANNELS; c++) {
            mix_chan_t *ch = &s_ch[c];
            const doom_sfx_t *sfx = ch->sfx;
            if (!sfx) continue;

            uint32_t idx = ch->pos >> 16;
            if (idx + 1 >= sfx->len) { ch->sfx = NULL; continue; }

            int32_t s0 = (int32_t)sfx->data[idx] - 128;
            int32_t s1 = (int32_t)sfx->data[idx + 1] - 128;
            int32_t frac = (int32_t)((ch->pos >> 8) & 0xFF);
            int32_t s = s0 * 256 + (s1 - s0) * frac;    /* ~16-bit aralik */

            l += (s * ch->gain_l) >> 8;
            r += (s * ch->gain_r) >> 8;
            ch->pos += ch->step;
        }

        l = (l * 3) >> 2;          /* %75: cok kanalli patlamalarda kirpilmayi azalt */
        r = (r * 3) >> 2;
        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;

        out[i * 2]     = (int16_t)l;
        out[i * 2 + 1] = (int16_t)r;
    }
}

/* ---- Doom ses modulu arayuzu ---- */
static boolean DS_Init(boolean use_sfx_prefix) {
    s_use_prefix = use_sfx_prefix;

    if (!ac97_is_present()) {
        kserial_write("[DOOM] AC97 bulunamadi, ses kapali\n");
        return false;
    }

    ac97_info_t info;
    ac97_get_info(&info);
    s_out_rate = 48000;           /* ac97_stream_start 48 kHz'e ayarlar */

    memset(s_ch, 0, sizeof(s_ch));
    if (!ac97_stream_start(mix_producer)) {
        kserial_write("[DOOM] AC97 akisi baslatilamadi\n");
        return false;
    }

    s_inited = true;
    kserial_write("[DOOM] Ses: AC97 akisi hazir (16 kanal, 48 kHz)\n");
    return true;
}

static void DS_Shutdown(void) {
    ac97_stream_stop();
    memset(s_ch, 0, sizeof(s_ch));
    s_inited = false;
}

static int DS_GetSfxLumpNum(sfxinfo_t *sfx) {
    char namebuf[16];
    if (s_use_prefix) snprintf(namebuf, sizeof(namebuf), "ds%s", sfx->name);
    else              snprintf(namebuf, sizeof(namebuf), "%s", sfx->name);
    return W_CheckNumForName(namebuf);
}

/* DMX ses lump'ini ayristirir; sonucu sfx->driver_data'da onbellekler. */
static const doom_sfx_t *load_sfx(sfxinfo_t *sfx) {
    if (sfx->driver_data) return (const doom_sfx_t *)sfx->driver_data;

    int lump = sfx->lumpnum;
    if (lump < 0) return NULL;

    int lumplen = W_LumpLength(lump);
    const uint8_t *d = (const uint8_t *)W_CacheLumpNum(lump, PU_STATIC);
    if (!d || lumplen < 8 || d[0] != 0x03 || d[1] != 0x00) return NULL;

    uint32_t rate = (uint32_t)d[2] | ((uint32_t)d[3] << 8);
    uint32_t length = (uint32_t)d[4] | ((uint32_t)d[5] << 8) |
                      ((uint32_t)d[6] << 16) | ((uint32_t)d[7] << 24);
    if (length > (uint32_t)lumplen - 8 || length <= 48 || rate == 0) return NULL;

    doom_sfx_t *out = (doom_sfx_t *)malloc(sizeof(doom_sfx_t));
    if (!out) return NULL;
    out->data = d + 8 + 16;       /* DMX ilk/son 16 bayt'i atlar */
    out->len = length - 32;
    out->rate = rate;
    sfx->driver_data = out;
    return out;
}

static void DS_Update(void) {
    ac97_stream_pump();
}

static void DS_UpdateSoundParams(int channel, int vol, int sep) {
    if (channel < 0 || channel >= MIX_CHANNELS) return;
    set_gain(&s_ch[channel], vol, sep);
}

static int DS_StartSound(sfxinfo_t *sfx, int channel, int vol, int sep) {
    if (!s_inited || channel < 0 || channel >= MIX_CHANNELS) return -1;

    const doom_sfx_t *d = load_sfx(sfx);
    if (!d) return -1;

    mix_chan_t *c = &s_ch[channel];
    c->sfx = NULL;
    c->pos = 0;
    c->step = (d->rate << 16) / s_out_rate;
    set_gain(c, vol, sep);
    c->sfx = d;
    return channel;
}

static void DS_StopSound(int channel) {
    if (channel < 0 || channel >= MIX_CHANNELS) return;
    s_ch[channel].sfx = NULL;
}

static boolean DS_SoundIsPlaying(int channel) {
    if (channel < 0 || channel >= MIX_CHANNELS) return false;
    return s_ch[channel].sfx != NULL;
}

sound_module_t DG_sound_module = {
    s_devices,
    sizeof(s_devices) / sizeof(*s_devices),
    DS_Init,
    DS_Shutdown,
    DS_GetSfxLumpNum,
    DS_Update,
    DS_UpdateSoundParams,
    DS_StartSound,
    DS_StopSound,
    DS_SoundIsPlaying,
    NULL,                 /* CacheSounds: ilk calista yuklenir */
};

/* Doom penceresi kapaninca / yeniden acilinca akisi durdur / surdur. */
void doom_audio_suspend(void) {
    if (!s_inited) return;
    memset(s_ch, 0, sizeof(s_ch));
    ac97_stream_stop();
}

void doom_audio_resume(void) {
    if (!s_inited) return;
    ac97_stream_start(mix_producer);
}
