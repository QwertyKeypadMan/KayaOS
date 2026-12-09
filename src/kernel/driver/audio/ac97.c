#include "kernel/driver/audio/ac97.h"
#include "kernel/driver/driver.h"
#include "kernel/driver/driver_registry.h"
#include "kernel/pci/pci.h"
#include "kernel/io.h"
#include "kernel/kstring.h"

extern void kprintf(const char *fmt, ...);
extern void *kmalloc_aligned(size_t size, size_t alignment);
extern void *kmalloc(size_t size);
extern void kfree(void *ptr);

/* =========================================================================
 * AC97 SURUCU DURUM VE VERI YAPILARI
 * ========================================================================= */

#define AC97_QUEUE_CAPACITY (256 * 1024) /* 256 KB PCM ses kuyrugu */

typedef struct {
    bool initialized;
    bool is_playing;

    uint8_t bus;
    uint8_t dev_num;
    uint8_t func;

    uint16_t vendor_id;
    uint16_t device_id;

    uint16_t nambar;   /* BAR0: Native Audio Mixer Base Address (I/O) */
    uint16_t nabmbar;  /* BAR1: Native Audio Bus Master Base Address (I/O) */

    uint32_t sample_rate;
    bool vra_supported;

    uint8_t master_volume; /* 0-100% */
    uint8_t pcm_volume;    /* 0-100% */

    /* BDL ve DMA Tamponlari */
    ac97_bdl_entry_t *bdl_table;     /* 32 * 8 = 256 bayt (16-byte aligned) */
    uint8_t *dma_buffers[AC97_BDL_ENTRIES]; /* Her biri AC97_BDL_BUFFER_BYTES (4096B) */

    uint8_t current_fill_idx;        /* En son doldurulan BDL indeksi */
    uint8_t last_valid_idx;          /* Donanima bildirilen LVI */

    /* PCM Akis Kuyrugu */
    uint8_t *pcm_queue;
    size_t queue_read_pos;
    size_t queue_write_pos;
    size_t queue_count;

    uint32_t total_samples_played;
} ac97_state_t;

static ac97_state_t g_ac97 = {0};

/* Kesintisiz akis modu durumu (ayrintilar dosyanin sonundaki bolumde) */
static ac97_producer_t g_stream_cb = NULL;
static bool g_stream_running = false;

/* =========================================================================
 * I/O YARDIMCI FONKSIYONLARI
 * ========================================================================= */

static inline uint16_t ac97_mixer_read(uint8_t reg) {
    if (!g_ac97.nambar) return 0;
    return inw(g_ac97.nambar + reg);
}

static inline void ac97_mixer_write(uint8_t reg, uint16_t val) {
    if (!g_ac97.nambar) return;
    outw(g_ac97.nambar + reg, val);
}

static inline uint8_t ac97_bm_read8(uint8_t reg) {
    if (!g_ac97.nabmbar) return 0;
    return inb(g_ac97.nabmbar + reg);
}

static inline void ac97_bm_write8(uint8_t reg, uint8_t val) {
    if (!g_ac97.nabmbar) return;
    outb(g_ac97.nabmbar + reg, val);
}

static inline uint16_t ac97_bm_read16(uint8_t reg) {
    if (!g_ac97.nabmbar) return 0;
    return inw(g_ac97.nabmbar + reg);
}

static inline void ac97_bm_write16(uint8_t reg, uint16_t val) {
    if (!g_ac97.nabmbar) return;
    outw(g_ac97.nabmbar + reg, val);
}

static inline uint32_t ac97_bm_read32(uint8_t reg) {
    if (!g_ac97.nabmbar) return 0;
    return inl(g_ac97.nabmbar + reg);
}

static inline void ac97_bm_write32(uint8_t reg, uint32_t val) {
    if (!g_ac97.nabmbar) return;
    outl(g_ac97.nabmbar + reg, val);
}

/* =========================================================================
 * SES SEVIYESI VE ORNEKLEME HIZI HESAPLAMALARI
 * ========================================================================= */

/**
 * 0-100% yuzdelik ses seviyesini AC97 dB attenuation (zayiflatma) degerine cevirir.
 * AC97'de 0x00 = 0dB (Maksimum ses), 0x1F/0x3F = En dusuk ses, 0x8000 = Mute.
 */
void ac97_set_volume(uint8_t master_pct, uint8_t pcm_pct) {
    if (!g_ac97.initialized) return;

    if (master_pct > 100) master_pct = 100;
    if (pcm_pct > 100) pcm_pct = 100;

    g_ac97.master_volume = master_pct;
    g_ac97.pcm_volume = pcm_pct;

    /* Master Volume: 6-bit per channel (0-63) */
    uint16_t master_reg;
    if (master_pct == 0) {
        master_reg = 0x8000; /* Mute */
    } else {
        uint8_t atten = (uint8_t)((100 - master_pct) * 63 / 100);
        master_reg = ((uint16_t)atten << 8) | (uint16_t)atten;
    }
    ac97_mixer_write(AC97_MIXER_MASTER_VOL, master_reg);
    ac97_mixer_write(AC97_MIXER_HEADPHONE_VOL, master_reg);

    /* PCM Out Volume: 5-bit per channel (0-31) */
    uint16_t pcm_reg;
    if (pcm_pct == 0) {
        pcm_reg = 0x8000; /* Mute */
    } else {
        uint8_t atten = (uint8_t)((100 - pcm_pct) * 31 / 100);
        pcm_reg = ((uint16_t)atten << 8) | (uint16_t)atten;
    }
    ac97_mixer_write(AC97_MIXER_PCM_OUT_VOL, pcm_reg);
}

/**
 * DAC ornekleme hizini ayarlar (VRA destekleniyorsa).
 */
bool ac97_set_sample_rate(uint32_t rate) {
    if (!g_ac97.initialized) return false;

    if (!g_ac97.vra_supported) {
        g_ac97.sample_rate = 48000; /* Standart sabit 48kHz */
        return (rate == 48000);
    }

    ac97_mixer_write(AC97_MIXER_PCM_FRONT_DAC_RATE, (uint16_t)rate);
    uint16_t actual_rate = ac97_mixer_read(AC97_MIXER_PCM_FRONT_DAC_RATE);

    if (actual_rate > 0) {
        g_ac97.sample_rate = actual_rate;
        return true;
    }

    g_ac97.sample_rate = 48000;
    return false;
}

/* =========================================================================
 * BDL & DMA KANAL YONETIMI
 * ========================================================================= */

static void ac97_reset_bus_master(void) {
    /* PCM Out kanalini resetle */
    ac97_bm_write8(AC97_PO_CR, AC97_CR_RR);
    for (volatile int i = 0; i < 10000; i++) {
        if ((ac97_bm_read8(AC97_PO_CR) & AC97_CR_RR) == 0) break;
    }

    /* Durum yazmacindaki tum gecmis bayraklari temizle */
    ac97_bm_write16(AC97_PO_SR, AC97_SR_LVBCI | AC97_SR_BCIS | AC97_SR_FIFOE | AC97_SR_CELV);
}

static void ac97_fill_bdl_slot(uint8_t slot) {
    if (slot >= AC97_BDL_ENTRIES) return;

    uint8_t *dst = g_ac97.dma_buffers[slot];
    size_t to_copy = AC97_BDL_BUFFER_BYTES;

    if (g_ac97.queue_count >= to_copy) {
        /* Kuyruktan tam tampon kopyala */
        for (size_t i = 0; i < to_copy; i++) {
            dst[i] = g_ac97.pcm_queue[g_ac97.queue_read_pos];
            g_ac97.queue_read_pos = (g_ac97.queue_read_pos + 1) % AC97_QUEUE_CAPACITY;
        }
        g_ac97.queue_count -= to_copy;
        g_ac97.total_samples_played += (to_copy / 4);
    } else if (g_ac97.queue_count > 0) {
        /* Kalan kismi kopyala, gerisini sessizlik (0) ile doldur */
        size_t available = g_ac97.queue_count;
        for (size_t i = 0; i < available; i++) {
            dst[i] = g_ac97.pcm_queue[g_ac97.queue_read_pos];
            g_ac97.queue_read_pos = (g_ac97.queue_read_pos + 1) % AC97_QUEUE_CAPACITY;
        }
        for (size_t i = available; i < to_copy; i++) {
            dst[i] = 0;
        }
        g_ac97.queue_count = 0;
        g_ac97.total_samples_played += (available / 4);
    } else {
        /* Kuyruk bos -> Sessizlik doldur */
        k_memset(dst, 0, to_copy);
    }

    /* BDL girdisini guncelle (length = word sayisi = bayt / 2) */
    g_ac97.bdl_table[slot].paddr = (uint32_t)(uintptr_t)dst;
    g_ac97.bdl_table[slot].length = (uint16_t)(AC97_BDL_BUFFER_BYTES / 2);
    g_ac97.bdl_table[slot].flags = AC97_BDL_FLAG_IOC;
}

/* =========================================================================
 * DRIVER PROBE & INIT
 * ========================================================================= */

static int ac97_probe_device(pci_device_t *dev) {
    if (!dev) return -1;

    /* 1. Class: Multimedia (0x04), Subclass: Audio (0x01) */
    if (dev->class_code == 0x04 && dev->subclass == 0x01) {
        return 0;
    }

    /* 2. Bilinen AC97 Vendor/Device ID listesi (Intel ICH, AMD, Ensoniq, Realtek vs.) */
    if (dev->vendor_id == 0x8086) {
        /* Intel 82801 (ICH, ICH0, ICH2, ICH3, ICH4, ICH5, ICH6, ICH7) */
        if (dev->device_id == 0x2415 || dev->device_id == 0x2425 || 
            dev->device_id == 0x2445 || dev->device_id == 0x2485 ||
            dev->device_id == 0x24C5 || dev->device_id == 0x24D5 ||
            dev->device_id == 0x266E || dev->device_id == 0x7195) {
            return 0;
        }
    } else if (dev->vendor_id == 0x1022 && dev->device_id == 0x746D) {
        /* AMD 8111 AC97 */
        return 0;
    } else if (dev->vendor_id == 0x1274 && (dev->device_id == 0x1371 || dev->device_id == 0x5880)) {
        /* Ensoniq ES1371/ES1373 */
        return 0;
    }

    return -1;
}

int ac97_init(pci_device_t *dev) {
    if (!dev) return -1;

    kprintf("\n[AC97] Initializing AC97 Audio Controller...\n");

    /* PCI Bus Mastering ve I/O port erisimini ac */
    uint16_t pci_cmd = pci_read_config16(dev->bus, dev->device, dev->function, 0x04);
    pci_cmd |= 0x0005; /* Bit 0: I/O Space Enable, Bit 2: Bus Master Enable */
    pci_write_config16(dev->bus, dev->device, dev->function, 0x04, pci_cmd);

    /* BAR0 (NAMBAR) ve BAR1 (NABMBAR) I/O adreslerini dogrudan PCI config'ten oku */
    uint32_t b0 = pci_read_config32(dev->bus, dev->device, dev->function, 0x10);
    uint32_t b1 = pci_read_config32(dev->bus, dev->device, dev->function, 0x14);
    
    g_ac97.nambar = (uint16_t)(b0 & 0xFFFC);
    g_ac97.nabmbar = (uint16_t)(b1 & 0xFFFC);

    if (!g_ac97.nambar || !g_ac97.nabmbar) {
        pci_bar_t bar0, bar1;
        if (pci_get_bar(dev, 0, &bar0)) g_ac97.nambar = (uint16_t)bar0.base_address;
        if (pci_get_bar(dev, 1, &bar1)) g_ac97.nabmbar = (uint16_t)bar1.base_address;
    }

    if (!g_ac97.nambar || !g_ac97.nabmbar) {
        kprintf("[AC97] Error: Invalid NAMBAR (0x%x) or NABMBAR (0x%x)\n", g_ac97.nambar, g_ac97.nabmbar);
        return -2;
    }

    g_ac97.bus = dev->bus;
    g_ac97.dev_num = dev->device;
    g_ac97.func = dev->function;
    g_ac97.vendor_id = dev->vendor_id;
    g_ac97.device_id = dev->device_id;

    kprintf("[AC97] Ports -> NAMBAR (Mixer): 0x%04X, NABMBAR (BusMaster): 0x%04X\n", 
            g_ac97.nambar, g_ac97.nabmbar);

    /* 1. Codec Reset */
    ac97_mixer_write(AC97_MIXER_RESET, 0x0000);
    for (volatile int i = 0; i < 5000; i++) { io_wait(); }

    /* 2. VRA (Variable Rate Audio) Kontrolu */
    uint16_t ext_id = ac97_mixer_read(AC97_MIXER_EXT_AUDIO_ID);
    if (ext_id & 0x0001) {
        /* VRA Destekleniyor -> Etkinlestir */
        ac97_mixer_write(AC97_MIXER_EXT_AUDIO_CTRL, 0x0001);
        g_ac97.vra_supported = true;
        kprintf("[AC97] Variable Rate Audio (VRA) is supported & enabled.\n");
    } else {
        g_ac97.vra_supported = false;
        kprintf("[AC97] Fixed 48kHz Audio Codec.\n");
    }

    /* 3. Varsayilan Ses ve Ornekleme Hizi */
    g_ac97.sample_rate = 48000;
    if (g_ac97.vra_supported) {
        ac97_set_sample_rate(48000);
    }

    /* 4. DMA Bellek Tahsisleri */
    /* BDL Tablosu (32 * 8 = 256B, 16-byte hizali) */
    g_ac97.bdl_table = (ac97_bdl_entry_t *)kmalloc_aligned(sizeof(ac97_bdl_entry_t) * AC97_BDL_ENTRIES, 16);
    if (!g_ac97.bdl_table) {
        kprintf("[AC97] Error: Failed to allocate BDL table!\n");
        return -3;
    }

    /* 32 Adet DMA Tamponu */
    for (int i = 0; i < AC97_BDL_ENTRIES; i++) {
        g_ac97.dma_buffers[i] = (uint8_t *)kmalloc_aligned(AC97_BDL_BUFFER_BYTES, 16);
        if (!g_ac97.dma_buffers[i]) {
            kprintf("[AC97] Error: Failed to allocate DMA buffer %d!\n", i);
            return -4;
        }
        k_memset(g_ac97.dma_buffers[i], 0, AC97_BDL_BUFFER_BYTES);

        g_ac97.bdl_table[i].paddr = (uint32_t)(uintptr_t)g_ac97.dma_buffers[i];
        g_ac97.bdl_table[i].length = (uint16_t)(AC97_BDL_BUFFER_BYTES / 2);
        g_ac97.bdl_table[i].flags = AC97_BDL_FLAG_IOC;
    }

    /* PCM Kuyrugu Tahsisi */
    g_ac97.pcm_queue = (uint8_t *)kmalloc(AC97_QUEUE_CAPACITY);
    if (!g_ac97.pcm_queue) {
        kprintf("[AC97] Error: Failed to allocate PCM queue!\n");
        return -5;
    }
    g_ac97.queue_read_pos = 0;
    g_ac97.queue_write_pos = 0;
    g_ac97.queue_count = 0;
    g_ac97.current_fill_idx = 0;
    g_ac97.last_valid_idx = 0;
    g_ac97.is_playing = false;

    /* 5. Bus Master Reset ve BDBAR Yukleme */
    ac97_reset_bus_master();

    /* BDL tablosunun fiziksel adresini yukle */
    uint32_t bdl_phys = (uint32_t)(uintptr_t)g_ac97.bdl_table;
    ac97_bm_write32(AC97_PO_BDBAR, bdl_phys);

    g_ac97.initialized = true;

    /* Varsayilan Ses Seviyesi: %90 */
    ac97_set_volume(90, 90);

    kprintf("[AC97] Audio Subsystem ready. (SampleRate=%uHz, MasterVol=90%%)\n", g_ac97.sample_rate);
    return 0;
}

/* =========================================================================
 * DRIVER MANAGER ENTEGRASYONU & PCI OTOMATİK BAŞLATMA
 * ========================================================================= */

static driver_t g_ac97_driver = {
    .name                 = "AC97 Audio Controller Driver",
    .version              = "1.0.0",
    .author               = "KayaOS Team",
    
    .supported_vendor_id  = PCI_ANY_ID,
    .supported_device_id  = PCI_ANY_ID,
    .supported_class_code = 0x04, /* Multimedia */
    .supported_subclass   = 0x01, /* Audio */
    
    .priority             = 180,
    
    .probe                = ac97_probe_device,
    .init                 = ac97_init,
    .shutdown             = NULL,
    .remove               = NULL
};

void ac97_driver_register(void) {
    driver_register(&g_ac97_driver);

    /* 1. Kayıtlı PCI cihazları arasında AC97 ara ve doğrudan başlat */
    int count = pci_get_device_count();
    for (int i = 0; i < count; i++) {
        pci_device_t *dev = pci_get_device(i);
        if (dev && ac97_probe_device(dev) == 0) {
            kprintf("[AC97] Found matching device on Bus %d Dev %d Func %d (Vendor: 0x%04X, Dev: 0x%04X)\n",
                    dev->bus, dev->device, dev->function, dev->vendor_id, dev->device_id);
            if (ac97_init(dev) == 0) {
                dev->driver = &g_ac97_driver;
                return;
            }
        }
    }

    /* 2. Sınıf kodu (0x04:0x01) ile doğrudan arama fallback'i */
    pci_device_t *audio_dev = pci_find_device_by_class(0x04, 0x01);
    if (audio_dev && !g_ac97.initialized) {
        kprintf("[AC97] Audio device found by class 0x04:0x01\n");
        if (ac97_init(audio_dev) == 0) {
            audio_dev->driver = &g_ac97_driver;
            return;
        }
    }

    /* 3. Bilinen Intel AC97 (0x8086:0x2415) ile doğrudan arama fallback'i */
    pci_device_t *intel_dev = pci_find_device(0x8086, 0x2415);
    if (intel_dev && !g_ac97.initialized) {
        kprintf("[AC97] Intel AC97 device found (0x8086:0x2415)\n");
        if (ac97_init(intel_dev) == 0) {
            intel_dev->driver = &g_ac97_driver;
            return;
        }
    }
}

bool ac97_is_present(void) {
    return g_ac97.initialized;
}

void ac97_get_info(ac97_info_t *out_info) {
    if (!out_info) return;

    out_info->present = g_ac97.initialized;
    out_info->playing = g_ac97.is_playing;
    out_info->vendor_id = g_ac97.vendor_id;
    out_info->device_id = g_ac97.device_id;
    out_info->nambar = g_ac97.nambar;
    out_info->nabmbar = g_ac97.nabmbar;
    out_info->sample_rate = g_ac97.sample_rate;
    out_info->master_volume = g_ac97.master_volume;
    out_info->pcm_volume = g_ac97.pcm_volume;
    out_info->vra_supported = g_ac97.vra_supported;
    out_info->queued_bytes = (uint32_t)g_ac97.queue_count;
    out_info->total_samples_played = g_ac97.total_samples_played;
}

/* =========================================================================
 * OYNATMA, AKIS VE POLLING MOTORU
 * ========================================================================= */

bool ac97_write_stream(const void *data, size_t size_bytes) {
    if (!g_ac97.initialized || !data || size_bytes == 0) return false;
    if (g_stream_cb) return false; /* akis modu aktifken kuyruk kullanilamaz */

    const uint8_t *src = (const uint8_t *)data;
    size_t space_left = AC97_QUEUE_CAPACITY - g_ac97.queue_count;
    if (size_bytes > space_left) {
        size_bytes = space_left;
    }

    if (size_bytes == 0) return false;

    for (size_t i = 0; i < size_bytes; i++) {
        g_ac97.pcm_queue[g_ac97.queue_write_pos] = src[i];
        g_ac97.queue_write_pos = (g_ac97.queue_write_pos + 1) % AC97_QUEUE_CAPACITY;
    }
    g_ac97.queue_count += size_bytes;

    /* Eger oynatılmıyorsa DMA'yı baslat */
    if (!g_ac97.is_playing && g_ac97.queue_count > 0) {
        /* Ilk tamponlari doldur */
        uint8_t start_civ = ac97_bm_read8(AC97_PO_CIV);
        g_ac97.current_fill_idx = start_civ;

        /* En az 4 tampon veya kuyruk bitene kadar doldur */
        for (int i = 0; i < 4; i++) {
            uint8_t slot = (start_civ + i) % AC97_BDL_ENTRIES;
            ac97_fill_bdl_slot(slot);
            g_ac97.last_valid_idx = slot;
        }

        ac97_bm_write8(AC97_PO_LVI, g_ac97.last_valid_idx);
        
        /* DMA Run bitini aktif et */
        uint8_t cr = ac97_bm_read8(AC97_PO_CR);
        ac97_bm_write8(AC97_PO_CR, cr | AC97_CR_RPBM | AC97_CR_IOCE);

        g_ac97.is_playing = true;
    }

    return true;
}

bool ac97_play_pcm(const void *pcm_data, size_t size_bytes, uint32_t sample_rate, uint8_t channels, uint8_t bits) {
    if (!g_ac97.initialized || !pcm_data || size_bytes == 0) return false;

    /* Ornekleme hizini ayarla */
    if (sample_rate != g_ac97.sample_rate) {
        ac97_set_sample_rate(sample_rate);
    }

    /* Eger ses formati 16-bit Stereo ise dogrudan akisa yaz */
    if (channels == 2 && bits == 16) {
        return ac97_write_stream(pcm_data, size_bytes);
    }

    /* Format Donusumu (Mono -> Stereo, 8-bit -> 16-bit) */
    if (channels == 1 && bits == 16) {
        /* Mono 16-bit -> Stereo 16-bit */
        size_t sample_count = size_bytes / 2;
        const int16_t *src = (const int16_t *)pcm_data;
        
        /* Gecici tamponla donustur */
        int16_t *stereo_buf = (int16_t *)kmalloc(sample_count * 4);
        if (!stereo_buf) return false;

        for (size_t i = 0; i < sample_count; i++) {
            stereo_buf[i * 2]     = src[i];
            stereo_buf[i * 2 + 1] = src[i];
        }

        bool res = ac97_write_stream(stereo_buf, sample_count * 4);
        kfree(stereo_buf);
        return res;
    } else if (channels == 1 && bits == 8) {
        /* Mono 8-bit unsigned -> Stereo 16-bit signed */
        const uint8_t *src = (const uint8_t *)pcm_data;
        int16_t *stereo_buf = (int16_t *)kmalloc(size_bytes * 4);
        if (!stereo_buf) return false;

        for (size_t i = 0; i < size_bytes; i++) {
            int16_t sample16 = (int16_t)(((int)src[i] - 128) << 8);
            stereo_buf[i * 2]     = sample16;
            stereo_buf[i * 2 + 1] = sample16;
        }

        bool res = ac97_write_stream(stereo_buf, size_bytes * 4);
        kfree(stereo_buf);
        return res;
    } else if (channels == 2 && bits == 8) {
        /* Stereo 8-bit unsigned -> Stereo 16-bit signed */
        size_t sample_pairs = size_bytes / 2;
        const uint8_t *src = (const uint8_t *)pcm_data;
        int16_t *stereo_buf = (int16_t *)kmalloc(sample_pairs * 4);
        if (!stereo_buf) return false;

        for (size_t i = 0; i < sample_pairs; i++) {
            stereo_buf[i * 2]     = (int16_t)(((int)src[i * 2]     - 128) << 8);
            stereo_buf[i * 2 + 1] = (int16_t)(((int)src[i * 2 + 1] - 128) << 8);
        }

        bool res = ac97_write_stream(stereo_buf, sample_pairs * 4);
        kfree(stereo_buf);
        return res;
    }

    return false;
}

void ac97_stop(void) {
    if (!g_ac97.initialized) return;

    /* DMA'yi durdur */
    uint8_t cr = ac97_bm_read8(AC97_PO_CR);
    ac97_bm_write8(AC97_PO_CR, cr & ~AC97_CR_RPBM);

    /* Kuyrugu sifirla */
    g_ac97.queue_read_pos = 0;
    g_ac97.queue_write_pos = 0;
    g_ac97.queue_count = 0;
    g_ac97.is_playing = false;

    /* Tamponlari temizle */
    for (int i = 0; i < AC97_BDL_ENTRIES; i++) {
        k_memset(g_ac97.dma_buffers[i], 0, AC97_BDL_BUFFER_BYTES);
    }
}

bool ac97_is_playing(void) {
    return g_ac97.is_playing;
}

/* =========================================================================
 * KESINTISIZ AKIS MODU
 * DMA surekli calisir; donanimin onunde hep AC97_STREAM_AHEAD tampon hazir
 * tutulur. Her tampon 1024 cerceve = 48kHz'de ~21ms.
 * Gecikme ~ AHEAD * 21ms; kucuk deger = daha az gecikme, buyuk deger = takilmaya
 * karsi daha guvenli. Pompa her ~20ms'de bir cagrilirsa 4 idealdir.
 * ========================================================================= */
#define AC97_STREAM_AHEAD 4
#define AC97_STREAM_MAX_FILL_PER_PUMP 8

static void ac97_stream_fill_slot(uint8_t slot) {
    int16_t *dst = (int16_t *)g_ac97.dma_buffers[slot];
    g_stream_cb(dst, AC97_BDL_BUFFER_BYTES / 4);
    g_ac97.bdl_table[slot].paddr = (uint32_t)(uintptr_t)dst;
    g_ac97.bdl_table[slot].length = (uint16_t)(AC97_BDL_BUFFER_BYTES / 2);
    g_ac97.bdl_table[slot].flags = 0;
}

static void ac97_stream_restart(void) {
    ac97_bm_write8(AC97_PO_CR, 0);
    ac97_reset_bus_master();
    ac97_bm_write32(AC97_PO_BDBAR, (uint32_t)(uintptr_t)g_ac97.bdl_table);

    for (int i = 0; i < AC97_STREAM_AHEAD; i++) {
        ac97_stream_fill_slot((uint8_t)i);
    }
    g_ac97.last_valid_idx = AC97_STREAM_AHEAD - 1;
    ac97_bm_write8(AC97_PO_LVI, g_ac97.last_valid_idx);
    ac97_bm_write8(AC97_PO_CR, AC97_CR_RPBM);

    g_ac97.is_playing = true;
    g_stream_running = true;
}

bool ac97_stream_start(ac97_producer_t producer) {
    if (!g_ac97.initialized || !producer) return false;
    if (g_ac97.is_playing) ac97_stop();
    if (g_ac97.sample_rate != 48000) ac97_set_sample_rate(48000);
    g_stream_cb = producer;
    ac97_stream_restart();
    return true;
}

void ac97_stream_stop(void) {
    if (!g_stream_cb) return;
    g_stream_cb = NULL;
    g_stream_running = false;
    if (!g_ac97.initialized) return;
    ac97_bm_write8(AC97_PO_CR, 0);
    ac97_reset_bus_master();
    g_ac97.is_playing = false;
    for (int i = 0; i < AC97_BDL_ENTRIES; i++) {
        k_memset(g_ac97.dma_buffers[i], 0, AC97_BDL_BUFFER_BYTES);
    }
}

void ac97_stream_pump(void) {
    if (!g_stream_cb || !g_ac97.initialized) return;
    if (!g_stream_running) { ac97_stream_restart(); return; }

    uint16_t sr = ac97_bm_read16(AC97_PO_SR);
    uint8_t civ = ac97_bm_read8(AC97_PO_CIV);

    if (sr & (AC97_SR_BCIS | AC97_SR_LVBCI | AC97_SR_FIFOE)) {
        ac97_bm_write16(AC97_PO_SR, sr & (AC97_SR_BCIS | AC97_SR_LVBCI | AC97_SR_FIFOE));
    }

    /* DMA sonuna kadar calip durdu (takilma): tamamen yeniden baslat. */
    if (sr & AC97_SR_DCH) {
        ac97_stream_restart();
        return;
    }

    uint8_t lvi = g_ac97.last_valid_idx;
    uint8_t ahead = (uint8_t)((lvi - civ) & (AC97_BDL_ENTRIES - 1));
    int filled = 0;

    while (ahead < AC97_STREAM_AHEAD && filled < AC97_STREAM_MAX_FILL_PER_PUMP) {
        uint8_t slot = (uint8_t)((lvi + 1) & (AC97_BDL_ENTRIES - 1));
        ac97_stream_fill_slot(slot);
        lvi = slot;
        ahead++;
        filled++;
    }

    if (filled) {
        g_ac97.last_valid_idx = lvi;
        ac97_bm_write8(AC97_PO_LVI, lvi);
    }
}

void ac97_poll(void) {
    if (g_stream_cb) { ac97_stream_pump(); return; }
    if (!g_ac97.initialized || !g_ac97.is_playing) return;

    uint8_t civ = ac97_bm_read8(AC97_PO_CIV);
    uint16_t sr = ac97_bm_read16(AC97_PO_SR);

    /* Tamamlanan kesme bayraklarini temizle */
    if (sr & (AC97_SR_BCIS | AC97_SR_LVBCI | AC97_SR_FIFOE)) {
        ac97_bm_write16(AC97_PO_SR, sr & (AC97_SR_BCIS | AC97_SR_LVBCI | AC97_SR_FIFOE));
    }

    /* Kuyrukta veri varsa ve LVI ilerletilebiliyorsa yeni tamponlar ekle */
    if (g_ac97.queue_count > 0) {
        /* CIV ile LVI arasindaki mesafeyi kontrol et */
        uint8_t current_lvi = g_ac97.last_valid_idx;
        uint8_t ahead = (current_lvi >= civ) ? (current_lvi - civ) : (AC97_BDL_ENTRIES - (civ - current_lvi));

        /* Donanima en az 6 tampon ilerisi sagla */
        while (ahead < 8 && g_ac97.queue_count > 0) {
            uint8_t next_slot = (current_lvi + 1) % AC97_BDL_ENTRIES;
            ac97_fill_bdl_slot(next_slot);
            current_lvi = next_slot;
            ahead++;
        }

        if (current_lvi != g_ac97.last_valid_idx) {
            g_ac97.last_valid_idx = current_lvi;
            ac97_bm_write8(AC97_PO_LVI, g_ac97.last_valid_idx);
        }
    } else {
        /* Kuyruk bosaldi. Donanim son tampona ulasti mi? */
        if ((sr & AC97_SR_CELV) || (sr & AC97_SR_DCH)) {
            /* Tum veriler calindi */
            ac97_stop();
        }
    }
}

/* =========================================================================
 * BEEP / TON SENTEZLEYICI (HIZLI INTEGER TABANLI SINUS MOTORU)
 * ========================================================================= */

/* 256 elemanli Sinus Tablosu (0..255 aci = 0..2*PI, genlik -32767..+32767) */
static const int16_t g_sin_table_256[256] = {
        0,   804,  1607,  2410,  3211,  4011,  4807,  5601,
     6392,  7179,  7961,  8739,  9511, 10278, 11038, 11792,
    12539, 13278, 14009, 14732, 15446, 16150, 16845, 17530,
    18204, 18867, 19519, 20159, 20787, 21402, 22004, 22594,
    23169, 23731, 24278, 24811, 25329, 25831, 26318, 26789,
    27244, 27683, 28105, 28509, 28897, 29267, 29619, 29954,
    30272, 30571, 30851, 31113, 31356, 31580, 31785, 31970,
    32137, 32284, 32412, 32520, 32609, 32678, 32727, 32757,
    32767, 32757, 32727, 32678, 32609, 32520, 32412, 32284,
    32137, 31970, 31785, 31580, 31356, 31113, 30851, 30571,
    30272, 29954, 29619, 29267, 28897, 28509, 28105, 27683,
    27244, 26789, 26318, 25831, 25329, 24811, 24278, 23731,
    23169, 22594, 22004, 21402, 20787, 20159, 19519, 18867,
    18204, 17530, 16845, 16150, 15446, 14732, 14009, 13278,
    12539, 11792, 11038, 10278,  9511,  8739,  7961,  7179,
     6392,  5601,  4807,  4011,  3211,  2410,  1607,   804,
        0,  -804, -1607, -2410, -3211, -4011, -4807, -5601,
    -6392, -7179, -7961, -8739, -9511,-10278,-11038,-11792,
   -12539,-13278,-14009,-14732,-15446,-16150,-16845,-17530,
   -18204,-18867,-19519,-20159,-20787,-21402,-22004,-22594,
   -23169,-23731,-24278,-24811,-25329,-25831,-26318,-26789,
   -27244,-27683,-28105,-28509,-28897,-29267,-29619,-29954,
   -30272,-30571,-30851,-31113,-31356,-31580,-31785,-31970,
   -32137,-32284,-32412,-32520,-32609,-32678,-32727,-32757,
   -32767,-32757,-32727,-32678,-32609,-32520,-32412,-32284,
   -32137,-31970,-31785,-31580,-31356,-31113,-30851,-30571,
   -30272,-29954,-29619,-29267,-28897,-28509,-28105,-27683,
   -27244,-26789,-26318,-25831,-25329,-24811,-24278,-23731,
   -23169,-22594,-22004,-21402,-20787,-20159,-19519,-18867,
   -18204,-17530,-16845,-16150,-15446,-14732,-14009,-13278,
   -12539,-11792,-11038,-10278, -9511, -8739, -7961, -7179,
    -6392, -5601, -4807, -4011, -3211, -2410, -1607,  -804
};

void ac97_beep(uint32_t freq_hz, uint32_t duration_ms, uint8_t volume_pct) {
    if (!g_ac97.initialized) return;

    if (freq_hz == 0 || duration_ms == 0) return;
    if (freq_hz > 20000) freq_hz = 20000;
    if (duration_ms > 10000) duration_ms = 10000; /* Maksimum 10 saniye */
    if (volume_pct > 100) volume_pct = 100;

    uint32_t rate = g_ac97.sample_rate ? g_ac97.sample_rate : 48000;
    size_t total_samples = (rate * duration_ms) / 1000;
    if (total_samples == 0) return;

    /* Stereo 16-bit veri: total_samples * 4 bayt */
    size_t total_bytes = total_samples * 4;
    int16_t *synth_buf = (int16_t *)kmalloc(total_bytes);
    if (!synth_buf) return;

    /* Açı artış adımı (24.8 fixed point: 256 slot * 256 = 65536) */
    uint32_t phase_step = (uint32_t)(((uint64_t)freq_hz * 256 * 256) / rate);
    uint32_t phase = 0;
    int32_t vol_scale = (int32_t)volume_pct;

    for (size_t i = 0; i < total_samples; i++) {
        uint8_t table_idx = (uint8_t)((phase >> 8) & 0xFF);
        int32_t raw_sample = g_sin_table_256[table_idx];
        int16_t sample16 = (int16_t)((raw_sample * vol_scale) / 100);

        /* Sol ve Sag kanal */
        synth_buf[i * 2]     = sample16;
        synth_buf[i * 2 + 1] = sample16;

        phase += phase_step;
    }

    ac97_write_stream(synth_buf, total_bytes);
    kfree(synth_buf);
}
