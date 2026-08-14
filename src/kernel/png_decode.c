#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/kernel/libpng/png.h"
#include "kernel/kstring.h"

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t offset;
} png_memory_stream_t;

/* libpng'nin RAM'den okumasını sağlayan callback */
static void user_png_read_data(png_structp png_ptr, png_bytep outBytes, png_size_t byteCountToRead) {
    png_memory_stream_t *stream = (png_memory_stream_t*)png_get_io_ptr(png_ptr);

    if (stream->offset + byteCountToRead <= stream->size) {
        memcpy(outBytes, stream->data + stream->offset, byteCountToRead);
        stream->offset += byteCountToRead;
    } else {
        png_error(png_ptr, "PNG Read Error: End of memory stream");
    }
}

/* RAM'deki PNG'yi çözüp 32-bit piksel dizisi döndürür */
uint32_t* png_decode_memory(const uint8_t *png_data, size_t size, int *out_w, int *out_h) {
    if (!png_data || size == 0) return NULL;

    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return NULL;

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return NULL;
    }

    png_memory_stream_t stream = { .data = png_data, .size = size, .offset = 0 };
    png_set_read_fn(png_ptr, &stream, user_png_read_data);

    png_read_info(png_ptr, info_ptr);

    int width = png_get_image_width(png_ptr, info_ptr);
    int height = png_get_image_height(png_ptr, info_ptr);
    png_byte color_type = png_get_color_type(png_ptr, info_ptr);
    png_byte bit_depth = png_get_bit_depth(png_ptr, info_ptr);

    // Her türlü PNG formatını (Paletli, Grayscale, 16-bit vb.) 32-bit RGBA'ya zorla
    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY)
        png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);

    png_read_update_info(png_ptr, info_ptr);

    // Pikseller için bellek ayır (Width * Height * 4 Byte)
    uint32_t *pixels = (uint32_t*)kmalloc(width * height * sizeof(uint32_t));
    png_bytep row_pointers[height];

    for (int y = 0; y < height; y++) {
        row_pointers[y] = (png_bytep)(pixels + y * width);
    }

    png_read_image(png_ptr, row_pointers);

    *out_w = width;
    *out_h = height;

    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    return pixels; // Artık doğrudan gui.c pencerelerine basılabilir!
}