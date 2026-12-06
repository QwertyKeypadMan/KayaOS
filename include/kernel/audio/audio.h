#ifndef KAYAOS_AUDIO_H
#define KAYAOS_AUDIO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "kernel/driver/audio/ac97.h"

/* =========================================================================
 * RIFF/WAVE HEADER STRUCTURES
 * ========================================================================= */
typedef struct {
    char     riff_id[4];        /* "RIFF" */
    uint32_t file_size;         /* Toplam dosya boyutu - 8 */
    char     wave_id[4];        /* "WAVE" */
} __attribute__((packed)) wav_riff_header_t;

typedef struct {
    char     chunk_id[4];       /* "fmt " */
    uint32_t chunk_size;        /* Format blogu boyutu (genelde 16) */
    uint16_t audio_format;      /* 1 = PCM */
    uint16_t num_channels;      /* 1 = Mono, 2 = Stereo */
    uint32_t sample_rate;       /* Ornekleme frekansi (Hz) */
    uint32_t byte_rate;         /* sample_rate * num_channels * bits_per_sample / 8 */
    uint16_t block_align;       /* num_channels * bits_per_sample / 8 */
    uint16_t bits_per_sample;   /* 8, 16, 24, 32 */
} __attribute__((packed)) wav_fmt_chunk_t;

typedef struct {
    char     chunk_id[4];       /* "data" */
    uint32_t chunk_size;        /* PCM veri boyutu */
} __attribute__((packed)) wav_data_chunk_t;

typedef struct {
    uint16_t channels;
    uint32_t sample_rate;
    uint16_t bits_per_sample;
    const uint8_t *pcm_data;
    size_t data_size;
    uint32_t duration_ms;
} wav_info_t;

/* =========================================================================
 * AUDIO SUBSYSTEM API
 * ========================================================================= */
void audio_init(void);

/* WAV Oynatma */
bool audio_parse_wav(const void *buffer, size_t size, wav_info_t *out_info);
bool audio_play_wav_buffer(const void *buffer, size_t size);
bool audio_play_wav_file(const char *path);

/* Basit Ton / Bip Uretimi */
void audio_beep(uint32_t freq_hz, uint32_t duration_ms, uint8_t volume_pct);

/* Genel Ses Kontrolleri */
void audio_set_volume(uint8_t master_pct, uint8_t pcm_pct);
void audio_stop(void);
bool audio_is_playing(void);

#endif /* KAYAOS_AUDIO_H */
