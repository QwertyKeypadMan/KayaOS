#ifndef PNG_DECODER_H
#define PNG_DECODER_H

#include <stdint.h>
#include <stddef.h>

/**
 * RAM'de bulunan PNG dosya verisini çözer.
 * 
 * @param png_data RAM'deki PNG dosyasının bayt dizisi
 * @param size PNG dosyasının bayt cinsinden boyutu
 * @param out_w Resmin genişliğinin yazılacağı int göstericisi
 * @param out_h Resmin yüksekliğinin yazılacağı int göstericisi
 * 
 * @return 32-bit RGBA piksel dizisi (uint32_t*). 
 *         ÖNEMLİ: İşiniz bittiğinde bu belleği kfree() ile serbest bırakmalısınız!
 */
uint32_t* png_decode_memory(const uint8_t *png_data, size_t size, int *out_w, int *out_h);

#endif // PNG_DECODER_H