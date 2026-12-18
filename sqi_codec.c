/* Squish (.sqi) codec: container, color transforms, DCT, encode/decode. See README for the format.
 * Build: cc -O2 -c sqi_codec.c   (sqi_coder.c and sqi_mix.c are included below: one translation unit). */
#include <math.h>
#include <pthread.h>
#include <string.h>
#include "sqi.h"
#include "sqi_coder.c"
#include "sqi_mix.c"

#define HDR 15
#define MAXPIX ((uint64_t)1 << 28)

/* ---------------- growable byte buffer ---------------- */
typedef struct { uint8_t *p; size_t n, cap; } Buf;

static int buf_put(Buf *b, const void *d, size_t n) {
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < b->n + n) cap *= 2;
        uint8_t *q = realloc(b->p, cap);
        if (!q) return SQI_ENOMEM;
        b->p = q; b->cap = cap;
    }
    memcpy(b->p + b->n, d, n); b->n += n;
    return SQI_OK;
}
static void be32(uint8_t *o, uint32_t v) { o[0] = v >> 24; o[1] = v >> 16; o[2] = v >> 8; o[3] = v; }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* ---------------- entropy-coded streams ---------------- */
typedef struct { int16_t *data; int w, h, np, ycc; int nb, bw; int coeffs; } Job;

static int job_run(RC *c, Job *j) {
    return j->coeffs ? coeffs(c, j->data, j->nb, j->bw) : lossless(c, j->data, j->w, j->h, j->np, j->ycc);
}

/* append u32 length + coded bytes */
static int put_stream(Buf *b, Job *j, size_t samples) {
    size_t cap = samples * 2 + 4096;
    for (int t = 0; t < 3; t++, cap *= 4) {   /* grow on overflow (incompressible input) */
        uint8_t *tmp = malloc(cap);
        if (!tmp) return SQI_ENOMEM;
        RC c; c.enc = 1; enc_init(&c.e, tmp, cap);
        if (job_run(&c, j)) { free(tmp); return SQI_ENOMEM; }
        enc_flush(&c.e);
        if (!c.e.overflow) {
            uint8_t len[4]; be32(len, (uint32_t)c.e.pos);
            int r = buf_put(b, len, 4); if (!r) r = buf_put(b, tmp, c.e.pos);
            free(tmp); return r;
        }
        free(tmp);
    }
    return SQI_ENOMEM;
}

static int get_stream(const uint8_t *f, size_t n, size_t *pos, const uint8_t **s, size_t *sn) {
    if (*pos + 4 > n) return SQI_EFORMAT;
    uint32_t len = rd32(f + *pos); *pos += 4;
    if (len > n - *pos) return SQI_EFORMAT;
    *s = f + *pos; *sn = len; *pos += len;
    return SQI_OK;
}

static int dec_stream(const uint8_t *s, size_t sn, Job *j) {
    RC c; c.enc = 0; dec_init(&c.d, s, sn);
    return job_run(&c, j) ? SQI_ENOMEM : SQI_OK;
}

/* ---------------- lossless ---------------- */
static void ycocg_fwd(int r, int g, int b, int16_t *y, int16_t *co, int16_t *cg) {
    int o = r - b, t = b + (o >> 1), q = g - t;
    *co = (int16_t)o; *cg = (int16_t)q; *y = (int16_t)(t + (q >> 1));
}

/* planes (np x w*h) from interleaved pixels; ycc applies YCoCg-R to the 3 color channels */
static int16_t *to_planes(const uint8_t *px, int w, int h, int ch, int stride, int x0, int y0, int ycc) {
    size_t n = (size_t)w * h;
    int16_t *pl = malloc(n * ch * sizeof(int16_t));
    if (!pl) return NULL;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const uint8_t *p = px + ((size_t)(y + y0) * stride + (x + x0)) * ch;
        size_t i = (size_t)y * w + x;
        if (ycc) ycocg_fwd(p[0], p[1], p[2], &pl[i], &pl[n + i], &pl[2 * n + i]);
        else for (int c = 0; c < (ch >= 3 ? 3 : 1); c++) pl[c * n + i] = p[c];
        if (ch == 2 || ch == 4) pl[(size_t)(ch - 1) * n + i] = p[ch - 1];
    }
    return pl;
}

static int old_lossless_size(const uint8_t *px, int w, int h, int ch, int stride, int x0, int y0, int ycc, size_t *size) {
    int16_t *pl = to_planes(px, w, h, ch, stride, x0, y0, ycc);
    if (!pl) return SQI_ENOMEM;
    Buf b = {0}; Job j = {pl, w, h, ch, ycc, 0, 0, 0};
    int r = put_stream(&b, &j, (size_t)w * h * ch);
    *size = b.n; free(b.p); free(pl);
    return r;
}

/* SQI2 lossless: the fast coder. Still used to estimate sizes, and for tiny images where it can win. */
static int encode_lossless2(Buf *b, const uint8_t *px, int w, int h, int ch) {
    int ycc = 0;
    if (ch >= 3) { /* trial-code a center crop: YCoCg wins on almost all natural images */
        int cw = w < 256 ? w : 256, chh = h < 256 ? h : 256, x0 = (w - cw) / 2, y0 = (h - chh) / 2;
        size_t sy, sr; int r;
        if ((r = old_lossless_size(px, cw, chh, ch, w, x0, y0, 1, &sy))) return r;
        if ((r = old_lossless_size(px, cw, chh, ch, w, x0, y0, 0, &sr))) return r;
        ycc = sy <= sr;
    }
    b->p[4] = 0; b->p[14] = (uint8_t)ycc;  /* mode lossless; quality byte = color transform flag */
    int16_t *pl = to_planes(px, w, h, ch, w, 0, 0, ycc);
    if (!pl) return SQI_ENOMEM;
    Job j = {pl, w, h, ch, ycc, 0, 0, 0};
    int r = put_stream(b, &j, (size_t)w * h * ch);
    free(pl);
    return r;
}

/* SQI4 lossless models, stored in the quality byte */
enum { M_GRAPHICS, M_PHOTO_RGB, M_PHOTO_YCC, NMODEL };

/* append the streams of one model: graphics = 1 stream, photo = 1 per band and channel */
static int put_model(Buf *b, const uint8_t *px, int w, int h, int ch, int model) {
    int nb = model == M_GRAPHICS ? 1 : photo_bands(w, h), ns = model == M_GRAPHICS ? 1 : nb * ch, r = SQI_ENOMEM;
    size_t cap = (size_t)w * (h / nb + 1) * (ch * nb / ns) * 2 + 4096;
    for (int tries = 0; tries < 3 && r == SQI_ENOMEM; tries++, cap *= 4) {   /* grow on overflow (incompressible input) */
        RC c[4 * MAXBAND]; int bad = 0;
        int16_t *pl = to_planes(px, w, h, ch, w, 0, 0, model == M_PHOTO_YCC);
        uint8_t *tmp = malloc(cap * ns);
        if (!pl || !tmp) { free(pl); free(tmp); return SQI_ENOMEM; }
        for (int p = 0; p < ns; p++) { c[p].enc = 1; enc_init(&c[p].e, tmp + cap * p, cap); }
        bad = model == M_GRAPHICS ? graphics(c, pl, w, h, ch) : photo(c, pl, w, h, ch, model == M_PHOTO_YCC, 0, nb);
        for (int p = 0; p < ns; p++) { enc_flush(&c[p].e); bad |= c[p].e.overflow; }
        if (!bad) r = SQI_OK;
        for (int p = 0; p < ns && !r; p++) {
            uint8_t len[4]; be32(len, (uint32_t)c[p].e.pos);
            r = buf_put(b, len, 4);
            if (!r) r = buf_put(b, tmp + cap * p, c[p].e.pos);
        }
        free(pl); free(tmp);
        if (r && !bad) return r;
    }
    return r;
}

#define TILE 256
/* Sample for trial coding: one tile from the middle of each quarter, stacked (they must not
 * overlap: the graphics model would find the copies). NULL if the image is no bigger than that. */
static uint8_t *sample(const uint8_t *px, int w, int h, int ch) {
    if (w < 2 * TILE || h < 2 * TILE) return NULL;
    uint8_t *s = malloc((size_t)TILE * TILE * 4 * ch);
    if (s) for (int t = 0; t < 4; t++) {
        int x0 = (int)((int64_t)w * (t & 1 ? 3 : 1) / 4) - TILE / 2, y0 = (int)((int64_t)h * (t & 2 ? 3 : 1) / 4) - TILE / 2;
        for (int y = 0; y < TILE; y++) memcpy(s + (size_t)(t * TILE + y) * TILE * ch, px + ((size_t)(y0 + y) * w + x0) * ch, (size_t)TILE * ch);
    }
    return s;
}

/* Trial-code the sample with every model (size[]) and, if old is given, the SQI2 coder. */
static int trial(const uint8_t *s, int ch, size_t *size, size_t *old) {
    int r = SQI_OK;
    for (int m = 0; m < NMODEL && !r; m++) {
        Buf t = {0}; size[m] = SIZE_MAX;
        if (m == M_PHOTO_YCC && ch < 3) continue;
        r = put_model(&t, s, TILE, 4 * TILE, ch, m); size[m] = t.n; free(t.p);
    }
    if (!r && old) {
        size_t a = SIZE_MAX, b = SIZE_MAX;
        r = old_lossless_size(s, TILE, 4 * TILE, ch, TILE, 0, 0, 0, &a);
        if (!r && ch >= 3) r = old_lossless_size(s, TILE, 4 * TILE, ch, TILE, 0, 0, 1, &b);
        *old = a < b ? a : b;
    }
    return r;
}

#define PREVIEW 384            /* longest side of the preview */
#define PREVIEW_MIN 4000000    /* pixels: smaller images decode fast enough without one */
#define PREVIEW_MAX 512        /* decoders accept up to this */
/* append u32 length + a small lossy .sqi of the image (box average); length 0 = no preview */
static int put_preview(Buf *b, const uint8_t *px, int w, int h, int ch) {
    uint8_t len[4] = {0}, *out = NULL; size_t n = 0; int r = SQI_OK;
    if ((int64_t)w * h >= PREVIEW_MIN) {
        int m = w > h ? w : h, pw = (int)((int64_t)w * PREVIEW / m), ph = (int)((int64_t)h * PREVIEW / m), alpha = ch == 2 || ch == 4;
        if (pw < 1) pw = 1;
        if (ph < 1) ph = 1;
        uint8_t *s = malloc((size_t)pw * ph * ch);
        if (!s) return SQI_ENOMEM;
        for (int y = 0; y < ph; y++) for (int x = 0; x < pw; x++) {
            int y0 = (int)((int64_t)y * h / ph), y1 = (int)((int64_t)(y + 1) * h / ph), x0 = (int)((int64_t)x * w / pw), x1 = (int)((int64_t)(x + 1) * w / pw);
            if (y1 == y0) y1++;
            if (x1 == x0) x1++;
            uint64_t sum[4] = {0}, wt = 0, cnt = (uint64_t)(y1 - y0) * (x1 - x0);
            for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) {   /* color weighted by alpha */
                const uint8_t *p = px + ((size_t)v * w + u) * ch; int a = alpha ? p[ch - 1] : 1;
                for (int c = 0; c < ch - alpha; c++) sum[c] += (uint64_t)p[c] * a;
                wt += a;
            }
            uint8_t *o = s + ((size_t)y * pw + x) * ch;
            for (int c = 0; c < ch - alpha; c++) o[c] = (uint8_t)(wt ? (sum[c] + wt / 2) / wt : 0);
            if (alpha) o[ch - 1] = (uint8_t)((wt + cnt / 2) / cnt);
        }
        r = sqi_encode(s, pw, ph, ch, 50, 0, &out, &n); free(s);
    }
    be32(len, (uint32_t)n);
    if (!r) r = buf_put(b, len, 4);
    if (!r && n) r = buf_put(b, out, n);
    free(out);
    return r;
}

/* SQI4 lossless: code with every model that did about as well as the best one on the sample, keep the smallest.
 * size: trial sizes, or NULL to try all models. */
static int encode_lossless4(Buf *b, const uint8_t *px, int w, int h, int ch, const size_t *size) {
    Buf best = {0}; int bm = 0, r = SQI_OK; size_t lim = SIZE_MAX;
    if (size) { for (int m = 0; m < NMODEL; m++) if (size[m] < lim) lim = size[m]; lim += lim / 12; }
    for (int m = 0; m < NMODEL && !r; m++) {
        if ((m == M_PHOTO_YCC && ch < 3) || (size && size[m] > lim)) continue;
        Buf t = {0};
        r = put_model(&t, px, w, h, ch, m);
        if (!r && (!best.p || t.n < best.n)) { free(best.p); best = t; bm = m; } else free(t.p);
    }
    b->p[3] = '4'; b->p[4] = 0; b->p[14] = (uint8_t)bm;
    if (!r && bm != M_GRAPHICS) r = put_preview(b, px, w, h, ch);
    if (!r) r = buf_put(b, best.p, best.n);
    free(best.p);
    return r;
}

/* ---------------- lossy: 8x8 DCT ---------------- */
/* Quantization: step(r,c) = base * scale(q) * (1 + slope * (r + c) / 14). Only +,*,/ so encoder and decoder
 * compute bit-identical steps on any IEEE platform. Tuning knobs are macros (bench_codecs.py --sqi-cflags). */
#ifndef QBASE_L
#define QBASE_L 16.0
#endif
#ifndef QBASE_C
#define QBASE_C 20.0
#endif
#ifndef QSLOPE_L
#define QSLOPE_L 4.0
#endif
#ifndef QSLOPE_C
#define QSLOPE_C 7.0
#endif
#ifndef DZ      /* rounding offset for AC levels: 0.5 = round to nearest, lower = deadzone */
#define DZ 0.4
#endif
#ifndef RBIAS   /* decoder pulls nonzero AC levels toward zero by this fraction of a step */
#define RBIAS 0.05
#endif

static double COS[8][8];  /* COS[u][x] = a(u) cos((2x+1)u pi/16), orthonormal */
static uint8_t ZZ[64];    /* zigzag position k -> natural index r*8+c */
static pthread_once_t tables_once = PTHREAD_ONCE_INIT;

static void build_tables(void) {
    build_mix_tables();
    for (int u = 0; u < 8; u++) for (int x = 0; x < 8; x++)
        COS[u][x] = (u ? sqrt(2.0 / 8) : sqrt(1.0 / 8)) * cos((2 * x + 1) * u * M_PI / 16);
    int k = 0;
    for (int s = 0; s < 15; s++) {   /* same order as squish.py's original _ZZ */
        if (s % 2) { for (int c = 0; c < 8; c++) { int r = s - c; if (r >= 0 && r < 8) ZZ[k++] = r * 8 + c; } }
        else { for (int r = 0; r < 8; r++) { int c = s - r; if (c >= 0 && c < 8) ZZ[k++] = r * 8 + c; } }
    }
}
static void init_tables(void) { pthread_once(&tables_once, build_tables); }

static void qtable(int luma, int q, double *qt) {
    double sc = (q < 50 ? 5000.0 / q : 200.0 - 2 * q) / 100;   /* JPEG's quality curve */
    if (sc < 0.02) sc = 0.02;
    for (int i = 0; i < 64; i++) {
        double f = (i / 8 + i % 8) / 14.0;
        qt[i] = sc * (luma ? QBASE_L * (1 + QSLOPE_L * f) : QBASE_C * (1 + QSLOPE_C * f));
    }
}

static void dct8(const double *in, double *out) {   /* out = C in C^T */
    double t[64];
    for (int u = 0; u < 8; u++) for (int x = 0; x < 8; x++) {
        double a = 0; for (int y = 0; y < 8; y++) a += COS[u][y] * in[y * 8 + x]; t[u * 8 + x] = a;
    }
    for (int u = 0; u < 8; u++) for (int v = 0; v < 8; v++) {
        double a = 0; for (int x = 0; x < 8; x++) a += t[u * 8 + x] * COS[v][x]; out[u * 8 + v] = a;
    }
}
static void idct8(const double *in, double *out) {  /* out = C^T in C */
    double t[64];
    for (int y = 0; y < 8; y++) for (int v = 0; v < 8; v++) {
        double a = 0; for (int u = 0; u < 8; u++) a += COS[u][y] * in[u * 8 + v]; t[y * 8 + v] = a;
    }
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        double a = 0; for (int v = 0; v < 8; v++) a += t[y * 8 + v] * COS[v][x]; out[y * 8 + x] = a;
    }
}

static int encode_lossy_plane(Buf *b, const double *pl, int w, int h, int luma, int q) {
    int bw = (w + 7) / 8, bh = (h + 7) / 8, nb = bw * bh;
    double qt[64], in[64], d[64];
    qtable(luma, q, qt);
    int16_t *bl = malloc((size_t)nb * 64 * sizeof(int16_t));
    if (!bl) return SQI_ENOMEM;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {   /* edge padding */
            int sy = by * 8 + y, sx = bx * 8 + x;
            if (sy >= h) sy = h - 1;
            if (sx >= w) sx = w - 1;
            in[y * 8 + x] = pl[(size_t)sy * w + sx] - 128.0;
        }
        dct8(in, d);
        int16_t *B = bl + ((size_t)by * bw + bx) * 64;
        for (int k = 0; k < 64; k++) {
            double x = d[ZZ[k]] / qt[ZZ[k]], v = k ? floor(fabs(x) + DZ) : nearbyint(x);
            if (k && x < 0) v = -v;
            B[k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    Job j = {bl, 0, 0, 0, 0, nb, bw, 1};
    int r = put_stream(b, &j, (size_t)nb * 64);
    free(bl);
    return r;
}

#ifndef DBA     /* deblocking: edge step threshold, in units of the first AC quant step (0 = off) */
#define DBA 1.0
#endif
#ifndef DBB     /* flatness threshold on each side of the edge */
#define DBB 0.35
#endif
#ifndef DBT     /* max correction per pixel */
#define DBT 0.5
#endif

/* H.264-style edge filter on 8x8 block boundaries: smooths a step across the edge only when both sides are flat
 * and the step is small enough to be a quantization artifact rather than a real edge. */
static void deblock_line(double *p, ptrdiff_t s, double a, double b, double t) {   /* p points at q0; p[-s] is p0 */
    double p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s];
    if (fabs(q0 - p0) >= a || fabs(p1 - p0) >= b || fabs(q1 - q0) >= b) return;
    double d = (4 * (q0 - p0) + (p1 - q1)) / 8;
    if (d > t) d = t; else if (d < -t) d = -t;
    p[-s] = p0 + d; p[0] = q0 - d;
    double d1 = d / 2;
    p[-2 * s] = p1 + d1 / 2; p[s] = q1 - d1 / 2;
}
static void deblock(double *pl, int w, int h, double step) {
    if (DBA <= 0) return;
    double a = DBA * step, b = DBB * step, t = DBT * step;
    for (int y = 0; y < h; y++) for (int x = 8; x < w - 1; x += 8) deblock_line(pl + (size_t)y * w + x, 1, a, b, t);
    for (int y = 8; y < h - 1; y += 8) for (int x = 0; x < w; x++) deblock_line(pl + (size_t)y * w + x, w, a, b, t);
}

static int decode_lossy_plane(const uint8_t *s, size_t sn, double *pl, int w, int h, int luma, int q) {
    int bw = (w + 7) / 8, bh = (h + 7) / 8, nb = bw * bh;
    double qt[64], d[64], o[64];
    qtable(luma, q, qt);
    int16_t *bl = calloc((size_t)nb * 64, sizeof(int16_t));
    if (!bl) return SQI_ENOMEM;
    Job j = {bl, 0, 0, 0, 0, nb, bw, 1};
    int r = dec_stream(s, sn, &j);
    if (r) { free(bl); return r; }
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        int16_t *B = bl + ((size_t)by * bw + bx) * 64;
        d[0] = B[0] * qt[0];
        for (int k = 1; k < 64; k++) d[ZZ[k]] = (B[k] > 0 ? B[k] - RBIAS : B[k] < 0 ? B[k] + RBIAS : 0) * qt[ZZ[k]];
        idct8(d, o);
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            int sy = by * 8 + y, sx = bx * 8 + x;
            if (sy < h && sx < w) pl[(size_t)sy * w + sx] = o[y * 8 + x] + 128.0;
        }
    }
    free(bl);
    deblock(pl, w, h, qt[1]);
    return SQI_OK;
}

/* 2x2 mean with edge padding to even size */
static void down2(const double *p, int w, int h, double *o) {
    int w2 = (w + 1) / 2, h2 = (h + 1) / 2;
    for (int y = 0; y < h2; y++) for (int x = 0; x < w2; x++) {
        int y0 = 2 * y, x0 = 2 * x, y1 = y0 + 1 < h ? y0 + 1 : h - 1, x1 = x0 + 1 < w ? x0 + 1 : w - 1;
        o[(size_t)y * w2 + x] = (p[(size_t)y0 * w + x0] + p[(size_t)y1 * w + x0] + p[(size_t)y0 * w + x1] + p[(size_t)y1 * w + x1]) / 4;
    }
}

/* bilinear 2x upsample, chroma sample centers between pixel pairs: t = clamp((i - 0.5) / 2) */
static int up2(const double *p, int pw, int ph, double *o, int w, int h) {
    int *x0 = malloc(sizeof(int) * w); double *fx = malloc(sizeof(double) * w);
    double *row = malloc(sizeof(double) * pw);
    if (!x0 || !fx || !row) { free(x0); free(fx); free(row); return SQI_ENOMEM; }
    for (int x = 0; x < w; x++) {
        double t = (x - 0.5) / 2; if (t < 0) t = 0; if (t > pw - 1) t = pw - 1;
        x0[x] = (int)floor(t); fx[x] = t - x0[x];
    }
    for (int y = 0; y < h; y++) {
        double t = (y - 0.5) / 2; if (t < 0) t = 0; if (t > ph - 1) t = ph - 1;
        int y0 = (int)floor(t), y1 = y0 + 1 < ph ? y0 + 1 : ph - 1; double fy = t - y0;
        for (int x = 0; x < pw; x++) row[x] = p[(size_t)y0 * pw + x] * (1 - fy) + p[(size_t)y1 * pw + x] * fy;
        for (int x = 0; x < w; x++) {
            int a = x0[x], b = a + 1 < pw ? a + 1 : pw - 1;
            o[(size_t)y * w + x] = row[a] * (1 - fx[x]) + row[b] * fx[x];
        }
    }
    free(x0); free(fx); free(row);
    return SQI_OK;
}

#ifndef SUB420_BELOW   /* 4:2:0 chroma below this quality, 4:4:4 at or above */
#define SUB420_BELOW 90
#endif
static int sub420(int q) { return q < SUB420_BELOW; }

static int encode_lossy(Buf *b, const uint8_t *px, int w, int h, int ch, int q) {
    size_t n = (size_t)w * h;
    int r = SQI_OK;
    b->p[4] = 1; b->p[14] = (uint8_t)q;
    if (ch >= 3) {
        int sub = sub420(q), cw = sub ? (w + 1) / 2 : w, chh = sub ? (h + 1) / 2 : h;
        double *Y = malloc(n * sizeof(double)), *Cb = malloc(n * sizeof(double)), *Cr = malloc(n * sizeof(double));
        double *Sb = sub ? malloc((size_t)cw * chh * sizeof(double)) : NULL, *Sr = sub ? malloc((size_t)cw * chh * sizeof(double)) : NULL;
        if (!Y || !Cb || !Cr || (sub && (!Sb || !Sr))) r = SQI_ENOMEM;
        else {
            for (size_t i = 0; i < n; i++) {
                double R = px[i * ch], G = px[i * ch + 1], B = px[i * ch + 2];
                Y[i] = 0.299 * R + 0.587 * G + 0.114 * B;
                Cb[i] = 128 - 0.168736 * R - 0.331264 * G + 0.5 * B;
                Cr[i] = 128 + 0.5 * R - 0.418688 * G - 0.081312 * B;
            }
            if (sub) { down2(Cb, w, h, Sb); down2(Cr, w, h, Sr); }
            r = encode_lossy_plane(b, Y, w, h, 1, q);
            if (!r) r = encode_lossy_plane(b, sub ? Sb : Cb, cw, chh, 0, q);
            if (!r) r = encode_lossy_plane(b, sub ? Sr : Cr, cw, chh, 0, q);
        }
        free(Y); free(Cb); free(Cr); free(Sb); free(Sr);
    } else {
        double *L = malloc(n * sizeof(double));
        if (!L) return SQI_ENOMEM;
        for (size_t i = 0; i < n; i++) L[i] = px[i * ch];
        r = encode_lossy_plane(b, L, w, h, 1, q);
        free(L);
    }
    if (!r && (ch == 2 || ch == 4)) {   /* alpha: always lossless */
        int16_t *a = malloc(n * sizeof(int16_t));
        if (!a) return SQI_ENOMEM;
        for (size_t i = 0; i < n; i++) a[i] = px[i * ch + ch - 1];
        Job j = {a, w, h, 1, 0, 0, 0, 0};
        r = put_stream(b, &j, n);
        free(a);
    }
    return r;
}

/* ---------------- public API ---------------- */
static int start(Buf *b, int w, int h, int ch) {
    uint8_t hd[HDR] = {'S', 'Q', 'I', '2'};
    be32(hd + 5, (uint32_t)w); be32(hd + 9, (uint32_t)h); hd[13] = (uint8_t)ch;
    return buf_put(b, hd, HDR);
}

static void keep_smaller(Buf *best, Buf *t) {   /* takes over *t, leaves it empty */
    if (!best->p || t->n < best->n) { free(best->p); *best = *t; } else free(t->p);
    memset(t, 0, sizeof *t);
}

int sqi_encode(const uint8_t *px, int w, int h, int ch, int q, int ll, uint8_t **out, size_t *outlen) {
    if (!px || !out || !outlen || w <= 0 || h <= 0 || ch < 1 || ch > 4 || (uint64_t)w * h > MAXPIX) return SQI_EARG;
    init_tables();
    q = q < 1 ? 1 : q > 100 ? 100 : q;
    Buf best = {0}, t = {0}; size_t size[NMODEL], old = 0; int r = SQI_OK, want4 = 1, big;
    uint8_t *s = sample(px, w, h, ch);
    big = s != NULL;
    if (big) { r = trial(s, ch, size, ll ? NULL : &old); free(s); }
    if (!r && !ll) {   /* lossy request: keep lossless if it is smaller (graphics, screenshots) */
        r = start(&best, w, h, ch); if (!r) r = encode_lossy(&best, px, w, h, ch, q);
    }
    if (!r && (!ll || !big)) {   /* the fast coder: decides whether the slow one can beat lossy; wins on some tiny images */
        r = start(&t, w, h, ch); if (!r) r = encode_lossless2(&t, px, w, h, ch);
        if (!r && big) {
            size_t m = size[0]; for (int k = 1; k < NMODEL; k++) if (size[k] < m) m = size[k];
            want4 = (double)t.n * (double)m / (double)old < 1.25 * (double)best.n;
        }
        if (!r) keep_smaller(&best, &t);
    }
    if (!r && want4) {
        r = start(&t, w, h, ch); if (!r) r = encode_lossless4(&t, px, w, h, ch, big ? size : NULL);
        if (!r) keep_smaller(&best, &t);
    }
    free(t.p);
    if (r) { free(best.p); return r; }
    *out = best.p; *outlen = best.n;
    return SQI_OK;
}

int sqi_info(const uint8_t *f, size_t n, int *w, int *h, int *ch, int *ll, int *q) {
    /* SQI4: lossless, quality byte = model. SQI2: lossy, and lossless from the older coder. SQI1: its lossless
     * streams equal SQI2's and still decode; its lossy files used another quantizer. SQI3 was never widely used. */
    if (!f || n < HDR || memcmp(f, "SQI", 3)) return SQI_EFORMAT;
    if (f[3] != '4' && f[3] != '2' && !(f[3] == '1' && f[4] == 0)) return SQI_EVERSION;
    if (f[4] > 1 || (f[3] == '4' && (f[4] || f[14] >= NMODEL))) return SQI_EFORMAT;
    uint32_t W = rd32(f + 5), H = rd32(f + 9);
    if (!W || !H || f[13] < 1 || f[13] > 4 || (uint64_t)W * H > MAXPIX) return SQI_EFORMAT;
    if (w) *w = (int)W;
    if (h) *h = (int)H;
    if (ch) *ch = f[13];
    if (ll) *ll = f[4] == 0;
    if (q) *q = f[14];
    return SQI_OK;
}

static int is_photo(const uint8_t *f) { return f[3] == '4' && f[14] != M_GRAPHICS; }

int sqi_preview(const uint8_t *f, size_t n, const uint8_t **p, size_t *len) {
    int r = sqi_info(f, n, NULL, NULL, NULL, NULL, NULL), w, h; size_t pos = HDR;
    if (!p || !len) return SQI_EARG;
    *p = NULL; *len = 0;
    if (r || !is_photo(f)) return r;
    if ((r = get_stream(f, n, &pos, p, len))) return r;
    if (*len && ((r = sqi_info(*p, *len, &w, &h, NULL, NULL, NULL)) || w > PREVIEW_MAX || h > PREVIEW_MAX)) { *p = NULL; *len = 0; return SQI_EFORMAT; }
    if (!*len) *p = NULL;
    return SQI_OK;
}

int sqi_part(const uint8_t *f, size_t n, int k, int *y, int *rows) {
    int w, h, r = sqi_info(f, n, &w, &h, NULL, NULL, NULL);
    if (r) return r;
    int nb = is_photo(f) ? photo_bands(w, h) : 1;
    if (k < 0 || k >= nb) return SQI_EARG;
    if (y) *y = band_y(h, nb, k);
    if (rows) *rows = band_y(h, nb, k + 1) - band_y(h, nb, k);
    return nb;
}

static uint8_t clip8(double v) { v = nearbyint(v); return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static uint8_t clipi(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* lossless bands b0 to b1 - 1 (files without bands: 0 to 1) */
static int decode_lossless(const uint8_t *f, size_t n, int b0, int b1, uint8_t *out) {
    int w, h, ch, q, r;
    if ((r = sqi_info(f, n, &w, &h, &ch, NULL, &q))) return r;
    int v4 = f[3] == '4', ph = is_photo(f), nc = ch >= 3 ? 3 : 1, ycc = nc == 3 && q == (v4 ? M_PHOTO_YCC : 1), nb = ph ? photo_bands(w, h) : 1;
    size_t N = (size_t)w * (band_y(h, nb, b1) - band_y(h, nb, b0)), pos = HDR, sn;
    const uint8_t *s; RC rc[4 * MAXBAND];
    if (ph && (r = get_stream(f, n, &pos, &s, &sn))) return r;   /* preview */
    for (int p = 0; p < (ph ? ch * b1 : 1); p++) {
        if ((r = get_stream(f, n, &pos, &s, &sn))) return r;
        int k = p - b0 * ch;
        if (k >= 0) { rc[k].enc = 0; dec_init(&rc[k].d, s, sn); }
    }
    int16_t *pl = calloc(N * ch, sizeof(int16_t));
    if (!pl) return SQI_ENOMEM;
    r = !v4 ? lossless(rc, pl, w, h, ch, ycc) : ph ? photo(rc, pl, w, h, ch, ycc, b0, b1) : graphics(rc, pl, w, h, ch);
    if (r) { free(pl); return SQI_ENOMEM; }
    for (size_t i = 0; i < N; i++) {
        uint8_t *o = out + i * ch;
        if (ycc) {
            int Y = pl[i], co = pl[N + i], cg = pl[2 * N + i];
            int t = Y - (cg >> 1), G = cg + t, B = t - (co >> 1), R = B + co;
            o[0] = clipi(R); o[1] = clipi(G); o[2] = clipi(B);
        } else for (int c = 0; c < nc; c++) o[c] = clipi(pl[c * N + i]);
        if (ch == 2 || ch == 4) o[ch - 1] = clipi(pl[(size_t)(ch - 1) * N + i]);
    }
    free(pl);
    return SQI_OK;
}

int sqi_decode_part(const uint8_t *f, size_t n, int k, uint8_t *out) {
    int nb = sqi_part(f, n, k, NULL, NULL);
    if (nb < 0) return nb;
    if (nb == 1) return sqi_decode(f, n, out);
    if (!out) return SQI_EARG;
    init_tables();
    return decode_lossless(f, n, k, k + 1, out);
}

int sqi_decode(const uint8_t *f, size_t n, uint8_t *out) {
    int w, h, ch, ll, q, r;
    if ((r = sqi_info(f, n, &w, &h, &ch, &ll, &q))) return r;
    if (!out) return SQI_EARG;
    init_tables();
    if (ll) return decode_lossless(f, n, 0, sqi_part(f, n, 0, NULL, NULL), out);
    size_t N = (size_t)w * h, pos = HDR, sn;
    const uint8_t *s;
    int alpha = ch == 2 || ch == 4, nc = ch >= 3 ? 3 : 1;
    q = q < 1 ? 1 : q > 100 ? 100 : q;
    double *P[3] = {0};
    r = SQI_OK;
    for (int c = 0; c < nc && !r; c++) if (!(P[c] = malloc(N * sizeof(double)))) r = SQI_ENOMEM;
    for (int c = 0; c < nc && !r; c++) {
        if ((r = get_stream(f, n, &pos, &s, &sn))) break;
        if (c == 0 || !sub420(q)) { r = decode_lossy_plane(s, sn, P[c], w, h, c == 0, q); continue; }
        int cw = (w + 1) / 2, chh = (h + 1) / 2;
        double *small = malloc((size_t)cw * chh * sizeof(double));
        if (!small) { r = SQI_ENOMEM; break; }
        r = decode_lossy_plane(s, sn, small, cw, chh, 0, q);
        if (!r) r = up2(small, cw, chh, P[c], w, h);
        free(small);
    }
    if (!r) for (size_t i = 0; i < N; i++) {
        uint8_t *o = out + i * ch;
        if (nc == 3) {
            double Y = P[0][i], cb = P[1][i] - 128, cr = P[2][i] - 128;
            o[0] = clip8(Y + 1.402 * cr); o[1] = clip8(Y - 0.344136 * cb - 0.714136 * cr); o[2] = clip8(Y + 1.772 * cb);
        } else o[0] = clip8(P[0][i]);
    }
    for (int c = 0; c < 3; c++) free(P[c]);
    if (!r && alpha) {
        if ((r = get_stream(f, n, &pos, &s, &sn))) return r;
        int16_t *a = calloc(N, sizeof(int16_t));
        if (!a) return SQI_ENOMEM;
        Job j = {a, w, h, 1, 0, 0, 0, 0};
        if (!(r = dec_stream(s, sn, &j))) for (size_t i = 0; i < N; i++) out[i * ch + ch - 1] = clip8(a[i]);
        free(a);
    }
    return r;
}

void sqi_free(void *p) { free(p); }
