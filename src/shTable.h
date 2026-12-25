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

#ifndef SH_TABLE_H
#define SH_TABLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SH_PROGRAMS    (128)
#define SH_NAME_MAX    (48)
#define SH_PATH_MAX    (1024)

typedef struct {
    uint8_t * data;
    size_t    len;
} tShBlob;

typedef struct {
    char    name[SH_NAME_MAX];
    tShBlob state;           // no data: empty
} tShProgram;

// notes §1
typedef struct {
    char       path[SH_PATH_MAX];   // the hosted plug-in's bundle, "" for none
    int        current;
    tShBlob    live;                // the plug-in as it stands, where the current program does not say
    tShProgram program[SH_PROGRAMS];
} tShTable;

void sh_blob_free(tShBlob * blob);
bool sh_blob_copy(tShBlob * to, const void * data, size_t len);

void sh_table_clear(tShTable * table);
// The caller frees; NULL if there is no memory for it
uint8_t * sh_table_write(const tShTable * table, size_t * len);
// false leaves the table as it was
bool sh_table_read(tShTable * table, const uint8_t * data, size_t len);
bool sh_table_read_current(const uint8_t * data, size_t len, int * current);   // the one number, without the rest

#ifdef __cplusplus
}
#endif

#endif
