/*
 * SwapHost - what it and its plug-in cost, and what the host is doing.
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
// Notes: Docs/code-notes/shMonitor.md
#include "shMonitor.h"

#define GET(a)       atomic_load_explicit(&m->a, memory_order_relaxed)
#define SET(a, x)    atomic_store_explicit(&m->a, (x), memory_order_relaxed)

void sh_monitor_init(tShMonitor * m) {
    SET(asked, -1);
}

bool sh_monitor_block(tShMonitor * m, const tShMonitorBlock * block) {
    SET(frames, block->frames);
    SET(playing, block->playing);
    SET(tempo, block->tempo);

    if (GET(clear)) {
        SET(clear, false);
        SET(worst, 0.0);
        SET(late, 0u);
    }

    if (!block->timed || (block->seconds <= 0.0)) {
        return false;
    }
    double part = block->took / block->seconds, was = GET(load);

    SET(load, was + ((part - was) * ((block->seconds < 1.0) ? block->seconds : 1.0)));

    if (part > GET(worst)) {
        SET(worst, part);
    }

    if (part <= 1.0) {
        return false;
    }
    SET(lateSeconds, block->took);
    SET(lateProgram, block->program);
    SET(lateChanging, block->changing);
    SET(late, GET(late) + 1u);
    return true;
}

void sh_monitor_asked(tShMonitor * m, int program, bool byDial, double now) {
    SET(askedAt, now);
    SET(askedByDial, byDial);
    SET(asked, program);
}

void sh_monitor_wants(tShMonitor * m, double now) {
    SET(wantedAt, now);
}

void sh_monitor_changes(tShMonitor * m, double now) {
    double from = GET(wantedAt);

    if (from <= 0.0) {    // made with nothing playing: nobody waited
        return;
    }
    SET(wantedAt, 0.0);
    SET(wait, now - from);

    if ((now - from) > GET(waitWorst)) {
        SET(waitWorst, now - from);
    }
}

void sh_monitor_clear(tShMonitor * m) {
    SET(waitWorst, 0.0);
    SET(clear, true);
}
