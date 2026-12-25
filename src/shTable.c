/*
 * SwapHost - the table of programs, and its saved form.
 *
 * Copyright (C) 2026 Chris Turner <chris_purusha@icloud.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
// Notes: Docs/code-notes/shTable.md - "// notes §k" refers there.

#include <stdlib.h>
#include <string.h>

#include "shTable.h"

#define MAGIC    "SWH1"

void sh_blob_free(tShBlob * blob) {
    free(blob->data);
    blob->data = NULL;
    blob->len  = 0u;
}

bool sh_blob_copy(tShBlob * to, const void * data, size_t len) {
    uint8_t * copy = (len > 0u) ? (uint8_t *)malloc(len) : NULL;

    if ((len > 0u) && (copy == NULL)) {
        return false;
    }

    if (len > 0u) {
        memcpy(copy, data, len);
    }
    sh_blob_free(to);
    to->data = copy;
    to->len  = len;
    return true;
}

void sh_table_clear(tShTable * table) {
    sh_blob_free(&table->live);

    for (int p = 0; p < SH_PROGRAMS; p++) {
        sh_blob_free(&table->program[p].state);
    }

    memset(table, 0, sizeof(*table));
}

// ---- Written: little-endian lengths, notes §1 -------------------------------------------------------------------

typedef struct {
    uint8_t * at;     // NULL: only counting
    size_t    len;
} tWriter;

static void put(tWriter * w, const void * data, size_t len) {
    if ((w->at != NULL) && (len > 0u)) {
        memcpy(w->at + w->len, data, len);
    }
    w->len += len;
}

static void put_u32(tWriter * w, uint32_t v) {
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};

    put(w, b, 4u);
}

static void put_block(tWriter * w, const void * data, size_t len) {
    put_u32(w, (uint32_t)len);
    put(w, data, len);
}

static void put_table(tWriter * w, const tShTable * t) {
    uint32_t used = 0u;

    for (int p = 0; p < SH_PROGRAMS; p++) {
        used += (t->program[p].state.data != NULL) ? 1u : 0u;
    }

    put(w, MAGIC, 4u);
    put_u32(w, (uint32_t)t->current);
    put_block(w, t->path, strlen(t->path));
    put_block(w, t->live.data, t->live.len);
    put_u32(w, used);

    for (int p = 0; p < SH_PROGRAMS; p++) {
        if (t->program[p].state.data != NULL) {
            put_u32(w, (uint32_t)p);
            put_block(w, t->program[p].name, strlen(t->program[p].name));
            put_block(w, t->program[p].state.data, t->program[p].state.len);
        }
    }
}

uint8_t * sh_table_write(const tShTable * table, size_t * len) {
    tWriter w = {NULL, 0u};

    put_table(&w, table);
    w.at = (uint8_t *)malloc(w.len);
    *len = 0u;

    if (w.at != NULL) {
        w.len = 0u;
        put_table(&w, table);
        *len  = w.len;
    }
    return w.at;
}

// ---- Read -------------------------------------------------------------------------------------------------------

typedef struct {
    const uint8_t * at;
    size_t          left;
    bool            bad;
} tReader;

static const uint8_t * get(tReader * r, size_t len) {
    const uint8_t * at = r->at;

    if (r->bad || (len > r->left)) {
        r->bad = true;
        return NULL;
    }
    r->at   += len;
    r->left -= len;
    return at;
}

static uint32_t get_u32(tReader * r) {
    const uint8_t * b = get(r, 4u);

    return (b != NULL) ? ((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24)) : 0u;
}

static void get_text(tReader * r, char * out, size_t size) {
    size_t          len = get_u32(r);
    const uint8_t * at  = get(r, len);

    if (at == NULL) {
        return;
    }
    len      = (len < size) ? len : (size - 1u);
    memcpy(out, at, len);
    out[len] = '\0';
}

static void get_blob(tReader * r, tShBlob * out) {
    size_t          len = get_u32(r);
    const uint8_t * at  = get(r, len);

    if ((at != NULL) && !sh_blob_copy(out, at, len)) {
        r->bad = true;
    }
}

bool sh_table_read_current(const uint8_t * data, size_t len, int * current) {
    tReader         r     = {data, len, false};
    const uint8_t * magic = get(&r, 4u);

    if ((magic == NULL) || (memcmp(magic, MAGIC, 4u) != 0)) {
        return false;
    }
    uint32_t        at    = get_u32(&r);

    *current = (int)at;
    return !r.bad && (at < SH_PROGRAMS);
}

bool sh_table_read(tShTable * table, const uint8_t * data, size_t len) {
    tReader    r       = {data, len, false};
    int        current = 0;

    if (!sh_table_read_current(data, len, &current)) {
        return false;
    }
    tShTable * t       = (tShTable *)calloc(1, sizeof(tShTable));

    if (t == NULL) {
        return false;
    }
    (void)get(&r, 8u);
    t->current = current;
    get_text(&r, t->path, sizeof(t->path));
    get_blob(&r, &t->live);

    for (uint32_t left = get_u32(&r); (left > 0u) && !r.bad; left--) {
        uint32_t p = get_u32(&r);

        if (p >= SH_PROGRAMS) {
            r.bad = true;
            break;
        }
        get_text(&r, t->program[p].name, sizeof(t->program[p].name));
        get_blob(&r, &t->program[p].state);
    }

    if (r.bad) {
        sh_table_clear(t);
    } else {
        sh_table_clear(table);
        *table = *t;
    }
    free(t);
    return !r.bad;
}
