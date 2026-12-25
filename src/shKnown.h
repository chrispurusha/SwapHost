/*
 * SwapHost - plug-ins known to need care.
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

// Notes: Docs/code-notes/shKnown.md - "// notes §k" refers there.

#ifndef SH_KNOWN_H
#define SH_KNOWN_H

typedef enum {
    eShKnownNo = 0,      // it cannot be switched
    eShKnownSlow,        // right, but only after amount ms
    eShKnownKeeps,       // right, but its memory grows by about amount MB at every change
    eShKnownUntried,     // not heard yet: the converter's report says so
} tShKnownKind;

typedef struct {
    const char * name;       // its bundle's file name, without .vst3
    tShKnownKind kind;
    int          amount;
    const char * why;
} tShKnown;

const tShKnown * sh_known(const char * bundle);    // NULL: nothing against it

#endif
