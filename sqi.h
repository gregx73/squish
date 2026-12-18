/* Squish (.sqi) image codec — public C API. Build: compile sqi_codec.c (it includes sqi_coder.c and sqi_mix.c). */
#ifndef SQI_H
#define SQI_H
#include <stddef.h>
#include <stdint.h>

#define SQI_OK 0
#define SQI_EFORMAT -1 /* not a .sqi file, corrupt or truncated */
#define SQI_ENOMEM -2
#define SQI_EARG -3

/* Read the header. lossless: 1/0. quality: 1..100 for lossy (lossless: color-transform flag or SQI3 model, see README). */
int sqi_info(const uint8_t *file, size_t n, int *w, int *h, int *channels, int *lossless, int *quality);

/* Decode into out (w*h*channels bytes, interleaved: L, LA, RGB or RGBA as stored). */
int sqi_decode(const uint8_t *file, size_t n, uint8_t *out);

/* Encode interleaved 8-bit pixels (channels 1..4 = L, LA, RGB, RGBA). quality 1..100.
 * lossless=0 also tries lossless and keeps the smaller file. *out is malloc'd: free with sqi_free. */
int sqi_encode(const uint8_t *pixels, int w, int h, int channels, int quality, int lossless,
               uint8_t **out, size_t *outlen);

void sqi_free(void *p);

#endif
