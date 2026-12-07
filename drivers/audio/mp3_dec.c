/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/
#include <drivers/audio/mp3_dec.h>
#include <drivers/audio/mp3_huff.h>
#include <drivers/sound/intel_hd.h>
#include <fs/system_plikow.h>

#define PI_F 3.14159265358979f

/* ------------------------------------------------------------------ */
/*  Pomocnicze: pamiec, matematyka                                    */
/* ------------------------------------------------------------------ */

static void mcopy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

static void mzero(void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = 0;
}

static float m_sin(float x)
{
    float term, sum, x2;
    int k;
    while (x > PI_F) x -= 2.0f * PI_F;
    while (x < -PI_F) x += 2.0f * PI_F;
    term = x;
    sum = x;
    x2 = x * x;
    for (k = 1; k <= 10; k++) {
        term *= -x2 / ((float)(2 * k) * (float)(2 * k + 1));
        sum += term;
    }
    return sum;
}

static float m_cos(float x)
{
    return m_sin(x + 0.5f * PI_F);
}

static float m_sqrt(float x)
{
    float g;
    int i;
    if (x <= 0.0f) return 0.0f;
    g = x > 1.0f ? x * 0.5f : 1.0f;
    for (i = 0; i < 20; i++) g = 0.5f * (g + x / g);
    return g;
}

static float m_cbrt(float x)
{
    float g;
    int i;
    if (x <= 0.0f) return 0.0f;
    g = x > 1.0f ? x / 3.0f + 1.0f : 1.0f;
    for (i = 0; i < 60; i++) g = (2.0f * g + x / (g * g)) / 3.0f;
    return g;
}

/* 2^(q/4) bez funkcji pow */
static float pow2q(int q)
{
    static const float frac[4] = { 1.0f, 1.189207115f, 1.414213562f, 1.681792831f };
    int whole = q >> 2;
    int rem = q - whole * 4;
    float r = frac[rem];
    if (whole >= 0) {
        while (whole--) r *= 2.0f;
    } else {
        while (whole++) r *= 0.5f;
    }
    return r;
}

/* ------------------------------------------------------------------ */
/*  Tabele obliczane raz                                              */
/* ------------------------------------------------------------------ */

#define POW43_N 8212

static float tab_pow43[POW43_N];
static float tab_cs[8], tab_ca[8];
static float tab_win[4][36];
static float tab_short_win[12];
static float tab_imdct_l[36][18];
static float tab_imdct_s[12][6];
static float tab_n[64][32];
static float tab_d[512];
static uint8_t tab_ready;

static const float alias_ci[8] = {
    -0.6f, -0.535f, -0.33f, -0.185f, -0.095f, -0.041f, -0.0142f, -0.0037f
};

static const uint8_t PRETAB[22] = {
    0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2,0
};

/* granice pasm scalefactorow: indeks [tabela][sfb], tabela wg czestotliwosci */
static const uint16_t SFBL[6][23] = {
    { 0,4,8,12,16,20,24,30,36,44,52,62,74,90,110,134,162,196,238,288,342,418,576 }, /* 44.1k */
    { 0,4,8,12,16,20,24,30,36,42,50,60,72,88,106,128,156,190,230,276,330,384,576 }, /* 48k   */
    { 0,4,8,12,16,20,24,30,36,44,54,66,82,102,126,156,194,240,296,364,448,550,576 }, /* 32k */
    { 0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576 }, /* 22.05k */
    { 0,6,12,18,24,30,36,44,54,66,80,96,114,136,162,194,232,278,332,394,464,540,576 }, /* 24k */
    { 0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576 }, /* 16k */
};

static const uint16_t SFBS[6][14] = {
    { 0,4,8,12,16,22,30,40,52,66,84,106,136,192 },
    { 0,4,8,12,16,22,28,38,50,64,80,100,126,192 },
    { 0,4,8,12,16,22,30,42,58,78,104,138,180,192 },
    { 0,4,8,12,18,24,32,42,56,74,100,132,174,192 },
    { 0,4,8,12,18,26,36,48,62,80,104,136,180,192 },
    { 0,4,8,12,18,26,36,48,62,80,104,134,174,192 },
};

static uint32_t sr_index6(uint32_t sr)
{
    switch (sr) {
    case 44100: return 0;
    case 48000: return 1;
    case 32000: return 2;
    case 22050: return 3;
    case 24000: return 4;
    case 16000: return 5;
    case 11025: return 3;
    case 12000: return 4;
    case 8000:  return 5;
    default:    return 0;
    }
}

static void tables_init(void)
{
    int i, k, n;

    for (i = 0; i < POW43_N; i++) tab_pow43[i] = (float)i * m_cbrt((float)i);

    for (k = 0; k < 8; k++) {
        float s = m_sqrt(1.0f + alias_ci[k] * alias_ci[k]);
        tab_cs[k] = 1.0f / s;
        tab_ca[k] = alias_ci[k] / s;
    }

    for (i = 0; i < 36; i++) tab_win[0][i] = m_sin(PI_F / 36.0f * ((float)i + 0.5f));

    for (i = 0; i < 36; i++) {
        float v;
        if (i < 18)      v = m_sin(PI_F / 36.0f * ((float)i + 0.5f));
        else if (i < 24) v = 1.0f;
        else if (i < 30) v = m_sin(PI_F / 12.0f * ((float)(i - 18) + 0.5f));
        else             v = 0.0f;
        tab_win[1][i] = v;
    }

    for (i = 0; i < 36; i++) {
        float v;
        if (i < 6)       v = 0.0f;
        else if (i < 12) v = m_sin(PI_F / 12.0f * ((float)(i - 6) + 0.5f));
        else if (i < 18) v = 1.0f;
        else             v = m_sin(PI_F / 36.0f * ((float)i + 0.5f));
        tab_win[3][i] = v;
    }

    for (i = 0; i < 12; i++) tab_short_win[i] = m_sin(PI_F / 12.0f * ((float)i + 0.5f));

    for (i = 0; i < 36; i++)
        for (k = 0; k < 18; k++)
            tab_imdct_l[i][k] = m_cos(PI_F / 72.0f * (float)(2 * i + 19) * (float)(2 * k + 1));

    for (i = 0; i < 12; i++)
        for (k = 0; k < 6; k++)
            tab_imdct_s[i][k] = m_cos(PI_F / 24.0f * (float)(2 * i + 7) * (float)(2 * k + 1));

    for (i = 0; i < 64; i++)
        for (k = 0; k < 32; k++)
            tab_n[i][k] = m_cos(PI_F / 64.0f * (float)(16 + i) * (float)(2 * k + 1));

    /* PRZYBLIZONE okno syntezy (sinc z oknem Hanninga) zamiast tabeli D z normy.
     * Do poprawy: skopiowac tabele D z libmad (synth.c) lub z normy, Annex B. */
    for (n = 0; n < 512; n++) {
        float x = ((float)n - 256.0f) / 64.0f;
        float s = (x == 0.0f) ? 1.0f : m_sin(PI_F * x) / (PI_F * x);
        float w = 0.5f - 0.5f * m_cos(2.0f * PI_F * (float)n / 512.0f);
        tab_d[n] = 1.144989f * s * w;
    }

    tab_ready = 1;
}

/* ------------------------------------------------------------------ */
/*  Czytnik bitow                                                     */
/* ------------------------------------------------------------------ */

struct br {
    const uint8_t *b;
    uint32_t pos;   /* w bitach */
    uint32_t end;   /* w bitach */
    uint8_t err;
};

static uint32_t br_get(struct br *r, uint32_t n)
{
    uint32_t v = 0;
    while (n--) {
        if (r->pos >= r->end) {
            r->err = 1;
            v <<= 1;
            r->pos++;
            continue;
        }
        v = (v << 1) | ((r->b[r->pos >> 3] >> (7u - (r->pos & 7u))) & 1u);
        r->pos++;
    }
    return v;
}

/* ------------------------------------------------------------------ */
/*  Naglowek i side info                                              */
/* ------------------------------------------------------------------ */

struct hdr {
    uint8_t  mpeg1;
    uint8_t  mono;
    uint8_t  crc;
    uint8_t  ms;
    uint32_t sr;
    uint32_t br;
    uint32_t fsize;
};

struct gr_info {
    uint16_t part23;
    uint16_t big;
    uint8_t  gg;
    uint8_t  sfc;
    uint8_t  wsw;
    uint8_t  bt;
    uint8_t  mixed;
    uint8_t  ts[3];
    uint8_t  sbg[3];
    uint8_t  r0, r1;
    uint8_t  preflag;
    uint8_t  sfscale;
    uint8_t  c1;
};

struct side {
    uint16_t mdb;
    uint8_t  scfsi[2][4];
    struct gr_info gr[2][2];
};

struct sf {
    uint8_t l[22];
    uint8_t s[13][3];
};

static int hdr_parse(const uint8_t *h, struct hdr *H)
{
    static const uint16_t br1[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
    static const uint16_t brl[16] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};
    static const uint32_t sr1[3]  = {44100, 48000, 32000};
    static const uint32_t sr2[3]  = {22050, 24000, 16000};
    static const uint32_t sr25[3] = {11025, 12000, 8000};
    uint8_t ver, layer, bri, sri, pad;

    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return 0;
    ver = (h[1] >> 3) & 3;
    if (ver == 1) return 0;               /* zarezerwowane */
    layer = (h[1] >> 1) & 3;
    if (layer != 1) return 0;             /* tylko Layer III */
    bri = h[2] >> 4;
    sri = (h[2] >> 2) & 3;
    if (bri == 0 || bri == 15 || sri == 3) return 0;
    pad = (h[2] >> 1) & 1;

    H->mpeg1 = (ver == 3);
    H->crc = !(h[1] & 1);
    H->mono = ((h[3] >> 6) & 3) == 3;
    H->ms = (!H->mono) && (((h[3] >> 6) & 3) == 1) && ((((h[3] >> 4) & 3) & 2) != 0);

    if (ver == 3) {
        H->br = (uint32_t)br1[bri] * 1000u;
        H->sr = sr1[sri];
        H->fsize = 144u * H->br / H->sr + pad;
    } else if (ver == 2) {
        H->br = (uint32_t)brl[bri] * 1000u;
        H->sr = sr2[sri];
        H->fsize = 72u * H->br / H->sr + pad;
    } else {
        H->br = (uint32_t)brl[bri] * 1000u;
        H->sr = sr25[sri];
        H->fsize = 72u * H->br / H->sr + pad;
    }
    return 1;
}

static void side_read(const uint8_t *p, const struct hdr *H, struct side *s)
{
    struct br r;
    uint32_t nch = H->mono ? 1u : 2u;
    uint32_t ngr = H->mpeg1 ? 2u : 1u;
    uint32_t ch, gr, k;

    r.b = p;
    r.pos = 0;
    r.end = 0x7FFFFFFFu;
    r.err = 0;

    s->mdb = (uint16_t)br_get(&r, H->mpeg1 ? 9u : 8u);
    br_get(&r, H->mpeg1 ? (nch == 1 ? 5u : 3u) : (nch == 1 ? 1u : 2u));

    for (ch = 0; ch < 2; ch++)
        for (k = 0; k < 4; k++) s->scfsi[ch][k] = 0;
    if (H->mpeg1) {
        for (ch = 0; ch < nch; ch++)
            for (k = 0; k < 4; k++) s->scfsi[ch][k] = (uint8_t)br_get(&r, 1);
    }

    for (gr = 0; gr < ngr; gr++) {
        for (ch = 0; ch < nch; ch++) {
            struct gr_info *g = &s->gr[gr][ch];
            uint32_t i;
            g->part23 = (uint16_t)br_get(&r, 12);
            g->big = (uint16_t)br_get(&r, 9);
            g->gg = (uint8_t)br_get(&r, 8);
            g->sfc = (uint8_t)br_get(&r, H->mpeg1 ? 4u : 9u);
            g->wsw = (uint8_t)br_get(&r, 1);
            if (g->wsw) {
                g->bt = (uint8_t)br_get(&r, 2);
                g->mixed = (uint8_t)br_get(&r, 1);
                g->ts[0] = (uint8_t)br_get(&r, 5);
                g->ts[1] = (uint8_t)br_get(&r, 5);
                g->ts[2] = 0;
                for (i = 0; i < 3; i++) g->sbg[i] = (uint8_t)br_get(&r, 3);
                g->r0 = 0;
                g->r1 = 0;
            } else {
                g->bt = 0;
                g->mixed = 0;
                for (i = 0; i < 3; i++) g->ts[i] = (uint8_t)br_get(&r, 5);
                for (i = 0; i < 3; i++) g->sbg[i] = 0;
                g->r0 = (uint8_t)br_get(&r, 4);
                g->r1 = (uint8_t)br_get(&r, 3);
            }
            g->preflag = H->mpeg1 ? (uint8_t)br_get(&r, 1) : 0;
            g->sfscale = (uint8_t)br_get(&r, 1);
            g->c1 = (uint8_t)br_get(&r, 1);
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Scalefactory                                                      */
/* ------------------------------------------------------------------ */

static const uint8_t SL1[16] = {0,0,0,0,3,1,1,1,2,2,2,3,3,3,4,4};
static const uint8_t SL2[16] = {0,1,2,3,0,1,2,3,1,2,3,1,2,3,2,3};

static int sf_read(struct br *r, const struct hdr *H, const struct gr_info *g,
                   const uint8_t scfsi[4], uint32_t gr,
                   const struct sf *prev, struct sf *cur)
{
    uint32_t sc = g->sfc;
    uint32_t sfb, w, grp, i;
    static const uint8_t bnd[5] = {0, 6, 11, 16, 21};

    for (i = 0; i < 22; i++) cur->l[i] = 0;
    for (sfb = 0; sfb < 13; sfb++)
        for (w = 0; w < 3; w++) cur->s[sfb][w] = 0;

    if (H->mpeg1) {
        uint32_t s1 = SL1[sc & 15];
        uint32_t s2 = SL2[sc & 15];
        if (g->wsw && g->bt == 2) {
            for (sfb = 0; sfb < 6; sfb++)
                for (w = 0; w < 3; w++) cur->s[sfb][w] = (uint8_t)br_get(r, s1);
            for (sfb = 6; sfb < 12; sfb++)
                for (w = 0; w < 3; w++) cur->s[sfb][w] = (uint8_t)br_get(r, s2);
        } else {
            for (grp = 0; grp < 4; grp++) {
                uint32_t len = grp < 2 ? s1 : s2;
                uint8_t reuse = (gr == 1) && scfsi[grp];
                for (sfb = bnd[grp]; sfb < bnd[grp + 1]; sfb++) {
                    if (reuse) cur->l[sfb] = prev->l[sfb];
                    else       cur->l[sfb] = (uint8_t)br_get(r, len);
                }
            }
        }
    } else {
        uint32_t sl[4];
        if (g->wsw && g->bt == 2) return -1;   /* LSF krotkie bloki: nieobslugiwane */
        if (sc >= 400) return -1;              /* LSF tryb intensity: nieobslugiwany */
        sl[0] = (sc >> 4) / 5;
        sl[1] = (sc >> 4) % 5;
        sl[2] = (sc & 15) >> 2;
        sl[3] = sc & 3;
        for (grp = 0; grp < 4; grp++)
            for (sfb = bnd[grp]; sfb < bnd[grp + 1]; sfb++)
                cur->l[sfb] = (uint8_t)br_get(r, sl[grp]);
    }
    (void)H;
    return r->err ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/*  Huffman: dekodowanie w mp3_huff.c                                 */
/* ------------------------------------------------------------------ */

static int huff_read(struct br *r, const struct gr_info *g, uint32_t sr6, int *is)
{
    uint32_t big2, r0, r1, idx, e;
    int i, x, y, v[4];

    for (i = 0; i < 580; i++) is[i] = 0;
    if (g->big > 288) return -1;
    big2 = (uint32_t)g->big * 2u;

    if (g->wsw && g->bt == 2) {
        r0 = 36;
        r1 = 576;
    } else {
        e = (uint32_t)g->r0 + 1u;
        if (e > 22) e = 22;
        r0 = SFBL[sr6][e];
        e = (uint32_t)g->r0 + (uint32_t)g->r1 + 2u;
        if (e > 22) e = 22;
        r1 = SFBL[sr6][e];
    }

    for (idx = 0; idx < big2; idx += 2) {
        uint32_t tb = idx < r0 ? g->ts[0] : (idx < r1 ? g->ts[1] : g->ts[2]);
        if (mp3d_huff_pair(r->b, &r->pos, r->end, (uint8_t)tb, &x, &y)) return -3;
        is[idx] = x;
        is[idx + 1] = y;
    }

    while (idx < 576 && r->pos < r->end) {
        if (mp3d_huff_quad(r->b, &r->pos, r->end, g->c1, v)) return -4;
        is[idx]     = v[0];
        is[idx + 1] = v[1];
        is[idx + 2] = v[2];
        is[idx + 3] = v[3];
        idx += 4;
    }
    return r->err ? -5 : 0;
}

/* ------------------------------------------------------------------ */
/*  Requantyzacja                                                     */
/* ------------------------------------------------------------------ */

static void requant(const int *is, const struct gr_info *g, const struct sf *s,
                    uint32_t sr6, float *xr)
{
    int qb = (int)g->gg - 210;
    int mult = g->sfscale ? 4 : 2;
    int i, sfb, w;
    uint32_t pos = 0;

    for (i = 0; i < 576; i++) xr[i] = 0.0f;

    if (g->wsw && g->bt == 2) {
        for (sfb = 0; sfb < 13; sfb++) {
            uint32_t st = SFBS[sr6][sfb];
            uint32_t en = SFBS[sr6][sfb + 1];
            for (w = 0; w < 3; w++) {
                int q = qb - 8 * (int)g->sbg[w] - mult * (int)s->s[sfb][w];
                float gain = pow2q(q);
                uint32_t ln;
                for (ln = st; ln < en; ln++, pos++) {
                    int v = is[pos];
                    int av = v < 0 ? -v : v;
                    float a = tab_pow43[av] * gain;
                    xr[(ln / 6u) * 18u + (uint32_t)w * 6u + (ln % 6u)] = v < 0 ? -a : a;
                }
            }
        }
    } else {
        for (sfb = 0; sfb < 22; sfb++) {
            uint32_t st = SFBL[sr6][sfb];
            uint32_t en = SFBL[sr6][sfb + 1];
            int pre = g->preflag ? (int)PRETAB[sfb] : 0;
            int sfv = s->l[sfb];
            float gain = pow2q(qb - mult * (sfv + pre));
            for (i = (int)st; i < (int)en; i++) {
                int v = is[i];
                int av = v < 0 ? -v : v;
                float a = tab_pow43[av] * gain;
                xr[i] = v < 0 ? -a : a;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Stereo MS, alias, IMDCT, synteza                                  */
/* ------------------------------------------------------------------ */

static void ms_stereo(float *l, float *r)
{
    const float k = 0.70710678f;
    int i;
    for (i = 0; i < 576; i++) {
        float m = l[i];
        float s = r[i];
        l[i] = (m + s) * k;
        r[i] = (m - s) * k;
    }
}

static void alias_red(float *xr)
{
    int sb, k;
    for (sb = 0; sb < 31; sb++) {
        for (k = 0; k < 8; k++) {
            float bu = xr[18 * sb + 17 - k];
            float bd = xr[18 * (sb + 1) + k];
            xr[18 * sb + 17 - k]  = bu * tab_cs[k] - bd * tab_ca[k];
            xr[18 * (sb + 1) + k] = bd * tab_cs[k] + bu * tab_ca[k];
        }
    }
}

static void imdct_gr(const float *xr, uint32_t bt, int is_short,
                     float *ov, float sbs[18][32])
{
    uint32_t sb, i, k, w;
    for (sb = 0; sb < 32; sb++) {
        const float *x = xr + 18 * sb;
        float y[36];

        for (i = 0; i < 36; i++) y[i] = 0.0f;

        if (is_short) {
            for (w = 0; w < 3; w++) {
                for (i = 0; i < 12; i++) {
                    float s = 0.0f;
                    for (k = 0; k < 6; k++) s += x[w * 6 + k] * tab_imdct_s[i][k];
                    y[6 + 6 * w + i] += s * tab_short_win[i];
                }
            }
        } else {
            for (i = 0; i < 36; i++) {
                float s = 0.0f;
                for (k = 0; k < 18; k++) s += x[k] * tab_imdct_l[i][k];
                y[i] = s * tab_win[bt][i];
            }
        }

        for (i = 0; i < 18; i++) {
            sbs[i][sb] = y[i] + ov[18 * sb + i];
            ov[18 * sb + i] = y[i + 18];
        }
    }

    /* inwersja czestotliwosci: nieparzyste podpasma, nieparzyste probki */
    for (sb = 1; sb < 32; sb += 2)
        for (i = 1; i < 18; i += 2)
            sbs[i][sb] = -sbs[i][sb];
}

/* Jeden krok syntezy polifazowej: 32 probki podpasm -> 32 probki PCM. */
static void synth_slot(float *v, const float *s, float *out)
{
    static float u[512];
    static float w[512];
    uint32_t i, j, k;
    float sum;

    for (i = 1023; i >= 64; i--) v[i] = v[i - 64];

    for (i = 0; i < 64; i++) {
        sum = 0.0f;
        for (k = 0; k < 32; k++) sum += tab_n[i][k] * s[k];
        v[i] = sum;
    }

    for (i = 0; i < 8; i++) {
        for (j = 0; j < 32; j++) {
            u[64 * i + j]      = v[128 * i + j];
            u[64 * i + 32 + j] = v[128 * i + 96 + j];
        }
    }

    for (i = 0; i < 512; i++) w[i] = u[i] * tab_d[i];

    for (j = 0; j < 32; j++) {
        sum = 0.0f;
        for (i = 0; i < 16; i++) sum += w[j + 32 * i];
        out[j] = sum;
    }
}

static int16_t to_i16(float v)
{
    float x = v * 32768.0f;
    if (x > 32767.0f) return 32767;
    if (x < -32768.0f) return -32768;
    return (int16_t)x;
}

/* ------------------------------------------------------------------ */
/*  API                                                               */
/* ------------------------------------------------------------------ */

void mp3d_init(struct mp3d_t *d)
{
    uint32_t c, i;
    if (!tab_ready) tables_init();
    d->res_len = 0;
    for (c = 0; c < 2; c++) {
        for (i = 0; i < 576; i++) d->overlap[c][i] = 0.0f;
        for (i = 0; i < 1024; i++) d->synth_v[c][i] = 0.0f;
    }
}

static float xr_buf[2][576];
static int   is_buf[580];
static float sbs_buf[18][32];
static struct sf sf_prev[2];

int mp3d_decode_frame(struct mp3d_t *d, const uint8_t *buf, uint32_t len,
                      int16_t *pcm, struct mp3d_info *info, uint32_t *consumed)
{
    struct hdr H;
    struct side S;
    struct br r;
    struct sf sfc;
    uint32_t i, hdr_len, side_len, main_start, main_len;
    uint32_t res_before, total, total_bits, keep, start, bitcur, part_end;
    uint32_t ngr, nch, sr6, gr, ch, t, j, nsamp, mdb_ok;
    const uint8_t *f;
    int ok = 1;

    if (!tab_ready) tables_init();
    *consumed = 0;
    if (len < 4) return MP3D_NEED_MORE;

    for (i = 0; i + 4 <= len; i++) {
        if (buf[i] == 0xFF && hdr_parse(buf + i, &H)) break;
    }
    if (i + 4 > len) {
        *consumed = len - 3;
        return MP3D_SKIP;
    }
    if (i + H.fsize > len) {
        *consumed = i;
        return MP3D_NEED_MORE;
    }

    f = buf + i;
    *consumed = i + H.fsize;

    ngr = H.mpeg1 ? 2u : 1u;
    nch = H.mono ? 1u : 2u;
    nsamp = 576u * ngr;
    sr6 = sr_index6(H.sr);

    info->sample_rate = H.sr;
    info->channels = (uint8_t)nch;
    info->samples = (uint16_t)nsamp;

    mzero(pcm, nsamp * nch * sizeof(int16_t));

    hdr_len = 4u + (H.crc ? 2u : 0u);
    side_len = H.mpeg1 ? (H.mono ? 17u : 32u) : (H.mono ? 9u : 17u);
    if (hdr_len + side_len > H.fsize) return MP3D_BAD;

    side_read(f + hdr_len, &H, &S);

    main_start = hdr_len + side_len;
    main_len = H.fsize - main_start;
    res_before = d->res_len;
    total = res_before + main_len;
    if (total > sizeof(d->main)) return MP3D_BAD;

    mcopy(d->main, d->res, res_before);
    mcopy(d->main + res_before, f + main_start, main_len);
    total_bits = total * 8u;

    mdb_ok = (S.mdb <= res_before);
    if (!mdb_ok) {
        ok = 0;  /* brak rezerwuaru: ramka zostaje cicha */
    } else {
        start = res_before - S.mdb;
        bitcur = start * 8u;
        mzero(sf_prev, sizeof(sf_prev));

        for (gr = 0; gr < ngr && ok; gr++) {
            for (ch = 0; ch < nch && ok; ch++) {
                const struct gr_info *g = &S.gr[gr][ch];
                part_end = bitcur + g->part23;
                if (part_end > total_bits) {
                    ok = 0;
                    break;
                }
                r.b = d->main;
                r.pos = bitcur;
                r.end = part_end;
                r.err = 0;

                if (sf_read(&r, &H, g, S.scfsi[ch], gr, &sf_prev[ch], &sfc) != 0) {
                    ok = 0;
                    break;
                }
                if (huff_read(&r, g, sr6, is_buf) != 0) {
                    ok = 0;
                    break;
                }
                requant(is_buf, g, &sfc, sr6, xr_buf[ch]);
                sf_prev[ch] = sfc;
                bitcur = part_end;
            }
            if (!ok) break;

            if (H.ms && nch == 2) ms_stereo(xr_buf[0], xr_buf[1]);

            for (ch = 0; ch < nch; ch++) {
                const struct gr_info *g = &S.gr[gr][ch];
                int is_short = (g->wsw && g->bt == 2);
                if (!is_short) alias_red(xr_buf[ch]);
                imdct_gr(xr_buf[ch], g->wsw ? g->bt : 0u, is_short,
                         d->overlap[ch], sbs_buf);
                for (t = 0; t < 18; t++) {
                    float out[32];
                    synth_slot(d->synth_v[ch], sbs_buf[t], out);
                    for (j = 0; j < 32; j++) {
                        uint32_t sample = (gr * 18u + t) * 32u + j;
                        pcm[sample * nch + ch] = to_i16(out[j]);
                    }
                }
            }
        }
    }

    /* aktualizacja rezerwuaru: ostatnie 511 bajtow strumienia */
    keep = total > 511u ? 511u : total;
    mcopy(d->res, d->main + (total - keep), keep);
    d->res_len = keep;

    return ok ? MP3D_OK : MP3D_BAD;
}

#define MP3_PLAY_CHUNK 4096u
#define MP3_PLAY_BLOCK 1200u

static struct mp3d_t mp3_player_decoder;
static uint8_t mp3_player_input[MP3_PLAY_CHUNK];
static int16_t mp3_player_pcm[MP3D_MAX_PCM];
static int16_t mp3_player_output[MP3_PLAY_BLOCK * 2u];

static void mp3_player_copy(uint8_t *dst, const uint8_t *src, uint32_t size)
{
    for (uint32_t i = 0; i < size; i++) dst[i] = src[i];
}

static int mp3_player_send_frame(const struct mp3d_info *info)
{
    if (!info->sample_rate || !info->samples ||
        (info->channels != 1 && info->channels != 2)) return MP3_E_UNSUPPORTED;

    uint32_t total = info->samples * 48000u / info->sample_rate;
    for (uint32_t out_pos = 0; out_pos < total;) {
        uint32_t count = total - out_pos;
        if (count > MP3_PLAY_BLOCK) count = MP3_PLAY_BLOCK;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t sample = ((out_pos + i) * info->sample_rate) / 48000u;
            if (sample >= info->samples) sample = info->samples - 1u;
            int16_t left = mp3_player_pcm[sample * info->channels];
            int16_t right = info->channels == 2
                          ? mp3_player_pcm[sample * 2u + 1u] : left;
            mp3_player_output[i * 2u] = left;
            mp3_player_output[i * 2u + 1u] = right;
        }
        if (intel_hda_pcm_write(mp3_player_output, count) < 0)
            return MP3_E_AUDIO_DEVICE;
        out_pos += count;
    }
    return MP3_OK;
}

int mp3_play_file(const char *name)
{
    if (!name) return MP3_E_STREAM;
    int file_size = fs_get_file_size(name);
    if (file_size <= 0) return MP3_E_STREAM;
    if (fs_is_cdrom() && (uint32_t)file_size > MP3_PLAY_CHUNK)
        return MP3_E_STREAM;

    mp3d_init(&mp3_player_decoder);
    uint32_t file_offset = 0;
    uint32_t buffered = 0;
    uint32_t position = 0;
    int pcm_started = 0;
    int decoded_frame = 0;
    int result = MP3_OK;

    while (file_offset < (uint32_t)file_size || position < buffered) {
        if (position == buffered) {
            int got = fs_is_cdrom()
                    ? read_file(name, (char *)mp3_player_input, MP3_PLAY_CHUNK)
                    : fs_read_file_at(name, file_offset,
                                      (char *)mp3_player_input, MP3_PLAY_CHUNK);
            if (got <= 0) {
                result = MP3_E_STREAM;
                break;
            }
            file_offset += (uint32_t)got;
            buffered = (uint32_t)got;
            position = 0;
        }

        struct mp3d_info info;
        uint32_t consumed = 0;
        int rc = mp3d_decode_frame(&mp3_player_decoder,
                                   mp3_player_input + position,
                                   buffered - position, mp3_player_pcm,
                                   &info, &consumed);
        if (consumed > buffered - position) {
            result = MP3_E_STREAM;
            break;
        }
        position += consumed;

        if (rc == MP3D_OK) {
            if (!pcm_started) {
                if (intel_hda_pcm_start() < 0) {
                    result = MP3_E_AUDIO_DEVICE;
                    break;
                }
                pcm_started = 1;
            }
            decoded_frame = 1;
            result = mp3_player_send_frame(&info);
            if (result != MP3_OK) break;
        } else if (rc == MP3D_BAD) {
            result = decoded_frame ? MP3_E_STREAM : MP3_E_UNSUPPORTED;
            break;
        } else if (rc == MP3D_NEED_MORE) {
            uint32_t remaining = buffered - position;
            if (file_offset >= (uint32_t)file_size) {
                result = decoded_frame ? MP3_E_STREAM : MP3_E_UNSUPPORTED;
                break;
            }
            mp3_player_copy(mp3_player_input,
                            mp3_player_input + position, remaining);
            int got = fs_read_file_at(name, file_offset,
                                      (char *)mp3_player_input + remaining,
                                      MP3_PLAY_CHUNK - remaining);
            if (got <= 0) {
                result = MP3_E_STREAM;
                break;
            }
            file_offset += (uint32_t)got;
            buffered = remaining + (uint32_t)got;
            position = 0;
        }
    }

    if (pcm_started) intel_hda_pcm_stop();
    if (!decoded_frame && result == MP3_OK) return MP3_E_UNSUPPORTED;
    return result;
}
