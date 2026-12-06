#include "kernel/audio/audio.h"
#include "kernel/driver/audio/ac97.h"
#include "kernel/assets.h"
#include "kernel/ramfs.h"
#include "kernel/vfs.h"
#include "kernel/kstring.h"

extern void kprintf(const char *fmt, ...);
extern void *kmalloc(size_t size);
extern void kfree(void *ptr);

void audio_init(void) {
    kprintf("[Audio] Audio Subsystem initialized.\n");
}

bool audio_parse_wav(const void *buffer, size_t size, wav_info_t *out_info) {
    if (!buffer || size < 44 || !out_info) return false;

    const uint8_t *ptr = (const uint8_t *)buffer;

    /* RIFF basligi kontrolu */
    if (ptr[0] != 'R' || ptr[1] != 'I' || ptr[2] != 'F' || ptr[3] != 'F') {
        return false;
    }
    if (ptr[8] != 'W' || ptr[9] != 'A' || ptr[10] != 'V' || ptr[11] != 'E') {
        return false;
    }

    size_t offset = 12;
    bool found_fmt = false;
    bool found_data = false;

    wav_fmt_chunk_t fmt = {0};
    const uint8_t *pcm_ptr = NULL;
    uint32_t data_len = 0;

    /* Chunk taramasi (fmt, data ve diger chunk'lari atlayarak bul) */
    while (offset + 8 <= size) {
        char chunk_id[5];
        chunk_id[0] = ptr[offset];
        chunk_id[1] = ptr[offset + 1];
        chunk_id[2] = ptr[offset + 2];
        chunk_id[3] = ptr[offset + 3];
        chunk_id[4] = '\0';

        uint32_t chunk_size = *(const uint32_t *)(ptr + offset + 4);
        offset += 8;

        if (k_streq(chunk_id, "fmt ")) {
            if (chunk_size >= 16 && offset + 16 <= size) {
                fmt.audio_format    = *(const uint16_t *)(ptr + offset + 0);
                fmt.num_channels    = *(const uint16_t *)(ptr + offset + 2);
                fmt.sample_rate     = *(const uint32_t *)(ptr + offset + 4);
                fmt.byte_rate       = *(const uint32_t *)(ptr + offset + 8);
                fmt.block_align     = *(const uint16_t *)(ptr + offset + 12);
                fmt.bits_per_sample = *(const uint16_t *)(ptr + offset + 14);
                found_fmt = true;
            }
        } else if (k_streq(chunk_id, "data")) {
            pcm_ptr = ptr + offset;
            data_len = chunk_size;
            if (offset + data_len > size) {
                data_len = (uint32_t)(size - offset);
            }
            found_data = true;
            break;
        }

        offset += chunk_size;
        /* Word align (Tek baytli chunklar 2 bayta hizalanir) */
        if (chunk_size & 1) offset++;
    }

    if (!found_fmt || !found_data || !pcm_ptr || data_len == 0) {
        return false;
    }

    /* Sadece PCM (1) formati desteklenir */
    if (fmt.audio_format != 1) {
        kprintf("[Audio] Error: Non-PCM WAV format (%u) not supported!\n", fmt.audio_format);
        return false;
    }

    out_info->channels = fmt.num_channels;
    out_info->sample_rate = fmt.sample_rate;
    out_info->bits_per_sample = fmt.bits_per_sample;
    out_info->pcm_data = pcm_ptr;
    out_info->data_size = data_len;

    uint32_t bytes_per_sec = fmt.sample_rate * fmt.num_channels * (fmt.bits_per_sample / 8);
    if (bytes_per_sec > 0) {
        out_info->duration_ms = (uint32_t)(((uint64_t)data_len * 1000) / bytes_per_sec);
    } else {
        out_info->duration_ms = 0;
    }

    return true;
}

bool audio_play_wav_buffer(const void *buffer, size_t size) {
    if (!buffer || size == 0) return false;

    wav_info_t info;
    if (!audio_parse_wav(buffer, size, &info)) {
        kprintf("[Audio] Error: Invalid WAV file format.\n");
        return false;
    }

    kprintf("[Audio] Playing WAV: %uHz, %u-ch, %u-bit, Size: %u bytes (%u ms)\n",
            info.sample_rate, info.channels, info.bits_per_sample, 
            (uint32_t)info.data_size, info.duration_ms);

    return ac97_play_pcm(info.pcm_data, info.data_size, info.sample_rate, 
                         (uint8_t)info.channels, (uint8_t)info.bits_per_sample);
}

bool audio_play_wav_file(const char *path) {
    if (!path || path[0] == '\0') return false;

    /* 1. Gömülü Varlıklar (Assets) içinde ara */
    const char *asset_name = path;
    if (asset_name[0] == '/') asset_name++;
    
    const asset_t *asset = asset_find(asset_name);
    if (asset && asset->data && asset->size > 0) {
        kprintf("[Audio] Found audio asset: %s (%u bytes)\n", asset_name, (uint32_t)asset->size);
        return audio_play_wav_buffer(asset->data, asset->size);
    }

    /* 2. RAMFS içinde ara */
    int node_id = ramfs_resolve(ramfs_root(), path);
    if (node_id >= 0) {
        const ramfs_node_t *node = ramfs_get(node_id);
        if (node && node->type == RAMFS_NODE_FILE && node->size > 0) {
            return audio_play_wav_buffer(node->data, node->size);
        }
    }

    /* 3. VFS / Disk üzerinden oku */
    int fd = vfs_open(path, 0);
    if (fd >= 0) {
        vfs_stat_t st;
        if (vfs_stat(path, &st) == 0 && st.size > 0) {
            uint8_t *file_buf = (uint8_t *)kmalloc(st.size);
            if (file_buf) {
                int bytes_read = vfs_read(fd, file_buf, st.size);
                vfs_close(fd);
                if (bytes_read > 0) {
                    bool res = audio_play_wav_buffer(file_buf, bytes_read);
                    kfree(file_buf);
                    return res;
                }
                kfree(file_buf);
            }
        }
        vfs_close(fd);
    }

    kprintf("[Audio] Error: File '%s' not found!\n", path);
    return false;
}

void audio_beep(uint32_t freq_hz, uint32_t duration_ms, uint8_t volume_pct) {
    ac97_beep(freq_hz, duration_ms, volume_pct);
}

void audio_set_volume(uint8_t master_pct, uint8_t pcm_pct) {
    ac97_set_volume(master_pct, pcm_pct);
}

void audio_stop(void) {
    ac97_stop();
}

bool audio_is_playing(void) {
    return ac97_is_playing();
}
