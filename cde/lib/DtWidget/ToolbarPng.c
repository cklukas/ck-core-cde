/*
 * ToolbarPng.c - PNG decoding and pixel-exact scaling for DtToolbar icons
 *
 * The toolbar icons are pixel art with one-pixel checkerboard dithering
 * and binary alpha (programs/icons/toolbar/README.md).  Blending scalers
 * turn the dither into moire, so the library decodes the PNG itself and
 * scales only by integer nearest-neighbour factors.  This file is plain C
 * (a small inflate and PNG reader, no zlib/libpng dependency) so that the
 * results can be checked pixel by pixel in tests/check-toolbar-icons.c.
 */

#include "ToolbarModelI.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Inflate (RFC 1951), after the structure of zlib's puff.c            */
/* ------------------------------------------------------------------ */

#define MAXBITS   15
#define MAXLCODES 286
#define MAXDCODES 30
#define FIXLCODES 288

typedef struct {
    const unsigned char *in;
    size_t               inlen, incnt;
    unsigned char       *out;
    size_t               outlen, outcnt;
    unsigned             bitbuf;
    int                  bitcnt;
    int                  err;
} inf_t;

typedef struct {
    short count[MAXBITS + 1];
    short symbol[FIXLCODES];
} huff_t;

static int
bits(inf_t *s, int need)
{
    long val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->incnt >= s->inlen) {
            s->err = 1;
            return 0;
        }
        val |= (long)s->in[s->incnt++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (unsigned)(val >> need);
    s->bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
}

static int
stored(inf_t *s)
{
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->incnt + 4 > s->inlen)
        return -1;
    unsigned len = s->in[s->incnt] | (s->in[s->incnt + 1] << 8);
    unsigned nlen = s->in[s->incnt + 2] | (s->in[s->incnt + 3] << 8);
    s->incnt += 4;
    if (len != (~nlen & 0xffff))
        return -1;
    if (s->incnt + len > s->inlen || s->outcnt + len > s->outlen)
        return -1;
    memcpy(s->out + s->outcnt, s->in + s->incnt, len);
    s->outcnt += len;
    s->incnt += len;
    return 0;
}

static int
decode(inf_t *s, const huff_t *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= MAXBITS; len++) {
        code |= bits(s, 1);
        if (s->err)
            return -1;
        int count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int
construct(huff_t *h, const short *length, int n)
{
    short offs[MAXBITS + 1];
    for (int len = 0; len <= MAXBITS; len++)
        h->count[len] = 0;
    for (int sym = 0; sym < n; sym++)
        h->count[length[sym]]++;
    if (h->count[0] == n)
        return 0;
    int left = 1;
    for (int len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return left;
    }
    offs[1] = 0;
    for (int len = 1; len < MAXBITS; len++)
        offs[len + 1] = offs[len] + h->count[len];
    for (int sym = 0; sym < n; sym++)
        if (length[sym] != 0)
            h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}

static int
codes(inf_t *s, const huff_t *lencode, const huff_t *distcode)
{
    static const short lbase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dbase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577 };
    static const short dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    int symbol;

    do {
        symbol = decode(s, lencode);
        if (symbol < 0)
            return -1;
        if (symbol < 256) {
            if (s->outcnt >= s->outlen)
                return -1;
            s->out[s->outcnt++] = (unsigned char)symbol;
        } else if (symbol > 256) {
            symbol -= 257;
            if (symbol >= 29)
                return -1;
            unsigned len = (unsigned)(lbase[symbol] + bits(s, lext[symbol]));
            symbol = decode(s, distcode);
            if (symbol < 0 || symbol >= 30)
                return -1;
            unsigned dist = (unsigned)(dbase[symbol] + bits(s, dext[symbol]));
            if (s->err || dist > s->outcnt || s->outcnt + len > s->outlen)
                return -1;
            for (unsigned k = 0; k < len; k++, s->outcnt++)
                s->out[s->outcnt] = s->out[s->outcnt - dist];
        }
    } while (symbol != 256);
    return 0;
}

static int
fixed(inf_t *s)
{
    static huff_t lencode, distcode;
    static int virgin = 1;
    if (virgin) {
        short lengths[FIXLCODES];
        int sym = 0;
        for (; sym < 144; sym++) lengths[sym] = 8;
        for (; sym < 256; sym++) lengths[sym] = 9;
        for (; sym < 280; sym++) lengths[sym] = 7;
        for (; sym < FIXLCODES; sym++) lengths[sym] = 8;
        construct(&lencode, lengths, FIXLCODES);
        for (sym = 0; sym < MAXDCODES; sym++) lengths[sym] = 5;
        construct(&distcode, lengths, MAXDCODES);
        virgin = 0;
    }
    return codes(s, &lencode, &distcode);
}

static int
dynamic(inf_t *s)
{
    static const short order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[MAXLCODES + MAXDCODES];
    huff_t lencode, distcode;
    int nlen = bits(s, 5) + 257;
    int ndist = bits(s, 5) + 1;
    int ncode = bits(s, 4) + 4;
    int index;

    if (s->err || nlen > MAXLCODES || ndist > MAXDCODES)
        return -1;
    for (index = 0; index < ncode; index++)
        lengths[order[index]] = (short)bits(s, 3);
    for (; index < 19; index++)
        lengths[order[index]] = 0;
    if (s->err || construct(&lencode, lengths, 19) != 0)
        return -1;
    index = 0;
    while (index < nlen + ndist) {
        int symbol = decode(s, &lencode);
        if (symbol < 0)
            return -1;
        if (symbol < 16) {
            lengths[index++] = (short)symbol;
        } else {
            int len = 0, rep;
            if (symbol == 16) {
                if (index == 0)
                    return -1;
                len = lengths[index - 1];
                rep = 3 + bits(s, 2);
            } else if (symbol == 17) {
                rep = 3 + bits(s, 3);
            } else {
                rep = 11 + bits(s, 7);
            }
            if (s->err || index + rep > nlen + ndist)
                return -1;
            while (rep--)
                lengths[index++] = (short)len;
        }
    }
    if (lengths[256] == 0)
        return -1;
    int err = construct(&lencode, lengths, nlen);
    if (err && (err < 0 || nlen != lencode.count[0] + lencode.count[1]))
        return -1;
    err = construct(&distcode, lengths + nlen, ndist);
    if (err && (err < 0 || ndist != distcode.count[0] + distcode.count[1]))
        return -1;
    return codes(s, &lencode, &distcode);
}

/* zlib stream (2-byte header, deflate data, Adler-32 ignored). */
static int
zinflate(const unsigned char *in, size_t inlen, unsigned char *out,
         size_t outlen, size_t *produced)
{
    inf_t s;
    if (inlen < 2 || (in[0] & 0x0f) != 8 || ((in[0] << 8) | in[1]) % 31 != 0
        || (in[1] & 0x20))
        return -1;
    memset(&s, 0, sizeof(s));
    s.in = in + 2;
    s.inlen = inlen - 2;
    s.out = out;
    s.outlen = outlen;
    int last, err;
    do {
        last = bits(&s, 1);
        int type = bits(&s, 2);
        if (s.err)
            return -1;
        if (type == 0)
            err = stored(&s);
        else if (type == 1)
            err = fixed(&s);
        else if (type == 2)
            err = dynamic(&s);
        else
            err = -1;
        if (err || s.err)
            return -1;
    } while (!last);
    *produced = s.outcnt;
    return 0;
}

/* ------------------------------------------------------------------ */
/* PNG                                                                 */
/* ------------------------------------------------------------------ */

#define MAX_DIM 4096

static uint32_t
be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
        | ((uint32_t)p[2] << 8) | p[3];
}

void
_DtTbImageFree(_DtTbImage *img)
{
    if (!img)
        return;
    free(img->px);
    img->px = NULL;
    img->w = img->h = 0;
}

static int
paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc)
        return a;
    return pb <= pc ? b : c;
}

static unsigned
sample(const unsigned char *row, int depth, int index)
{
    switch (depth) {
    case 1:  return (row[index >> 3] >> (7 - (index & 7))) & 1;
    case 2:  return (row[index >> 2] >> (6 - 2 * (index & 3))) & 3;
    case 4:  return (row[index >> 1] >> (4 - 4 * (index & 1))) & 15;
    case 8:  return row[index];
    default: return ((unsigned)row[2 * index] << 8) | row[2 * index + 1];
    }
}

static unsigned char
to8(unsigned v, int depth)
{
    switch (depth) {
    case 1:  return v ? 255 : 0;
    case 2:  return (unsigned char)(v * 85);
    case 4:  return (unsigned char)(v * 17);
    case 8:  return (unsigned char)v;
    default: return (unsigned char)(v >> 8);
    }
}

int
_DtTbPngDecode(const unsigned char *data, size_t len, _DtTbImage *out)
{
    static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    unsigned char palette[256][4];
    int npal = 0;
    uint32_t w = 0, h = 0;
    int depth = 0, ctype = -1, have_key = 0;
    unsigned key[3] = { 0, 0, 0 };
    unsigned char *idat = NULL;
    size_t idat_len = 0;
    int rc = -1;

    memset(out, 0, sizeof(*out));
    memset(palette, 255, sizeof(palette));
    if (!data || len < 8 || memcmp(data, sig, 8) != 0)
        return -1;
    size_t pos = 8;
    int seen_ihdr = 0, seen_end = 0;
    while (pos + 12 <= len) {
        uint32_t clen = be32(data + pos);
        const unsigned char *type = data + pos + 4;
        const unsigned char *cd = data + pos + 8;
        if (clen > len - pos - 12)
            goto done;
        if (memcmp(type, "IHDR", 4) == 0) {
            if (clen != 13)
                goto done;
            w = be32(cd);
            h = be32(cd + 4);
            depth = cd[8];
            ctype = cd[9];
            if (cd[10] != 0 || cd[11] != 0 || cd[12] != 0) /* no interlace */
                goto done;
            if (w == 0 || h == 0 || w > MAX_DIM || h > MAX_DIM)
                goto done;
            seen_ihdr = 1;
        } else if (memcmp(type, "PLTE", 4) == 0) {
            if (clen % 3 || clen / 3 > 256)
                goto done;
            npal = (int)(clen / 3);
            for (int i = 0; i < npal; i++) {
                palette[i][0] = cd[3 * i];
                palette[i][1] = cd[3 * i + 1];
                palette[i][2] = cd[3 * i + 2];
                palette[i][3] = 255;
            }
        } else if (memcmp(type, "tRNS", 4) == 0) {
            if (ctype == 3) {
                for (uint32_t i = 0; i < clen && i < 256; i++)
                    palette[i][3] = cd[i];
            } else if (ctype == 0 && clen >= 2) {
                key[0] = (cd[0] << 8) | cd[1];
                have_key = 1;
            } else if (ctype == 2 && clen >= 6) {
                for (int i = 0; i < 3; i++)
                    key[i] = (cd[2 * i] << 8) | cd[2 * i + 1];
                have_key = 1;
            }
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (idat_len + clen > (size_t)64 * 1024 * 1024)
                goto done;
            unsigned char *n = realloc(idat, idat_len + clen + 1);
            if (!n)
                goto done;
            idat = n;
            memcpy(idat + idat_len, cd, clen);
            idat_len += clen;
        } else if (memcmp(type, "IEND", 4) == 0) {
            seen_end = 1;
            break;
        } else if (!(type[0] & 0x20)) {
            goto done; /* unknown critical chunk */
        }
        pos += 12 + clen;
    }
    (void)seen_end;
    if (!seen_ihdr || !idat)
        goto done;

    int channels;
    switch (ctype) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: goto done;
    }
    if (ctype == 3 ? !(depth == 1 || depth == 2 || depth == 4 || depth == 8)
        : ctype == 0 ? !(depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)
        : !(depth == 8 || depth == 16))
        goto done;
    if (ctype == 3 && npal == 0)
        goto done;

    size_t rowbytes = ((size_t)w * channels * depth + 7) / 8;
    size_t bpp = (size_t)(channels * depth + 7) / 8;
    size_t rawlen = (rowbytes + 1) * h;
    unsigned char *raw = malloc(rawlen);
    size_t produced = 0;
    if (!raw)
        goto done;
    if (zinflate(idat, idat_len, raw, rawlen, &produced) != 0 || produced != rawlen) {
        free(raw);
        goto done;
    }
    /* Unfilter in place. */
    unsigned char *prev = NULL;
    for (uint32_t y = 0; y < h; y++) {
        unsigned char *row = raw + y * (rowbytes + 1);
        int f = row[0];
        unsigned char *cur = row + 1;
        for (size_t i = 0; i < rowbytes; i++) {
            int a = i >= bpp ? cur[i - bpp] : 0;
            int b = prev ? prev[i] : 0;
            int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            switch (f) {
            case 0: break;
            case 1: cur[i] = (unsigned char)(cur[i] + a); break;
            case 2: cur[i] = (unsigned char)(cur[i] + b); break;
            case 3: cur[i] = (unsigned char)(cur[i] + ((a + b) >> 1)); break;
            case 4: cur[i] = (unsigned char)(cur[i] + paeth(a, b, c)); break;
            default: free(raw); goto done;
            }
        }
        prev = cur;
    }
    out->px = malloc((size_t)w * h * 4);
    if (!out->px) {
        free(raw);
        goto done;
    }
    out->w = (int)w;
    out->h = (int)h;
    for (uint32_t y = 0; y < h; y++) {
        const unsigned char *row = raw + y * (rowbytes + 1) + 1;
        unsigned char *o = out->px + (size_t)y * w * 4;
        for (uint32_t x = 0; x < w; x++, o += 4) {
            unsigned v[4] = { 0, 0, 0, 0 };
            for (int ch = 0; ch < channels; ch++)
                v[ch] = sample(row, depth, (int)(x * channels + ch));
            switch (ctype) {
            case 0:
                o[0] = o[1] = o[2] = to8(v[0], depth);
                o[3] = (have_key && v[0] == key[0]) ? 0 : 255;
                break;
            case 2:
                o[0] = to8(v[0], depth);
                o[1] = to8(v[1], depth);
                o[2] = to8(v[2], depth);
                o[3] = (have_key && v[0] == key[0] && v[1] == key[1] && v[2] == key[2]) ? 0 : 255;
                break;
            case 3:
                if ((int)v[0] >= npal) {
                    o[0] = o[1] = o[2] = o[3] = 0;
                } else {
                    memcpy(o, palette[v[0]], 4);
                }
                break;
            case 4:
                o[0] = o[1] = o[2] = to8(v[0], depth);
                o[3] = to8(v[1], depth);
                break;
            default:
                o[0] = to8(v[0], depth);
                o[1] = to8(v[1], depth);
                o[2] = to8(v[2], depth);
                o[3] = to8(v[3], depth);
                break;
            }
        }
    }
    free(raw);
    rc = 0;
done:
    free(idat);
    if (rc != 0)
        _DtTbImageFree(out);
    return rc;
}

int
_DtTbPngLoadFile(const char *path, _DtTbImage *out)
{
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    long n = ftell(f);
    if (n <= 0 || n > 16L * 1024 * 1024 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    unsigned char *buf = malloc((size_t)n);
    if (!buf) {
        fclose(f);
        return -1;
    }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    int rc = got == (size_t)n ? _DtTbPngDecode(buf, got, out) : -1;
    free(buf);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Fit and composite                                                   */
/* ------------------------------------------------------------------ */

int
_DtTbImageFit(const _DtTbImage *src, int px, int factor, int pad,
              _DtTbImage *out)
{
    memset(out, 0, sizeof(*out));
    if (!src || !src->px || px <= 0 || px > 4096)
        return -1;
    out->px = calloc((size_t)px * px, 4);
    if (!out->px)
        return -1;
    out->w = out->h = px;
    if (factor >= 1) {
        int sw = src->w * factor, sh = src->h * factor;
        for (int y = 0; y < sh && pad + y < px; y++) {
            const unsigned char *srow = src->px + (size_t)(y / factor) * src->w * 4;
            unsigned char *drow = out->px + ((size_t)(pad + y) * px + pad) * 4;
            for (int x = 0; x < sw && pad + x < px; x++) {
                const unsigned char *sp = srow + (size_t)(x / factor) * 4;
                unsigned char *dp = drow + (size_t)x * 4;
                dp[0] = sp[0];
                dp[1] = sp[1];
                dp[2] = sp[2];
                dp[3] = sp[3] >= 128 ? 255 : 0;
            }
        }
    } else {
        for (int y = 0; y < px; y++) {
            int sy = (int)(((long)y * src->h + src->h / 2) / px);
            if (sy >= src->h)
                sy = src->h - 1;
            for (int x = 0; x < px; x++) {
                int sx = (int)(((long)x * src->w + src->w / 2) / px);
                if (sx >= src->w)
                    sx = src->w - 1;
                const unsigned char *sp = src->px + ((size_t)sy * src->w + sx) * 4;
                unsigned char *dp = out->px + ((size_t)y * px + x) * 4;
                dp[0] = sp[0];
                dp[1] = sp[1];
                dp[2] = sp[2];
                dp[3] = sp[3] >= 128 ? 255 : 0;
            }
        }
    }
    return 0;
}

void
_DtTbImageComposite(const _DtTbImage *img, unsigned long bg_rgb,
                    int insensitive, unsigned char *rgb_out)
{
    int br = (int)((bg_rgb >> 16) & 0xff);
    int bgg = (int)((bg_rgb >> 8) & 0xff);
    int bb = (int)(bg_rgb & 0xff);
    size_t n = (size_t)img->w * img->h;
    for (size_t i = 0; i < n; i++) {
        const unsigned char *p = img->px + i * 4;
        unsigned char *o = rgb_out + i * 3;
        if (p[3] < 128) {
            o[0] = (unsigned char)br;
            o[1] = (unsigned char)bgg;
            o[2] = (unsigned char)bb;
        } else if (insensitive) {
            int gray = (p[0] * 299 + p[1] * 587 + p[2] * 114 + 500) / 1000;
            o[0] = (unsigned char)((gray + br + 1) / 2);
            o[1] = (unsigned char)((gray + bgg + 1) / 2);
            o[2] = (unsigned char)((gray + bb + 1) / 2);
        } else {
            o[0] = p[0];
            o[1] = p[1];
            o[2] = p[2];
        }
    }
}
