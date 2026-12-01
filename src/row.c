#include <string.h>
#include "codec.h"
#include "row.h"

int row_encode(const schema *s, const value *v, uint8_t *out, uint16_t cap)
{
    if (!s || !v || !out || s->n_cols < 1 || s->n_cols > ROW_MAX_COLS)
        return -1;

    int nb = (s->n_cols + 7) / 8;
    if (cap < nb)
        return -1;
    memset(out, 0, (size_t)nb);

    int pos = nb;
    for (int i = 0; i < s->n_cols; i++) {
        const column *c = &s->cols[i];

        if (v[i].is_null) {
            out[i / 8] |= (uint8_t)(1u << (i % 8));
            continue;
        }

        switch (c->type) {
        case COL_INT:
            if (pos + 4 > cap) return -1;
            put32(out + pos, v[i].num);
            pos += 4;
            break;

        case COL_CHAR:
            if (v[i].len > c->n || pos + c->n > cap || (v[i].len && !v[i].str)) return -1;
            if (v[i].len) memcpy(out + pos, v[i].str, v[i].len);
            memset(out + pos + v[i].len, 0, (size_t)(c->n - v[i].len)); // always exactly n bytes 
            pos += c->n;
            break;

        case COL_VARCHAR:
            if (v[i].len > c->n || pos + 2 + v[i].len > cap || (v[i].len && !v[i].str)) return -1;
            put16(out + pos, v[i].len);
            if (v[i].len) memcpy(out + pos + 2, v[i].str, v[i].len);
            pos += 2 + v[i].len;
            break;
        }
    }
    return pos;
}

int row_decode(const schema *s, const uint8_t *in, uint16_t len, value *v)
{
    if (!s || !in || !v || s->n_cols < 1 || s->n_cols > ROW_MAX_COLS)
        return -1;

    int nb = (s->n_cols + 7) / 8;
    if (len < nb)
        return -1;

    int pos = nb;
    for (int i = 0; i < s->n_cols; i++) {
        const column *c = &s->cols[i];
        memset(&v[i], 0, sizeof v[i]);

        if ((in[i / 8] >> (i % 8)) & 1) {
            v[i].is_null = true;
            continue;
        }

        switch (c->type) {
        case COL_INT:
            if (pos + 4 > len) return -1;
            v[i].num = get32(in + pos);
            pos += 4;
            break;

        case COL_CHAR: {
            if (pos + c->n > len) return -1;
            const char *str = (const char *)in + pos;
            uint16_t l = c->n;
            while (l > 0 && str[l - 1] == '\0') // drop the padding
                l--;
            v[i].str = str;
            v[i].len = l;
            pos += c->n;
            break;
        }

        case COL_VARCHAR: {
            if (pos + 2 > len) return -1;
            uint16_t l = get16(in + pos);
            if (l > c->n || pos + 2 + l > len) return -1;
            v[i].str = (const char *)in + pos + 2;
            v[i].len = l;
            pos += 2 + l;
            break;
        }
        }
    }
    return pos == len ? 0 : -1;                       /* leftover bytes mean the row is corrupt */
}