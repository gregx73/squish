/* Squish (.sqi) lossless coder v3: many small models predict each bit, a logistic mixer blends them.
 * Included by sqi_codec.c after sqi_coder.c (uses its range coder). Integer arithmetic only, so every
 * platform decodes the same pixels. Encoder and decoder share one code path per mode (RC.enc). */
#include <sched.h>
#include <stdatomic.h>
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#define PLANE_THREADS 0   /* WebAssembly without threads: planes run one after another */
#else
#define PLANE_THREADS 1
#endif

/* ---------------- logistic tables: st = ln(p/(1-p)) in Q8, p = P(bit is 1) in 16 bits ---------------- */
#define STMAX 2815
static uint16_t SQ[2 * STMAX + 2];
static int16_t STR[4096 * 4];
static int RECIP[256];
static void build_mix_tables(void) {
    uint64_t x = (uint64_t)1 << 40;                       /* e^(-k/256) in Q40 */
    for (int k = 0; k <= STMAX; k++) {
        uint32_t p = (uint32_t)(((uint64_t)1 << 56) / ((((uint64_t)1 << 40) + x)));
        if (p > 65535) p = 65535;
        SQ[STMAX + k] = (uint16_t)p; SQ[STMAX - k] = (uint16_t)(65536 - p);
        x = (x >> 20) * 1044488 + (((x & 0xFFFFF) * 1044488) >> 20);   /* 1044488 = 2^20 e^(-1/256) */
    }
    int s = -STMAX;
    for (int i = 0; i < 16384; i++) {
        while (s < STMAX && SQ[STMAX + s] < i * 4 + 2) s++;
        STR[i] = (int16_t)s;
    }
    for (int i = 0; i < 256; i++) RECIP[i] = 65536 * 2 / (2 * i + 3);
}
static inline int squash(int s) { return SQ[STMAX + (s > STMAX ? STMAX : s < -STMAX ? -STMAX : s)]; }
static inline int stretch(int p) { return STR[p >> 2]; }

static int mbit(RC *c, int p1, int b) {                   /* code one bit, p1 = P(1), 16 bits */
    uint32_t p = p1 < 1 ? 1 : p1 > 65535 ? 65535 : (uint32_t)p1;
    if (c->enc) {
        Enc *e = &c->e; uint32_t bound = (e->range >> 16) * p;
        if (b) e->range = bound; else { e->low += bound; e->range -= bound; }
        while (e->range < (1u << 24)) { e->range <<= 8; shift_low(e); }
    } else {
        Dec *d = &c->d; uint32_t bound = (d->range >> 16) * p;
        if (d->code < bound) { d->range = bound; b = 1; } else { d->code -= bound; d->range -= bound; b = 0; }
        while (d->range < (1u << 24)) { d->range <<= 8; d->code = (d->code << 8) | rd(d); }
    }
    return b;
}

/* adaptive probability: p in the high 16 bits, 10-bit check, 6-bit count */
typedef uint32_t Ctr;
#define CTR0 0x80000000u
static inline void ctr_upd(Ctr *t, int b, int lim) {
    int p = (int)(*t >> 16), n = *t & 63;
    p += (((b ? 65535 : 0) - p) * (RECIP[n] >> 2)) >> 14;
    if (n < lim) n++;
    *t = (uint32_t)p << 16 | (*t & 0xFFC0) | (uint32_t)n;
}

/* ---------------- mixer: NS weight sets picked by selectors, then a small second layer ---------------- */
#define MAXIN 32
#define MAXSET 4
#define WMAX (1 << 19)   /* keeps 32 inputs of +-2815 within 32 bits */
typedef struct {
    int nin, ns, lr;
    int32_t *w[MAXSET]; int sel[MAXSET], out[MAXSET], pr[MAXSET];
    int32_t *w2; int sel2;
    int32_t x[MAXIN];
    int p;
} Mix;
static void mix_free(Mix *m) { for (int i = 0; i < MAXSET; i++) free(m->w[i]); free(m->w2); }
static int mix_init(Mix *m, int nin, int ns, const int *size, int size2, int lr, int w0) {
    memset(m, 0, sizeof *m); m->nin = nin; m->ns = ns; m->lr = lr;
    for (int s = 0; s < ns; s++) {
        size_t k = (size_t)size[s] * nin;
        if (!(m->w[s] = malloc(k * sizeof(int32_t)))) return -1;
        for (size_t i = 0; i < k; i++) m->w[s][i] = w0;
    }
    if (!(m->w2 = malloc((size_t)size2 * ns * sizeof(int32_t)))) return -1;
    for (int i = 0; i < size2 * ns; i++) m->w2[i] = 65536 / ns;
    return 0;
}
static int mix_p(Mix *m) {
    int64_t t = 0;
    for (int s = 0; s < m->ns; s++) {
        const int32_t *w = m->w[s] + (size_t)m->sel[s] * m->nin; int32_t d = 0;
        for (int i = 0; i < m->nin; i++) d += (w[i] >> 5) * m->x[i];
        d >>= 11; int o = d > STMAX ? STMAX : d < -STMAX ? -STMAX : d;
        m->out[s] = o; m->pr[s] = squash(o);
        t += (int64_t)m->w2[m->sel2 * m->ns + s] * o;
    }
    t >>= 16; m->p = squash(t > STMAX ? STMAX : t < -STMAX ? -STMAX : (int)t);
    return m->p;
}
static void mix_upd(Mix *m, int b) {
    int y = b ? 65535 : 0, e2 = y - m->p;
    for (int s = 0; s < m->ns; s++) {
        int32_t *w = m->w[s] + (size_t)m->sel[s] * m->nin; int e = (y - m->pr[s]) * m->lr >> 4;
        for (int i = 0; i < m->nin; i++) { int32_t v = w[i] + ((m->x[i] * e + 8192) >> 14); w[i] = v > WMAX ? WMAX : v < -WMAX ? -WMAX : v; }
        int32_t *w2 = &m->w2[m->sel2 * m->ns + s], v2 = *w2 + ((m->out[s] * e2 + 65536) >> 17);
        *w2 = v2 > WMAX ? WMAX : v2 < -WMAX ? -WMAX : v2;
    }
}

/* final correction: maps (context, probability) to what actually happened */
typedef struct { uint16_t *t; int idx, w; } Apm;
#define APMN 24
static int apm_init(Apm *a, int n) {
    if (!(a->t = malloc((size_t)n * APMN * 2))) return -1;
    for (int i = 0; i < n * APMN; i++) a->t[i] = (uint16_t)squash((i % APMN) * 256 - STMAX);
    return 0;
}
static int apm_p(Apm *a, int p, int cx) {
    int s = stretch(p) + STMAX; int k = s >> 8; a->w = s & 255; if (k > APMN - 2) { k = APMN - 2; a->w = 255; }
    a->idx = cx * APMN + k;
    return (a->t[a->idx] * (256 - a->w) + a->t[a->idx + 1] * a->w) >> 8;
}
static void apm_upd(Apm *a, int b) {
    uint16_t *t = &a->t[a->idx + (a->w > 127)];
    *t = (uint16_t)(*t + (((b ? 65535 : 0) - *t) >> 6));
}

/* ======================== photo path ======================== */
/* Online least squares: exponentially decayed normal equations, solved by warm-started Gauss-Seidel steps.
 * x and the target are relative to a local base, |.| <= 510, so A and b stay below 2^31. */
#define NOLS 3
#define OMAX 24
typedef struct { int n, sh, mul, base; int32_t A[OMAX][OMAX], b[OMAX], w[OMAX], x[OMAX]; } Ols;
static void ols_init(Ols *o, int n, int sh) { memset(o, 0, sizeof *o); o->n = n; o->sh = sh; o->mul = sh > 8 ? 4 : 16; }
static int ols_pred(const Ols *o) {   /* Q6 */
    int64_t s = 0; for (int i = 0; i < o->n; i++) s += (int64_t)o->w[i] * o->x[i];
    return o->base * 64 + (int)(s >> 10);
}
#define SWEEP 4          /* refresh every 4th weight per pixel: 0.1% larger files, much faster */
static void ols_upd(Ols *o, int v, int phase) {
    int n = o->n, sh = o->sh, half = 1 << (sh - 1); v -= o->base;
    for (int i = 0; i < n; i++) {
        int32_t xi = o->x[i] * o->mul, *A = o->A[i];
        for (int j = 0; j < n; j++) A[j] += xi * o->x[j] - ((A[j] + half) >> sh);
        o->b[i] += xi * v - ((o->b[i] + half) >> sh);
    }
    for (int i = phase % SWEEP; i < n; i += SWEEP) {
        int64_t r = 0; const int32_t *A = o->A[i];
        for (int j = 0; j < n; j++) r += (int64_t)A[j] * o->w[j];
        int64_t nw = o->w[i] + ((int64_t)o->b[i] * 65536 - r) / ((int64_t)A[i] + (A[i] >> 8) + 256 * o->mul);
        o->w[i] = nw > (1 << 20) ? (1 << 20) : nw < -(1 << 20) ? -(1 << 20) : (int32_t)nw;
    }
}

#define NSUB 8           /* sub-predictors that get blended */
#define NPAR 4           /* inputs from logistic distributions around a prediction */
#define NCT 10           /* inputs from adaptive counters */
#define NNODE 48
static int q9(int d) { int a = iabs(d), q = a == 0 ? 0 : a <= 2 ? 1 : a <= 6 ? 2 : a <= 16 ? 3 : 4; return d < 0 ? 4 - q : 4 + q; }
static int lg2q(int a) {   /* log scale, 4 steps per octave */
    if (a < 4) return a;
    int k = 31 - __builtin_clz((unsigned)a); return (k - 1) * 4 + ((a >> (k - 2)) & 3);
}
static inline int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static inline int sgq(int v, int d, int r) { return clampi(v / d, -r, r + 1) + r; }

typedef struct { int mu; int64_t inv; } Par;
static inline void par_set(Par *q, int mu, int s) { q->mu = mu; q->inv = (256 << 16) / s; }
static inline int cdf(const Par *q, int v) {   /* P(X <= v) */
    int64_t z = ((v * 64 + 32 - q->mu) * q->inv) >> 16; return squash(z > STMAX ? STMAX : z < -STMAX ? -STMAX : (int)z);
}

/* Everything one color plane needs. Planes are separate streams: plane p only looks at finished pixels of
 * planes p-1 and p-2, so decoders may run them on parallel threads (or one after another). */
typedef struct Photo {
    RC *c; int16_t *pl, *err; int w, h, np, p, ycc;   /* err: final prediction errors of all planes, Q6 */
    int32_t *se, *bias; Ctr *ct; Ols *ol; Mix mx; Apm ap[2];
    atomic_size_t *done;                              /* pixels finished, per plane */
} Photo;
static void photo_free(Photo *t) {
    free(t->se); free(t->bias); free(t->ct); free(t->ol); mix_free(&t->mx); free(t->ap[0].t); free(t->ap[1].t);
}
static int photo_init(Photo *t) {
    static const int sz[3] = {NNODE * 24, NNODE * 16, NNODE * 9};
    size_t nc = (size_t)NCT * 4096 * NNODE;
    int indep = t->p == 0 || (t->np != 3 && t->p == t->np - 1);
    t->se = calloc((size_t)(NSUB + 1) * 2 * ((size_t)t->w + 8), sizeof(int32_t));
    t->bias = calloc(2 * 2048 * 2, sizeof(int32_t));
    t->ct = malloc(nc * sizeof(Ctr)); t->ol = malloc(NOLS * sizeof(Ols));
    if (!t->se || !t->bias || !t->ct || !t->ol || mix_init(&t->mx, NPAR + NCT + 1, 3, sz, NNODE, 6, 65536 / 5)
        || apm_init(&t->ap[0], NNODE * 64) || apm_init(&t->ap[1], NNODE * 64)) return -1;
    for (size_t i = 0; i < nc; i++) t->ct[i] = CTR0;
    ols_init(&t->ol[0], indep ? 12 : t->p == 1 ? 16 : 20, 7);
    ols_init(&t->ol[1], indep ? 18 : t->p == 1 ? 20 : 24, 10);
    ols_init(&t->ol[2], indep ? 6 : 10, 5);
    return 0;
}

/* pixel at (x+dx, y+dy), dy < 0; edges repeat, above the image is the left neighbor */
static inline int above(const int16_t *Q, int x, int y, int w, int dx, int dy) {
    if (y + dy < 0) return x > 0 ? Q[(size_t)y * w + x - 1] : y > 0 ? Q[(size_t)(y - 1) * w] : 0;
    return Q[(size_t)(y + dy) * w + clampi(x + dx, 0, w - 1)];
}

static void *photo_plane(void *arg) {
    Photo *t = arg; RC *c = t->c; const int w = t->w, h = t->h, p = t->p, ycc = t->ycc;
    const size_t n = (size_t)w * h, stride = (size_t)w + 8;
    const int indep = p == 0 || (t->np != 3 && p == t->np - 1), chroma = ycc && (p == 1 || p == 2);
    const int lo = chroma ? -255 : 0, hi = 255;
    int16_t *P = t->pl + (size_t)p * n, *Q = p ? P - n : NULL, *R = p > 1 ? Q - n : NULL;
    int16_t *e0p = t->err + (size_t)p * n, *e1p = p ? e0p - n : NULL, *e2p = p > 1 ? e1p - n : NULL;
    Mix *M = &t->mx;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        size_t i = (size_t)y * w + x;
        if (!(x & 63)) {
            atomic_store_explicit(&t->done[p], i, memory_order_release);
            if (p) { size_t need = i + (w - x < 64 ? w - x : 64); while (atomic_load_explicit(&t->done[p - 1], memory_order_acquire) < need) sched_yield(); }
        }
#define AT(Q, dx, dy) above(Q, x, y, w, dx, dy)
        int N = AT(P, 0, -1), W = x > 0 ? P[i - 1] : N, WW = x > 1 ? P[i - 2] : W, WWW = x > 2 ? P[i - 3] : WW;
        int NW = AT(P, -1, -1), NE = AT(P, 1, -1), NN = AT(P, 0, -2), NNE = AT(P, 1, -2), NEE = AT(P, 2, -1);
        int NWW = AT(P, -2, -1), NNW = AT(P, -1, -2), NNN = AT(P, 0, -3);
        /* least-squares inputs, relative to a local mean so the DC level drops out */
        int base = (W + N + 1) >> 1, qW = 0, qN = 0;
        int32_t X[OMAX] = {0};
        if (indep) {
            int v[18] = {W, N, NW, NE, WW, NN, NNE, NEE, NWW, NNW, WWW, NNN, AT(P, 3, -1), AT(P, 2, -2), AT(P, -2, -2), AT(P, 1, -3), AT(P, -1, -3), AT(P, -3, -1)};
            for (int k = 0; k < 18; k++) X[k] = v[k] - base;
        } else {
            int m = 0; qN = AT(Q, 0, -1); qW = x > 0 ? Q[i - 1] : qN; int qb = (qW + qN + 1) >> 1;
            X[m++] = Q[i] - qb; X[m++] = W - base; X[m++] = N - base; X[m++] = NW - base; X[m++] = NE - base;
            X[m++] = qW - qb; X[m++] = AT(Q, -1, -1) - qb; X[m++] = AT(Q, 1, -1) - qb; X[m++] = WW - base; X[m++] = NN - base;
            if (R) {
                int rN = AT(R, 0, -1), rW = x > 0 ? R[i - 1] : rN, rb = (rW + rN + 1) >> 1;
                X[m++] = R[i] - rb; X[m++] = rW - rb; X[m++] = AT(R, -1, -1) - rb; X[m++] = AT(R, 1, -1) - rb;
            }
            int v[10] = {NNE - base, NEE - base, NWW - base, NNW - base, (x > 1 ? Q[i - 2] : qW) - qb, AT(Q, 0, -2) - qb, WWW - base, NNN - base, AT(Q, 2, -1) - qb, AT(Q, 1, -2) - qb};
            for (int k = 0; k < 10; k++) X[m++] = v[k];
        }
        int sub[NSUB], pk[4]; preds(W, N, NW, NE, pk);
        for (int o = 0; o < NOLS; o++) { t->ol[o].base = base; memcpy(t->ol[o].x, X, sizeof X); sub[o] = clampi(ols_pred(&t->ol[o]), lo * 64, hi * 64); }
        sub[3] = pk[0] * 64; sub[4] = pk[1] * 64; sub[5] = clampi(W + NE - N, lo, hi) * 64; sub[6] = clampi(2 * N - NN, lo, hi) * 64;
        sub[7] = clampi(indep || ycc ? pk[3] : Q[i] + ((W - qW + N - qN) >> 1), lo, hi) * 64;
        /* blend, weight = 1 / (recent local error)^3 */
#define ER(k, dy) (t->se + ((size_t)(k) * 2 + ((y + (dy)) & 1)) * stride + 4 + x)
        int64_t num = 0, den = 0; int loc[NSUB];
        for (int k = 0; k < NSUB; k++) {
            int32_t *r0 = ER(k, 0), *r1 = ER(k, 1);
            loc[k] = r0[-1] * 2 + r0[-2] + r1[0] * 2 + r1[-1] + r1[1] + r1[2];
            int64_t s = loc[k] / 8 + 4, wk = ((int64_t)1 << 44) / (s * s * s) + 1;
            num += wk * sub[k]; den += wk;
        }
        int mu0 = (int)((num + den / 2) / den), mu = mu0;
        int32_t *r0 = ER(NSUB, 0), *r1 = ER(NSUB, 1);   /* signed final errors, Q6 */
        int aW = iabs(r0[-1]), aN = iabs(r1[0]);
        int act = aW * 3 + aN * 3 + iabs(r1[-1]) * 2 + iabs(r1[1]) * 2 + iabs(r0[-2]) + iabs(r1[2]);
        int grad = iabs(W - NW) + iabs(N - NW) + iabs(N - NE), qa = clampi(lg2q(act >> 6), 0, 31);
        int tex = (W * 64 > mu) | (N * 64 > mu) << 1 | (NW * 64 > mu) << 2 | (NE * 64 > mu) << 3 | (WW * 64 > mu) << 4 | (NN * 64 > mu) << 5;
        int rp = p ? e1p[i] : 0, rp2 = p > 1 ? e2p[i] : 0;
        int32_t *B1 = t->bias + (tex * 8 + qa / 4) * 2;
        int32_t *B2 = t->bias + (2048 + q9(rp / 64) * 81 + q9(r0[-1] / 64) * 9 + q9(r1[0] / 64)) * 2;
        mu = clampi(mu + (B1[0] / (B1[1] + 4) + B2[0] / (B2[1] + 4)) / 2, lo * 64, hi * 64);
        int m = clampi((mu + 32) >> 6, lo, hi);
        int sc = act * 2 + grad * 16 + iabs(rp) * 12, qs = clampi(lg2q(sc >> 7), 0, 47);
        int qg = clampi(lg2q(grad), 0, 31), qr = clampi(lg2q(iabs(rp) >> 5), 0, 31), qr2 = clampi(lg2q(iabs(rp2) >> 5), 0, 15);
        Par pr[NPAR]; int Fa[NPAR], Fb[NPAR];
        par_set(&pr[0], mu, 20 + sc / 40); par_set(&pr[1], sub[0], 20 + loc[0] / 13);
        par_set(&pr[2], sub[1], 20 + loc[1] / 13); par_set(&pr[3], mu, 12 + (aW + aN) / 4);
        for (int k = 0; k < NPAR; k++) { Fa[k] = 0; Fb[k] = 65536; }
        int cx[NCT] = {
            qs * 8 + ((mu >> 3) & 7),
            qa * 32 + qg,
            sgq(r0[-1], 48, 15) * 32 + sgq(r1[0], 48, 15),
            tex * 32 + qa,
            sgq(sub[0] - mu, 16, 15) * 32 + sgq(sub[1] - mu, 16, 15),
            sgq(rp, 32, 31) * 32 + qa,
            sgq(W * 64 - mu, 128, 15) * 32 + sgq(N * 64 - mu, 128, 15),
            (m - lo) * 4 + clampi(qa / 6, 0, 3),
            sgq(rp, 48, 15) * 32 + sgq(rp2, 48, 15),
            (qr * 8 + qr2 / 2) * 8 + qa / 4};
        Ctr *cp[NCT]; for (int k = 0; k < NCT; k++) cp[k] = t->ct + ((size_t)k * 4096 + (size_t)cx[k]) * NNODE;
        int s0 = clampi(qs / 2, 0, 23), s1 = qr / 2, s2 = clampi(lg2q(iabs(sub[0] - sub[1]) >> 3) / 2, 0, 8);
        /* find v in [lo, hi] by yes/no questions "v > cut?": which side of m, doubling steps outward, then bisection */
        int v = P[i], a = lo, b = hi, node = 0, dir = 0, step = 1, phase = 0, first = 0;
        while (a < b) {
            int cut = phase == 0 ? (m < b ? m : b - 1) : phase > 1 ? (a + b) >> 1 : dir ? (a + step - 1 < b ? a + step - 1 : b - 1) : (b - step > a ? b - step : a);
            int nd = node < NNODE ? node : NNODE - 1, Fc[NPAR];
            for (int k = 0; k < NPAR; k++) {
                Fc[k] = cdf(&pr[k], cut);
                uint32_t up = Fb[k] > Fc[k] ? (uint32_t)(Fb[k] - Fc[k]) : 0, dn = Fc[k] > Fa[k] ? (uint32_t)(Fc[k] - Fa[k]) : 0;
                uint32_t pp = ((up * 4 + 1) << 13) / (up + dn + 1); M->x[k] = STR[pp > 32767 ? 16383 : pp >> 1];
            }
            for (int k = 0; k < NCT; k++) M->x[NPAR + k] = stretch(cp[k][nd] >> 16);
            M->x[NPAR + NCT] = 256;
            M->sel[0] = nd * 24 + s0; M->sel[1] = nd * 16 + s1; M->sel[2] = nd * 9 + s2; M->sel2 = nd;
            int pm = mix_p(M), p1 = apm_p(&t->ap[0], pm, nd * 64 + qs), p2 = apm_p(&t->ap[1], pm, nd * 64 + tex);
            int bt = mbit(c, (pm * 2 + p1 + p2 + 2) >> 2, v > cut);
            mix_upd(M, bt); apm_upd(&t->ap[0], bt); apm_upd(&t->ap[1], bt);
            for (int k = 0; k < NCT; k++) ctr_upd(&cp[k][nd], bt, 60);
            if (bt) { a = cut + 1; memcpy(Fa, Fc, sizeof Fa); } else { b = cut; memcpy(Fb, Fc, sizeof Fb); }
            if (phase == 0) { dir = bt; phase = 1; node = first = 1 + dir * 23; }
            else if (phase == 1) {
                if (bt == dir) { node++; step *= 2; }
                else { int lv = node - first; phase = 2; node = first + 9 + (lv > 1 ? (lv > 4 ? 4 : lv) * 3 - 3 : 0); }
            } else if (phase == 2) { phase = 3; node += 1 + bt; }
            else node = first + 22;
        }
        v = a; if (!c->enc) P[i] = (int16_t)v;
        int e = v * 64 - mu; r0[0] = e; e0p[i] = (int16_t)e;
        if (x == 0) r0[-1] = r0[-2] = e;
        if (x == w - 1) r0[1] = r0[2] = e;
        for (int k = 0; k < NSUB; k++) {
            int32_t *q = ER(k, 0); q[0] = iabs(v * 64 - sub[k]);
            if (x == 0) q[-1] = q[-2] = q[0];
            if (x == w - 1) q[1] = q[2] = q[0];
        }
        B1[0] += v * 64 - mu0; if (++B1[1] >= 128) { B1[0] /= 2; B1[1] /= 2; }
        B2[0] += v * 64 - mu0; if (++B2[1] >= 128) { B2[0] /= 2; B2[1] /= 2; }
        for (int o = 0; o < NOLS; o++) ols_upd(&t->ol[o], v, x + y);
#undef AT
#undef ER
    }
    atomic_store_explicit(&t->done[p], n, memory_order_release);
    return NULL;
}

/* code all planes, each with its own range coder */
static int photo(RC *c, int16_t *pl, int w, int h, int np, int ycc) {
    size_t n = (size_t)w * h; int r = 0, started[4] = {0}; pthread_t th[4]; atomic_size_t done[4];
    int16_t *err = malloc(n * np * sizeof(int16_t)); Photo t[4]; memset(t, 0, sizeof t);
    for (int p = 0; p < np; p++) {
        Photo q = {.c = &c[p], .pl = pl, .err = err, .w = w, .h = h, .np = np, .p = p, .ycc = ycc, .done = done};
        t[p] = q; atomic_init(&done[p], 0);
        if (!err || r) r = -1; else r = photo_init(&t[p]);
    }
    if (!r) {   /* in order, so a plane that cannot get a thread finds its inputs coming or ready */
        for (int p = 0; p < np; p++) {
            if (PLANE_THREADS && p < np - 1 && n > 4096) started[p] = !pthread_create(&th[p], NULL, photo_plane, &t[p]);
            if (!started[p]) photo_plane(&t[p]);
        }
        for (int p = 0; p < np; p++) if (started[p]) pthread_join(th[p], NULL);
    }
    for (int p = 0; p < np; p++) photo_free(&t[p]);
    free(err);
    return r;
}

/* ======================== graphics path ======================== */
/* Pixels are coded whole. Up to 6 candidate colors (from two long-range match models and the neighbors) are
 * tried with one yes/no question each; if none fits, the channels are coded bit by bit. All questions are
 * predicted from hashed contexts of growing neighborhoods. */
#define GCT 12           /* candidate questions: 10 hashed contexts + 2 direct ones */
#define GES 10           /* contexts for bit-by-bit coding */
#define NCAND 6
static inline uint32_t hh(uint32_t h, uint32_t v) { h = (h ^ v) * 0x9E3779B1u; return h ^ (h >> 15); }
static inline Ctr *slot(Ctr *t, int bits, uint32_t h) {   /* hash table lookup; a failed check resets the slot */
    h *= 0x2545F491u; h ^= h >> 13;
    uint32_t ck = (h & 1023) << 6; h *= 0x9E3779B1u;
    Ctr *s = &t[h >> (32 - bits)];
    if ((*s & 0xFFC0) != ck) *s = CTR0 | ck;
    return s;
}
static inline void ctr_in(const Ctr *s, int32_t *x) {     /* two mixer inputs per counter */
    int p = (int)(*s >> 16), n = *s & 63;
    x[0] = stretch(p); x[1] = n == 0 ? 0 : (p - 32768) >> (n > 8 ? 5 : 6);
}
/* packed pixel at (x+dx, y+dy), which must already be coded */
static inline uint32_t gpx(const uint32_t *px, int x, int y, int w, int dx, int dy) {
    if (y + dy < 0 || x + dx < 0) return 0;
    return px[(size_t)(y + dy) * w + (x + dx >= w ? w - 1 : x + dx)];
}

static int graphics(RC *c, int16_t *pl, int w, int h, int np) {
    static const int s1[3] = {NCAND * 32, 1024, NCAND * 64}, s2[2] = {4 * 256, 4 * 8 * 8};
    size_t n = (size_t)w * h; int rc = -1, hb = 18, mb = 16;
    while (hb < 24 && ((size_t)1 << hb) < n * 4) hb++;
    while (mb < 22 && ((size_t)1 << mb) < n) mb++;
    uint32_t *px = calloc(n, 4), *mt[2] = {calloc((size_t)1 << mb, 4), calloc((size_t)1 << mb, 4)};
    Ctr *t = malloc(sizeof(Ctr) << hb), *eq = malloc(NCAND * 4096 * sizeof(Ctr)), *mc = malloc(4096 * sizeof(Ctr));
    Mix mf, me; Apm ap[2] = {{0}}; memset(&mf, 0, sizeof mf); memset(&me, 0, sizeof me);
    if (!px || !t || !mt[0] || !mt[1] || !eq || !mc) goto done;
    if (mix_init(&mf, GCT * 2 + 1, 3, s1, NCAND, 10, 65536 / 6) || mix_init(&me, GES * 2 + 1, 2, s2, 4, 10, 65536 / 5)) goto done;
    if (apm_init(&ap[0], NCAND * 1024) || apm_init(&ap[1], 1024)) goto done;
    for (size_t i = 0; i < (size_t)1 << hb; i++) t[i] = CTR0;
    for (int i = 0; i < NCAND * 4096; i++) eq[i] = CTR0;
    for (int i = 0; i < 4096; i++) mc[i] = CTR0;
    if (c->enc) for (size_t i = 0; i < n; i++) for (int p = 0; p < np; p++) px[i] |= (uint32_t)(pl[(size_t)p * n + i] & 255) << (8 * p);
    size_t mp[2] = {0, 0}; int ml[2] = {0, 0};   /* match models: position and length */
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        size_t i = (size_t)y * w + x;
#define G(dx, dy) gpx(px, x, y, w, dx, dy)
        uint32_t W = x ? px[i - 1] : G(0, -1), N = y ? px[i - w] : W, NW = G(-1, -1), NE = G(1, -1), WW = G(-2, 0), NN = G(0, -2);
        uint32_t NNE = G(1, -2), NEE = G(2, -1), NWW = G(-2, -1), NNW = G(-1, -2), WWW = G(-3, 0), NNN = G(0, -3);
        uint32_t h3 = hh(hh(hh(1, W), N), NW), h4 = hh(h3, NE), h6 = hh(hh(h4, WW), NN);
        uint32_t h11 = hh(hh(hh(hh(hh(h6, NNE), NEE), NWW), NNW), WWW);
        uint32_t h20 = hh(hh(hh(hh(hh(hh(h11, NNN), G(3, -1)), G(-3, -1)), G(2, -2)), G(-2, -2)), G(-4, 0));
        h20 = hh(hh(hh(h20, G(1, -3)), G(-1, -3)), G(4, -1));
        uint32_t hm[2] = {h20, h6}, cand[8], cur = px[i]; int nc = 0, hit = 0;
        for (int k = 0; k < 2; k++) {
            if (ml[k]) mp[k]++;
            else { uint32_t q = mt[k][hm[k] >> (32 - mb)]; if (q) { mp[k] = q; ml[k] = 1; } }
        }
        uint32_t src[8] = {px[mp[0]], px[mp[1]], W, N, NE, NW, NN, WW};
        for (int k = 0; k < 8 && nc < NCAND; k++) {
            int dup = k < 2 && !ml[k];
            for (int q = 0; q < nc; q++) dup |= cand[q] == src[k];
            if (!dup) cand[nc++] = src[k];
        }
        int q0 = ml[0] > 15 ? 15 : ml[0], q1 = ml[1] > 15 ? 15 : ml[1];
        uint32_t cx[GCT - 2] = {h11, h6, h4, h3, hh(hh(2, W), N), hh(hh(hh(3, W), WW), WWW), hh(hh(hh(4, N), NN), NE), 5, h20, hh(hh(7, N), NE)};
        for (int k = 0; k < nc && !hit; k++) {
            uint32_t v = cand[k]; Ctr *s[GCT]; int conf = 0;
            int e = (v == W) | (v == N) << 1 | (v == NW) << 2 | (v == NE) << 3 | (v == WW) << 4 | (v == NN) << 5 | (v == NNE) << 6 | (v == NEE) << 7 | (v == NWW) << 8 | (v == NNW) << 9;
            int mm = (ml[0] && src[0] == v) | (ml[1] && src[1] == v) << 1;
            for (int j = 0; j < GCT - 2; j++) s[j] = slot(t, hb, hh(hh(cx[j] + (uint32_t)j * 77777, v), (uint32_t)k));
            s[GCT - 2] = &eq[k * 4096 + e * 4 + mm];
            s[GCT - 1] = &mc[((k * 4 + mm) * 16 + q0) * 8 + (q1 >> 1)];
            for (int j = 0; j < GCT; j++) ctr_in(s[j], &mf.x[j * 2]);
            mf.x[GCT * 2] = 256;
            for (int j = 0; j < 4; j++) conf += (*s[j] & 63) > 1;
            mf.sel[0] = k * 32 + conf * 2 + ((*s[8] & 63) > 1); mf.sel[1] = e; mf.sel[2] = k * 64 + mm * 16 + q0; mf.sel2 = k;
            int pm = mix_p(&mf), p1 = apm_p(&ap[0], pm, k * 1024 + e), p2 = apm_p(&ap[1], pm, (int)(hh(h3, v) >> 22));
            hit = mbit(c, (pm * 2 + p1 + p2 + 2) >> 2, v == cur);
            mix_upd(&mf, hit); apm_upd(&ap[0], hit); apm_upd(&ap[1], hit);
            for (int j = 0; j < GCT; j++) ctr_upd(s[j], hit, j < GCT - 2 ? 30 : 60);
            if (hit) cur = v;
        }
        if (!hit) {
            uint32_t got = 0;
            for (int p = 0; p < np; p++) {
#define CH(v, p) ((int)((v) >> (8 * (p)) & 255))
                int a = CH(W, p), b = CH(N, p), pk[4]; preds(a, b, CH(NW, p), CH(NE, p), pk);
                int med = pk[0], pc = p ? CH(got, p - 1) : 0;   /* dw, dn: neighbor plus this pixel's change in the previous channel */
                int dw = p ? clampi(a + pc - CH(W, p - 1), 0, 255) : med, dn = p ? clampi(b + pc - CH(N, p - 1), 0, 255) : (a + b) >> 1;
                uint32_t P = (uint32_t)p, ph = hh(P + 100, got);
                uint32_t ex[GES] = {ph, hh(ph, W), hh(ph, N), hh(hh(ph, W), N), hh(P + 200, (uint32_t)med), hh(P + 300, (uint32_t)(dn * 256 + dw)),
                    hh(P + 400, (uint32_t)dw), hh(P + 500, (uint32_t)dn), hh(ph, h4), hh(P + 600, (uint32_t)(p > 1 ? CH(got, p - 2) * 256 + pc : med >> 2))};
                int node = 1, val = CH(cur, p);
                for (int b7 = 7; b7 >= 0; b7--) {
                    Ctr *s[GES]; int conf = 0;
                    for (int j = 0; j < GES; j++) { s[j] = slot(t, hb, hh(ex[j] + (uint32_t)j * 99991, (uint32_t)node)); ctr_in(s[j], &me.x[j * 2]); }
                    for (int j = 0; j < 4; j++) conf += (*s[j] & 63) > 1;
                    me.x[GES * 2] = 256; me.sel[0] = p * 256 + node; me.sel[1] = (p * 8 + b7) * 8 + conf; me.sel2 = p;
                    int bt = mbit(c, mix_p(&me), val >> b7 & 1);
                    mix_upd(&me, bt);
                    for (int j = 0; j < GES; j++) ctr_upd(s[j], bt, 30);
                    node = node * 2 + bt;
                }
                got |= (uint32_t)(node & 255) << (8 * p);
#undef CH
            }
            cur = got;
        }
        px[i] = cur;
        for (int k = 0; k < 2; k++) {
            if (ml[k] && px[mp[k]] != cur) ml[k] = 0; else if (ml[k] && ml[k] < 65535) ml[k]++;
            mt[k][hm[k] >> (32 - mb)] = (uint32_t)i;
        }
#undef G
    }
    if (!c->enc) for (size_t i = 0; i < n; i++) for (int p = 0; p < np; p++) pl[(size_t)p * n + i] = (int16_t)(px[i] >> (8 * p) & 255);
    rc = 0;
done:
    free(px); free(t); free(mt[0]); free(mt[1]); free(eq); free(mc); mix_free(&mf); mix_free(&me); free(ap[0].t); free(ap[1].t);
    return rc;
}
