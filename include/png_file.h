#ifndef PNG_FILE_H
#define PNG_FILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* libpng kullanımı için soyut dosya veri yapısı */
typedef struct png_file png_file_t;

/* Fonksiyon Bildirimleri */
png_file_t *png_file_open(const char *path);
size_t png_file_read(png_file_t *f, void *buffer, size_t size);
int png_file_seek(png_file_t *f, long offset, int whence);
long png_file_tell(png_file_t *f);
void png_file_close(png_file_t *f);
size_t png_file_size(png_file_t *f);

#ifdef __cplusplus
}
#endif

#endif /* PNG_FILE_H */