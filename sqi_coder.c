/* Squish (.sqi) entropy core: context-adaptive binary range coder + context models.
 * Not compiled on its own: sqi_codec.c #includes it (single translation unit).
 * Encoder and decoder share one code path per mode (enc flag), so they cannot drift apart. */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>

#define PB 16
#define PONE (1 << PB)
#define SH_FAST 4
#define SH_SLOW 7
#define MAXK 18

/* two-rate adaptive probability of a 0 bit (16-bit each): fast tracks local stats, slow gives precision */
typedef struct { uint16_t f, s; } prob;
static uint32_t pget(const prob *p) { return ((uint32_t)p->f + p->s) >> 1; }
static void pupd(prob *p, int b) {
    if (!b) { p->f += (PONE - p->f) >> SH_FAST; p->s += (PONE - p->s) >> SH_SLOW; }
    else { p->f -= p->f >> SH_FAST; p->s -= p->s >> SH_SLOW; }
}

/* ---------------- range coder (LZMA style) ---------------- */
typedef struct { uint64_t low; uint32_t range; uint8_t cache; uint64_t csize;
                 uint8_t *out; size_t pos, cap; int overflow; } Enc;
typedef struct { uint32_t range, code; const uint8_t *in; size_t pos, n; } Dec;

static void put(Enc *e, uint8_t b) { if (e->pos < e->cap) e->out[e->pos++] = b; else e->overflow = 1; }
static void shift_low(Enc *e) {
    if ((uint32_t)e->low < 0xFF000000u || (e->low >> 32)) {
        uint8_t carry = (uint8_t)(e->low >> 32), t = e->cache;
        do { put(e, (uint8_t)(t + carry)); t = 0xFF; } while (--e->csize);
        e->cache = (uint8_t)(e->low >> 24);
    }
    e->csize++;
    e->low = (e->low & 0x00FFFFFFu) << 8;
}
static void enc_init(Enc *e, uint8_t *out, size_t cap) {
    e->low = 0; e->range = 0xFFFFFFFFu; e->cache = 0; e->csize = 1;
    e->out = out; e->pos = 0; e->cap = cap; e->overflow = 0;
}
static void enc_flush(Enc *e) { for (int i = 0; i < 5; i++) shift_low(e); }
static uint8_t rd(Dec *d) { return d->pos < d->n ? d->in[d->pos++] : 0; } /* past end reads 0: no OOB */
static void dec_init(Dec *d, const uint8_t *in, size_t n) {
    d->in = in; d->n = n; d->pos = 0; d->range = 0xFFFFFFFFu; d->code = 0;
    for (int i = 0; i < 5; i++) d->code = (d->code << 8) | rd(d);
}

typedef struct { int enc; Enc e; Dec d; } RC;

/* code one bit with adaptive probability p (of a 0 bit) */
static int bit(RC *c, prob *p, int b) {
    if (c->enc) {
        Enc *e = &c->e; uint32_t bound = (e->range >> PB) * pget(p);
        if (!b) e->range = bound; else { e->low += bound; e->range -= bound; }
        pupd(p, b);
        while (e->range < (1u << 24)) { e->range <<= 8; shift_low(e); }
        return b;
    } else {
        Dec *d = &c->d; uint32_t bound = (d->range >> PB) * pget(p);
        if (d->code < bound) { d->range = bound; b = 0; }
        else { d->code -= bound; d->range -= bound; b = 1; }
        pupd(p, b);
        while (d->range < (1u << 24)) { d->range <<= 8; d->code = (d->code << 8) | rd(d); }
        return b;
    }
}
/* equiprobable bit */
static int direct(RC *c, int b) {
    if (c->enc) {
        Enc *e = &c->e; e->range >>= 1; if (b) e->low += e->range;
        while (e->range < (1u << 24)) { e->range <<= 8; shift_low(e); }
        return b;
    } else {
        Dec *d = &c->d; d->range >>= 1; b = d->code >= d->range; if (b) d->code -= d->range;
        while (d->range < (1u << 24)) { d->range <<= 8; d->code = (d->code << 8) | rd(d); }
        return b;
    }
}

/* ---------------- adaptive integer binarization ---------------- */
typedef struct { prob zero, sign, bk[MAXK], mt[MAXK][3]; } IM;

static void probs_init(void *p, size_t bytes) {
    prob *q = (prob *)p; for (size_t i = 0; i < bytes / sizeof(prob); i++) q[i].f = q[i].s = PONE / 2;
}

/* nonzero value: sign, Exp-Golomb bucket in adaptive unary, top 2 mantissa bits adaptive, rest direct */
static int nz(RC *c, IM *m, int v) {
    int s = bit(c, &m->sign, v < 0);
    unsigned a = v < 0 ? (unsigned)-v : (unsigned)v;
    int k = 0;
    if (c->enc) { k = 31 - __builtin_clz(a); for (int i = 0; i < k; i++) bit(c, &m->bk[i], 1); if (k < MAXK - 1) bit(c, &m->bk[k], 0); }
    else { while (k < MAXK - 1 && bit(c, &m->bk[k], 1)) k++; }
    unsigned r = 1; int node = 0;
    for (int i = k - 1; i >= 0; i--) {
        int depth = k - 1 - i, b = (a >> i) & 1;
        if (depth == 0) { b = bit(c, &m->mt[k][0], b); node = 1 + b; }
        else if (depth == 1) b = bit(c, &m->mt[k][node], b);
        else b = direct(c, b);
        r = (r << 1) | (unsigned)b;
    }
    return s ? -(int)r : (int)r;
}
static int sint(RC *c, IM *m, int v) {
    if (!bit(c, &m->zero, v != 0)) return 0;
    return nz(c, m, v);
}

static int iabs(int x) { return x < 0 ? -x : x; }

/* ---------------- lossless: MED prediction + context modeling + bias correction ---------------- */
#define NACT 12
#define NLUM 4
static int qact(int a) {
    static const int th[NACT - 1] = {0, 2, 4, 7, 11, 17, 26, 40, 60, 95, 150};
    int i = 0; while (i < NACT - 1 && a > th[i]) i++; return i;
}
static int qlum(int a) { return a == 0 ? 0 : a <= 2 ? 1 : a <= 8 ? 2 : 3; }

/* Exact-match model for graphics/text: hash of the 4-neighborhood (all planes) remembers the
 * whole pixel that last followed it. One hit flag replaces all residuals on a hit. Photos rarely
 * hit, and the flag's probability then drops to near-zero cost. */
#define HBITS 20
#define NPRED 4
static void preds(int W, int N, int NW, int NE, int *pk) {
    int mx = W > N ? W : N, mn = W > N ? N : W;
    pk[0] = NW >= mx ? mn : NW <= mn ? mx : W + N - NW;  /* MED: edges */
    pk[1] = (W + N + 1) >> 1;                            /* average: noise */
    pk[2] = (W + NE + 1) >> 1;                           /* diagonal */
    pk[3] = W + ((NE - NW) >> 1);                        /* gradient along row */
}
typedef struct { int16_t v[4]; uint8_t cnt, valid; } HE;

static int lossless(RC *c, int16_t *pl, int w, int h, int np, int ycc) {
    /* largest row buffer below is perr: np * NPRED * 2 * w int16. Refuse sizes that wrap size_t (32-bit/wasm). */
    if ((uint64_t)np * NPRED * 2 * (uint64_t)w * sizeof(int16_t) > SIZE_MAX) return -1;
    size_t n = (size_t)w * h;
    int nctx = NACT * NLUM;
    IM *ms = malloc(sizeof(IM) * nctx * np);
    int *S = calloc((size_t)nctx * np, sizeof(int)), *N = calloc((size_t)nctx * np, sizeof(int));
    int *errp = calloc((size_t)np * 2 * w, sizeof(int)); /* per plane: current + previous row */
    int16_t *perr = calloc((size_t)np * NPRED * 2 * w, sizeof(int16_t)); /* per plane/predictor abs error, 2 rows */
    HE *ht = calloc((size_t)1 << HBITS, sizeof(HE));
    prob hitp[8];
    if (!ms || !S || !N || !errp || !ht || !perr) { free(ms); free(S); free(N); free(errp); free(ht); free(perr); return -1; }
    probs_init(ms, sizeof(IM) * nctx * np);
    probs_init(hitp, sizeof hitp);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        size_t i = (size_t)y * w + x;
        int Wv[4], Nv[4], NWv[4], NEv[4], flat = 1;
        uint32_t hs = 2166136261u;
        for (int p = 0; p < np; p++) {
            int16_t *P = pl + (size_t)p * n;
            int W  = x > 0 ? P[i - 1] : (y > 0 ? P[i - w] : 0);
            int Nn = y > 0 ? P[i - w] : W;
            int NW = (x > 0 && y > 0) ? P[i - w - 1] : Nn;
            int NE = (y > 0 && x < w - 1) ? P[i - w + 1] : Nn;
            Wv[p] = W; Nv[p] = Nn; NWv[p] = NW; NEv[p] = NE;
            flat &= W == Nn && Nn == NW && Nn == NE;
            hs = (hs ^ (uint16_t)W) * 16777619u; hs = (hs ^ (uint16_t)Nn) * 16777619u;
            hs = (hs ^ (uint16_t)NW) * 16777619u; hs = (hs ^ (uint16_t)NE) * 16777619u;
        }
        HE *he = &ht[hs >> (32 - HBITS)];
        int hit = 0;
        if (he->valid) {
            prob *hp = &hitp[(he->cnt > 3 ? 3 : he->cnt) * 2 + flat];
            if (c->enc) { hit = 1; for (int p = 0; p < np; p++) hit &= pl[(size_t)p * n + i] == he->v[p]; }
            hit = bit(c, hp, hit);
        }
        int *ecur, *eprev;
        if (hit) {
            for (int p = 0; p < np; p++) {
                if (!c->enc) pl[(size_t)p * n + i] = he->v[p];
                errp[((size_t)p * 2 + (y & 1)) * w + x] = 0;
                int pk[NPRED]; preds(Wv[p], Nv[p], NWv[p], NEv[p], pk);
                for (int k = 0; k < NPRED; k++) {
                    int ek = iabs(he->v[p] - pk[k]);
                    perr[(((size_t)p * NPRED + k) * 2 + (y & 1)) * w + x] = (int16_t)(ek > 32767 ? 32767 : ek);
                }
            }
            if (he->cnt < 255) he->cnt++;
            continue;
        }
        int esum = 0;
        for (int p = 0; p < np; p++) {
            int16_t *P = pl + (size_t)p * n;
            int W = Wv[p], Nn = Nv[p], NW = NWv[p], NE = NEv[p];
            /* blend predictors, weight = 1/(local error)^2 over W, N, NW, NE neighbors */
            int pk[NPRED]; preds(W, Nn, NW, NE, pk);
            int64_t num = 0, den = 0;
            for (int k = 0; k < NPRED; k++) {
                int16_t *rc = perr + (((size_t)p * NPRED + k) * 2 + (y & 1)) * w;
                int16_t *rp = perr + (((size_t)p * NPRED + k) * 2 + !(y & 1)) * w;
                int64_t sk = 1 + (x > 0 ? rc[x - 1] : 0) + (y > 0 ? rp[x] : 0)
                           + (y > 0 && x > 0 ? rp[x - 1] : 0) + (y > 0 && x < w - 1 ? rp[x + 1] : 0);
                int64_t wk = ((int64_t)1 << 40) / (sk * sk);
                num += wk * pk[k]; den += wk;
            }
            int pred = (int)((num >= 0 ? num + den / 2 : num - den / 2) / den);
            ecur = errp + ((size_t)p * 2 + (y & 1)) * w; eprev = errp + ((size_t)p * 2 + !(y & 1)) * w;
            int eW = x > 0 ? ecur[x - 1] : 0, eN = y > 0 ? eprev[x] : 0;
            int act = iabs(W - NW) + iabs(Nn - NW) + iabs(Nn - NE) + eW + eN;
            int ctx = qact(act) * NLUM + ((ycc && (p == 1 || p == 2)) ? qlum(esum) : 0);
            IM *m = &ms[(size_t)p * nctx + ctx];
            int *Sx = &S[(size_t)p * nctx + ctx], *Nx = &N[(size_t)p * nctx + ctx];
            int corr = 0;
            if (*Nx) corr = *Sx >= 0 ? (*Sx + *Nx / 2) / *Nx : -((-*Sx + *Nx / 2) / *Nx);
            int v, pr = pred + corr;
            if (c->enc) { v = P[i]; sint(c, m, v - pr); }
            else { v = pr + sint(c, m, 0); P[i] = (int16_t)v; v = P[i]; }
            int e = iabs(v - pr);
            *Sx += v - pred; if (++*Nx >= 32) { *Sx /= 2; *Nx /= 2; }
            ecur[x] = e;
            if (ycc && p < 2) esum += e;
            for (int k = 0; k < NPRED; k++) {
                int ek = iabs(v - pk[k]);
                perr[(((size_t)p * NPRED + k) * 2 + (y & 1)) * w + x] = (int16_t)(ek > 32767 ? 32767 : ek);
            }
        }
        for (int p = 0; p < np; p++) he->v[p] = pl[(size_t)p * n + i];
        he->cnt = 0; he->valid = 1;
    }
    free(ms); free(S); free(N); free(errp); free(ht); free(perr);
    return 0;
}

/* ---------------- lossy: zigzag-ordered 8x8 DCT coefficient blocks ---------------- */
#define NBAND 10
static const uint8_t BAND[64] = {
    0, 0, 1, 2, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
static int qlast(int a) { return a == 0 ? 0 : a <= 2 ? 1 : a <= 6 ? 2 : a <= 14 ? 3 : a <= 29 ? 4 : 5; }
static int qdc(int a) { return a == 0 ? 0 : a <= 2 ? 1 : a <= 6 ? 2 : a <= 15 ? 3 : a <= 40 ? 4 : 5; }

typedef struct {
    IM dc[6];
    prob last[6][64];
    prob sig[NBAND][4][3];
    IM mag[NBAND][4][3];
} CM;

static int coeffs(RC *c, int16_t *bl, int nb, int bw) {
    CM *m = malloc(sizeof(CM));
    uint8_t *lasts = calloc(nb ? nb : 1, 1);
    if (!m || !lasts) { free(m); free(lasts); return -1; }
    probs_init(m, sizeof(CM));
    for (int b = 0; b < nb; b++) {
        int16_t *B = bl + (size_t)b * 64;
        int hasL = b % bw > 0, hasT = b >= bw;
        int16_t *L = hasL ? B - 64 : NULL, *T = hasT ? B - (size_t)bw * 64 : NULL;
        /* DC: MED over left/top/top-left DCs */
        int pred = 0, grad = 0;
        if (hasL && hasT) {
            int l = L[0], t = T[0], tl = (T - 64)[0];
            int mx = l > t ? l : t, mn = l > t ? t : l;
            pred = tl >= mx ? mn : tl <= mn ? mx : l + t - tl; grad = iabs(l - t);
        } else if (hasL) pred = L[0]; else if (hasT) pred = T[0];
        IM *dcm = &m->dc[qdc(grad)];
        if (c->enc) sint(c, dcm, B[0] - pred);
        else { for (int k = 0; k < 64; k++) B[k] = 0; B[0] = (int16_t)(pred + sint(c, dcm, 0)); }
        /* last nonzero AC position, 6-bit tree conditioned on neighbors' last */
        int last = 0;
        if (c->enc) for (int k = 63; k > 0; k--) if (B[k]) { last = k; break; }
        int lc = qlast(((hasL ? lasts[b - 1] : 0) + (hasT ? lasts[b - bw] : 0) + 1) / 2);
        int node = 1, got = 0;
        for (int i = 5; i >= 0; i--) { int bb = bit(c, &m->last[lc][node], (last >> i) & 1); node = node * 2 + bb; got = got * 2 + bb; }
        last = got; lasts[b] = (uint8_t)last;
        for (int k = 1; k <= last; k++) {
            int nn = (hasL ? iabs(L[k]) : 0) + (hasT ? iabs(T[k]) : 0); if (nn > 3) nn = 3;
            int pv = iabs(B[k - 1]); if (k == 1) pv = 0; if (pv > 2) pv = 2;
            int bd = BAND[k];
            int isnz = 1;
            if (k < last) isnz = bit(c, &m->sig[bd][nn][pv], B[k] != 0);
            if (isnz) {
                int v = nz(c, &m->mag[bd][nn][pv], B[k]);
                if (!c->enc) B[k] = (int16_t)v;
            }
        }
    }
    free(m); free(lasts);
    return 0;
}
