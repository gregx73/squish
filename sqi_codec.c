/* Squish (.sqi) codec: container, color transforms, DCT, encode/decode. See README for the format.
 * Build: cc -O2 -c sqi_codec.c   (sqi_coder.c is included below: one translation unit). */
#include <math.h>
#include <pthread.h>
#include <string.h>
#include "sqi.h"
#include "sqi_coder.c"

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

static int lossless_size(const uint8_t *px, int w, int h, int ch, int stride, int x0, int y0, int ycc, size_t *size) {
    int16_t *pl = to_planes(px, w, h, ch, stride, x0, y0, ycc);
    if (!pl) return SQI_ENOMEM;
    Buf b = {0}; Job j = {pl, w, h, ch, ycc, 0, 0, 0};
    int r = put_stream(&b, &j, (size_t)w * h * ch);
    *size = b.n; free(b.p); free(pl);
    return r;
}

static int encode_lossless(Buf *b, const uint8_t *px, int w, int h, int ch) {
    int ycc = 0;
    if (ch >= 3) { /* trial-code a center crop: YCoCg wins on almost all natural images */
        int cw = w < 256 ? w : 256, chh = h < 256 ? h : 256;
        int x0 = w / 2 - 128 > 0 ? w / 2 - 128 : 0, y0 = h / 2 - 128 > 0 ? h / 2 - 128 : 0;
        if (x0 + cw > w) cw = w - x0;
        if (y0 + chh > h) chh = h - y0;
        size_t sy, sr; int r;
        if ((r = lossless_size(px, cw, chh, ch, w, x0, y0, 1, &sy))) return r;
        if ((r = lossless_size(px, cw, chh, ch, w, x0, y0, 0, &sr))) return r;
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

static int encode_one(const uint8_t *px, int w, int h, int ch, int q, int ll, Buf *b) {
    int r = start(b, w, h, ch);
    if (!r) r = ll ? encode_lossless(b, px, w, h, ch) : encode_lossy(b, px, w, h, ch, q);
    return r;
}

int sqi_encode(const uint8_t *px, int w, int h, int ch, int q, int ll, uint8_t **out, size_t *outlen) {
    if (!px || !out || !outlen || w <= 0 || h <= 0 || ch < 1 || ch > 4 || (uint64_t)w * h > MAXPIX) return SQI_EARG;
    init_tables();
    q = q < 1 ? 1 : q > 100 ? 100 : q;
    Buf exact = {0}, lossy = {0};
    int r = encode_one(px, w, h, ch, q, 1, &exact);
    if (!r && !ll) {   /* lossy request: keep lossless if it is smaller (graphics, screenshots) */
        r = encode_one(px, w, h, ch, q, 0, &lossy);
        if (!r && lossy.n < exact.n) { Buf t = exact; exact = lossy; lossy = t; }
    }
    free(lossy.p);
    if (r) { free(exact.p); return r; }
    *out = exact.p; *outlen = exact.n;
    return SQI_OK;
}

int sqi_info(const uint8_t *f, size_t n, int *w, int *h, int *ch, int *ll, int *q) {
    /* SQI2 = current. SQI1 lossless streams are identical and still decode; SQI1 lossy used another quantizer. */
    if (!f || n < HDR || f[4] > 1 || (memcmp(f, "SQI2", 4) && (memcmp(f, "SQI1", 4) || f[4] != 0))) return SQI_EFORMAT;
    uint32_t W = rd32(f + 5), H = rd32(f + 9);
    if (!W || !H || f[13] < 1 || f[13] > 4 || (uint64_t)W * H > MAXPIX) return SQI_EFORMAT;
    if (w) *w = (int)W;
    if (h) *h = (int)H;
    if (ch) *ch = f[13];
    if (ll) *ll = f[4] == 0;
    if (q) *q = f[14];
    return SQI_OK;
}

static uint8_t clip8(double v) { v = nearbyint(v); return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

int sqi_decode(const uint8_t *f, size_t n, uint8_t *out) {
    int w, h, ch, ll, q, r;
    if ((r = sqi_info(f, n, &w, &h, &ch, &ll, &q))) return r;
    if (!out) return SQI_EARG;
    init_tables();
    size_t N = (size_t)w * h, pos = HDR, sn;
    const uint8_t *s;
    int alpha = ch == 2 || ch == 4, nc = ch >= 3 ? 3 : 1;
    if (ll) {
        if ((r = get_stream(f, n, &pos, &s, &sn))) return r;
        int ycc = q == 1 && nc == 3;
        int16_t *pl = calloc(N * ch, sizeof(int16_t));
        if (!pl) return SQI_ENOMEM;
        Job j = {pl, w, h, ch, ycc, 0, 0, 0};
        if ((r = dec_stream(s, sn, &j))) { free(pl); return r; }
        for (size_t i = 0; i < N; i++) {
            uint8_t *o = out + i * ch;
            if (ycc) {
                int Y = pl[i], co = pl[N + i], cg = pl[2 * N + i];
                int t = Y - (cg >> 1), G = cg + t, B = t - (co >> 1), R = B + co;
                o[0] = clip8(R); o[1] = clip8(G); o[2] = clip8(B);
            } else for (int c = 0; c < nc; c++) o[c] = clip8(pl[c * N + i]);
            if (alpha) o[ch - 1] = clip8(pl[(size_t)(ch - 1) * N + i]);
        }
        free(pl);
        return SQI_OK;
    }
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
