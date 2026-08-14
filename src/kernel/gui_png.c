#include "png_file.h"
#include <png.h>      /* libpng başlık dosyası */
#include <stddef.h>
#include <stdint.h>

/* Mevcut grafik sürücündeki piksel çizme fonksiyonun */
extern void graphics_draw_pixel(int x, int y, uint32_t color);

/* 
 * 1. ADIM: libpng için Özel Read Callback Fonksiyonu
 * libpng standart fread/fopen bilmez. Bizim png_file arayüzümüzü kullanmasını sağlar.
 */
static void user_png_read_fn(png_structp png_ptr, png_bytep out_bytes, png_size_t byte_count_to_read) {
    png_file_t *f = (png_file_t *)png_get_io_ptr(png_ptr);
    if (f) {
        png_file_read(f, out_bytes, byte_count_to_read);
    }
}

/* 
 * 2. ADIM: PNG Çözme ve GUI'ye Çizme Fonksiyonu
 */
int gui_draw_png(const char *path, int dest_x, int dest_y) {
    /* 1. Dosyayı RAMFS/VFS wrapper ile aç */
    png_file_t *file = png_file_open(path);
    if (!file) {
        return -1; /* Dosya bulunamadı */
    }

    /* 2. libpng Yapılarını Oluştur */
    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) {
        png_file_close(file);
        return -2;
    }

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        png_file_close(file);
        return -3;
    }

    /* Setjmp hata yakalama (libpng standardı) */
    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        png_file_close(file);
        return -4;
    }

    /* 3. Özel Okuma Fonksiyonumuzu libpng'ye Bağla */
    png_set_read_fn(png_ptr, (void *)file, user_png_read_fn);

    /* 4. PNG Bilgilerini Okur (Genişlik, Yükseklik, Renk Formatı) */
    png_read_info(png_ptr, info_ptr);

    uint32_t width      = png_get_image_width(png_ptr, info_ptr);
    uint32_t height     = png_get_image_height(png_ptr, info_ptr);
    png_byte color_type = png_get_color_type(png_ptr, info_ptr);
    png_byte bit_depth  = png_get_bit_depth(png_ptr, info_ptr);

    /* 5. Piksel Formatını Standart 32-bit RGBA Formatına Dönüştür */
    if (bit_depth == 16) {
        png_set_strip_16(png_ptr);
    }
    if (color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_palette_to_rgb(png_ptr);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) {
        png_set_expand_gray_1_2_4_to_8(png_ptr);
    }
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) {
        png_set_tRNS_to_alpha(png_ptr);
    }
    if (color_type == PNG_COLOR_TYPE_RGB || 
        color_type == PNG_COLOR_TYPE_GRAY || 
        color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || 
        color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png_ptr);
    }

    png_read_update_info(png_ptr, info_ptr);

    /* 6. Satır İşaretçileri İçin Bellek Ayır (kmalloc) */
    /* burada mevcut kmalloc / malloc çağrılacak */
    png_bytep *row_pointers = (png_bytep *) /* kmalloc */ (sizeof(png_bytep) * height);
    size_t row_bytes = png_get_rowbytes(png_ptr, info_ptr);

    for (uint32_t y = 0; y < height; y++) {
        /* burada mevcut kmalloc / malloc çağrılacak */
        row_pointers[y] = (png_byte *) /* kmalloc */ (row_bytes);
    }

    /* 7. Resim Verisini Çöz (Decode) */
    png_read_image(png_ptr, row_pointers);

    /* 8. ADIM: EKRANA ÇİZİM (GUI Entegrasyonu) */
    for (uint32_t y = 0; y < height; y++) {
        png_bytep row = row_pointers[y];
        for (uint32_t x = 0; x < width; x++) {
            png_bytep px = &(row[x * 4]);

            uint8_t r = px[0];
            uint8_t g = px[1];
            uint8_t b = px[2];
            uint8_t a = px[3];

            /* Şeffaflık (Alpha) Kontrolü: Tamamen şeffaf pikselleri çizme */
            if (a == 0) {
                continue;
            }

            /* 32-bit ARGB/RGBA Renk Değerini Oluştur */
            uint32_t color = ((uint32_t)a << 24) | 
                             ((uint32_t)r << 16) | 
                             ((uint32_t)g << 8)  | 
                              (uint32_t)b;

            /* Mevcut Grafik Sürücünü Çağırarak Pikseli Bas */
            graphics_draw_pixel(dest_x + x, dest_y + y, color);
        }
    }

    /* 9. Temizlik (Belleği Serbest Bırak) */
    for (uint32_t y = 0; y < height; y++) {
        /* burada mevcut kfree / free çağrılacak */
        /* kfree(row_pointers[y]); */
    }
    /* burada mevcut kfree / free çağrılacak */
    /* kfree(row_pointers); */

    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    png_file_close(file);

    return 0; /* Başarılı */
}