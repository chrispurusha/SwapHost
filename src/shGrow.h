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

// Notes: Docs/code-notes/shGrow.md - "// notes §k" refers there.

#ifndef SH_GROW_H
#define SH_GROW_H

#include <stdbool.h>

#define SH_GROW_CHANGES    (10)    // in one stretch
#define SH_GROW_RISES      (3)     // stretches in a row that must rise
#define SH_GROW_LEAST      (10.0)  // MB each

typedef struct {
    double lowest;                 // MB, in the stretch under way
    double was[SH_GROW_RISES + 1]; // the lowest of those before it, the newest first
    int    changes;
    int    stretches;
} tShGrow;

void sh_grow_clear(tShGrow * g);
bool sh_grow_change(tShGrow * g, double megabytes);  // the memory in use at a change; true when a stretch is complete
double sh_grow_leaking(const tShGrow * g);           // MB over the last SH_GROW_CHANGES * SH_GROW_RISES changes; 0: it is not. notes §1

#endif
