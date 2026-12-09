#ifndef KAYAOS_AC97_H
#define KAYAOS_AC97_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "kernel/pci/pci.h"

/* =========================================================================
 * AC97 MIXER REGISTER OFFSETS (NAMBAR - I/O Space)
 * ========================================================================= */
#define AC97_MIXER_RESET             0x00
#define AC97_MIXER_MASTER_VOL        0x02
#define AC97_MIXER_HEADPHONE_VOL     0x04
#define AC97_MIXER_MONO_VOL          0x06
#define AC97_MIXER_BEEP_VOL          0x0A
#define AC97_MIXER_PHONE_VOL         0x0C
#define AC97_MIXER_MIC_VOL           0x0E
#define AC97_MIXER_LINEIN_VOL        0x10
#define AC97_MIXER_CD_VOL            0x12
#define AC97_MIXER_VIDEO_VOL         0x14
#define AC97_MIXER_AUX_VOL           0x16
#define AC97_MIXER_PCM_OUT_VOL       0x18
#define AC97_MIXER_RECORD_SELECT     0x1A
#define AC97_MIXER_RECORD_GAIN       0x1C
#define AC97_MIXER_POWERDOWN_CTRL    0x26
#define AC97_MIXER_EXT_AUDIO_ID      0x28
#define AC97_MIXER_EXT_AUDIO_CTRL    0x2A
#define AC97_MIXER_PCM_FRONT_DAC_RATE 0x2C
#define AC97_MIXER_PCM_SURR_DAC_RATE 0x2E
#define AC97_MIXER_PCM_LFE_DAC_RATE  0x30
#define AC97_MIXER_PCM_LR_ADC_RATE   0x32
#define AC97_MIXER_VENDOR_ID1        0x7C
#define AC97_MIXER_VENDOR_ID2        0x7E

/* =========================================================================
 * AC97 BUS MASTER REGISTER OFFSETS (NABMBAR - I/O Space)
 * ========================================================================= */
#define AC97_NABM_PI_BASE            0x00  /* PCM In Channel */
#define AC97_NABM_PO_BASE            0x10  /* PCM Out Channel */
#define AC97_NABM_MC_BASE            0x20  /* Mic In Channel */

/* PCM Out Offsets (Relative to AC97_NABM_PO_BASE) */
#define AC97_PO_BDBAR                (AC97_NABM_PO_BASE + 0x00) /* 32-bit: Buffer Descriptor Base Address */
#define AC97_PO_CIV                  (AC97_NABM_PO_BASE + 0x04) /* 8-bit: Current Index Value (0-31) */
#define AC97_PO_LVI                  (AC97_NABM_PO_BASE + 0x05) /* 8-bit: Last Valid Index (0-31) */
#define AC97_PO_SR                   (AC97_NABM_PO_BASE + 0x06) /* 16-bit: Status Register */
#define AC97_PO_PICB                 (AC97_NABM_PO_BASE + 0x08) /* 16-bit: Position in Current Buffer */
#define AC97_PO_PIV                  (AC97_NABM_PO_BASE + 0x0A) /* 8-bit: Prefetched Index Value */
#define AC97_PO_CR                   (AC97_NABM_PO_BASE + 0x0B) /* 8-bit: Control Register */

#define AC97_GLOB_CNT                0x2C  /* 32-bit: Global Control */
#define AC97_GLOB_STA                0x30  /* 32-bit: Global Status */

/* Status Register (SR) Flags */
#define AC97_SR_DCH                  (1 << 0)  /* DMA Controller Halted */
#define AC97_SR_CELV                 (1 << 1)  /* Current Equals Last Valid */
#define AC97_SR_LVBCI                (1 << 2)  /* Last Valid Buffer Completion Interrupt */
#define AC97_SR_BCIS                 (1 << 3)  /* Buffer Completion Interrupt Status */
#define AC97_SR_FIFOE                (1 << 4)  /* FIFO Error */

/* Control Register (CR) Flags */
#define AC97_CR_RPBM                 (1 << 0)  /* Run/Pause Bus Master (1=Run, 0=Pause) */
#define AC97_CR_RR                   (1 << 1)  /* Reset Registers */
#define AC97_CR_LVBIE                (1 << 2)  /* Last Valid Buffer Interrupt Enable */
#define AC97_CR_IOCE                 (1 << 3)  /* Interrupt On Completion Enable */
#define AC97_CR_FEIE                 (1 << 4)  /* FIFO Error Interrupt Enable */

/* =========================================================================
 * BUFFER DESCRIPTOR LIST (BDL) DEFINITIONS
 * ========================================================================= */
#define AC97_BDL_ENTRIES             32
#define AC97_BDL_BUFFER_SAMPLES      2048  /* 2048 16-bit stereo samples = 4096 bytes per chunk */
#define AC97_BDL_BUFFER_BYTES        (AC97_BDL_BUFFER_SAMPLES * 2)

#define AC97_BDL_FLAG_IOC            (1 << 15) /* Interrupt On Completion */
#define AC97_BDL_FLAG_BUP            (1 << 14) /* Buffer Underrun Policy */

typedef struct {
    uint32_t paddr;       /* Physical 32-bit address of buffer */
    uint16_t length;      /* Number of samples (words: bytes / 2) */
    uint16_t flags;       /* Flags (IOC, BUP) */
} __attribute__((packed)) ac97_bdl_entry_t;

/* =========================================================================
 * DRIVER STATUS & API
 * ========================================================================= */
typedef struct {
    bool present;
    bool playing;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t nambar;
    uint16_t nabmbar;
    uint32_t sample_rate;
    uint8_t master_volume; /* 0 - 100% */
    uint8_t pcm_volume;    /* 0 - 100% */
    bool vra_supported;
    uint32_t queued_bytes;
    uint32_t total_samples_played;
} ac97_info_t;

/* Sürücü Yaşam Döngüsü ve Kayıt */
void ac97_driver_register(void);
int  ac97_init(pci_device_t *dev);
bool ac97_is_present(void);

/* Ses Kontrol Fonksiyonları */
void ac97_set_volume(uint8_t master_pct, uint8_t pcm_pct);
bool ac97_set_sample_rate(uint32_t rate);
void ac97_get_info(ac97_info_t *out_info);

/* Oynatma ve Akış API */
bool ac97_play_pcm(const void *pcm_data, size_t size_bytes, uint32_t sample_rate, uint8_t channels, uint8_t bits);
bool ac97_write_stream(const void *data, size_t size_bytes);
void ac97_stop(void);
bool ac97_is_playing(void);
void ac97_poll(void);

/* Kesintisiz akis modu (oyun/mikser icin dusuk gecikme): surucu DMA'yi surekli
 * calistirir, her tampon bittikce uretici (producer) cagrilir.
 * Cikis: 16-bit isaretli stereo, araya girmeli (L,R,L,R...), `frames` cerceve. */
typedef void (*ac97_producer_t)(int16_t *stereo_out, uint32_t frames);
bool ac97_stream_start(ac97_producer_t producer);
void ac97_stream_stop(void);
void ac97_stream_pump(void);   /* sik sik cagrilmali (ana dongu, bekleme dongusu...) */

/* Dahili Bip/Ton Sentezleyici */
void ac97_beep(uint32_t freq_hz, uint32_t duration_ms, uint8_t volume_pct);

#endif /* KAYAOS_AC97_H */
