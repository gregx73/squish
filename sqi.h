/* Squish (.sqi) image codec — public C API. Build: compile sqi_codec.c (it includes sqi_coder.c and sqi_mix.c). */
#ifndef SQI_H
#define SQI_H
#include <stddef.h>
#include <stdint.h>

#define SQI_OK 0
#define SQI_EFORMAT -1 /* not a .sqi file, corrupt or truncated */
#define SQI_ENOMEM -2
#define SQI_EARG -3
#define SQI_EVERSION -4 /* a format version this code cannot read */

/* Read the header. lossless: 1/0. quality: 1..100 for lossy (lossless: color-transform flag or SQI4 model, see README). */
int sqi_info(const uint8_t *file, size_t n, int *w, int *h, int *channels, int *lossless, int *quality);

/* Decode into out (w*h*channels bytes, interleaved: L, LA, RGB or RGBA as stored). */
int sqi_decode(const uint8_t *file, size_t n, uint8_t *out);

/* Large lossless photos carry a small preview: a lossy .sqi of at most 512 x 512 inside the file, to show while the
 * image decodes. *preview points into file; decode it with sqi_info and sqi_decode. No preview: NULL, *len = 0. */
int sqi_preview(const uint8_t *file, size_t n, const uint8_t **preview, size_t *len);

/* Large lossless photos consist of horizontal parts that decode independently. sqi_decode already uses threads for
 * them; callers without threads (Web Workers) can decode each part by itself.
 * sqi_part returns the number of parts (1 for most files) or an error, and the rows that part k covers. */
int sqi_part(const uint8_t *file, size_t n, int k, int *y, int *rows);
int sqi_decode_part(const uint8_t *file, size_t n, int k, uint8_t *out);   /* out: w*rows*channels bytes */

/* Encode interleaved 8-bit pixels (channels 1..4 = L, LA, RGB, RGBA). quality 1..100.
 * lossless=0 also tries lossless and keeps the smaller file. *out is malloc'd: free with sqi_free. */
int sqi_encode(const uint8_t *pixels, int w, int h, int channels, int quality, int lossless,
               uint8_t **out, size_t *outlen);

void sqi_free(void *p);

#endif
