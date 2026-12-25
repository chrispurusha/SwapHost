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

#include <string.h>

#include "shGrow.h"

void sh_grow_clear(tShGrow * g) {
    memset(g, 0, sizeof(*g));
}

bool sh_grow_change(tShGrow * g, double megabytes) {
    if ((g->changes == 0) || (megabytes < g->lowest)) {
        g->lowest = megabytes;
    }

    if (++g->changes < SH_GROW_CHANGES) {
        return false;
    }
    memmove(&g->was[1], &g->was[0], sizeof(g->was) - sizeof(g->was[0]));
    g->was[0]  = g->lowest;
    g->changes = 0;
    g->stretches++;
    return true;
}

double sh_grow_leaking(const tShGrow * g) {
    if (g->stretches <= SH_GROW_RISES) {
        return 0.0;
    }

    for (int i = 0; i < SH_GROW_RISES; i++) {
        if ((g->was[i] - g->was[i + 1]) < SH_GROW_LEAST) {
            return 0.0;
        }
    }

    return g->was[0] - g->was[SH_GROW_RISES];
}
