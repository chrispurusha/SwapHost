/*
 * SwapHost - what one copy did and when, for its Log page.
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

// Notes: Docs/code-notes/shLog.md
#include <math.h>
#include <stdio.h>
#include <time.h>

#include "shLog.h"

void sh_log(tShLog * log, tShLogKind kind, int a, int b, double seconds) {
    struct timespec now;

    if (!atomic_load(&log->on)) {
        return;
    }
    clock_gettime(CLOCK_REALTIME, &now);
    uint64_t        number = atomic_fetch_add(&log->count, 1u) + 1u;
    uint32_t        i      = (uint32_t)(number % SH_LOG_LINES);

    atomic_store(&log->line[i].number, 0u);
    log->line[i].at      = (double)now.tv_sec + ((double)now.tv_nsec * 1e-9);
    log->line[i].kind    = (int)kind;
    log->line[i].a       = a;
    log->line[i].b       = b;
    log->line[i].seconds = seconds;
    atomic_store(&log->line[i].number, number);
}

void sh_log_clear(tShLog * log) {
    atomic_store(&log->from, atomic_load(&log->count));
}

uint32_t sh_log_count(tShLog * log) {
    uint64_t n = atomic_load(&log->count) - atomic_load(&log->from);

    return (n < (SH_LOG_LINES - 1u)) ? (uint32_t)n : (SH_LOG_LINES - 1u);
}

bool sh_log_line(tShLog * log, uint32_t back, tShLogLine * out) {
    uint64_t number = atomic_load(&log->count) - back;
    uint32_t i      = (uint32_t)(number % SH_LOG_LINES);

    if ((back >= sh_log_count(log)) || (atomic_load(&log->line[i].number) != number)) {
        return false;
    }
    *out = (tShLogLine){
        number, log->line[i].at, (tShLogKind)log->line[i].kind, log->line[i].a, log->line[i].b, log->line[i].seconds
    };
    return atomic_load(&log->line[i].number) == number;
}

void sh_log_text(const tShLogLine * line, char * out, size_t len) {
    time_t    when      = (time_t)line->at;
    struct tm local;
    char      what[128] = "";
    int       a = line->a, b = line->b;
    double    ms        = line->seconds * 1000.0;

    localtime_r(&when, &local);

    switch (line->kind) {
        case eShLogAsked:     snprintf(what, sizeof(what), "Program change %d", a + 1);
            break;
        case eShLogEmpty:     snprintf(what, sizeof(what), "Program %d is empty: nothing done", a + 1);
            break;
        case eShLogAlready:   snprintf(what, sizeof(what), "Program %d is in already: nothing done", a + 1);
            break;
        case eShLogDown:      snprintf(what, sizeof(what), "Fading down");
            break;
        case eShLogSwap:      snprintf(what, sizeof(what), "%d %s released, state asked for", b, (b == 1) ? "note" : "notes");
            break;
        case eShLogIn:        snprintf(what, sizeof(what), "Program %d in, %.0f ms", a + 1, ms);
            break;
        case eShLogUp:        snprintf(what, sizeof(what), "%d held %s sent again, %.0f ms after it was asked", b, (b == 1) ? "note" : "notes", ms);
            break;
        case eShLogStored:    snprintf(what, sizeof(what), "Stored as program %d: %d KB, %.0f ms", a + 1, b, ms);
            break;
        case eShLogCleared:   snprintf(what, sizeof(what), "Program %d cleared", a + 1);
            break;
        case eShLogLoaded:    snprintf(what, sizeof(what), "Plug-in loaded, %.0f ms", ms);
            break;
        case eShLogNotLoaded: snprintf(what, sizeof(what), "The plug-in could not be loaded");
            break;
        case eShLogSaved:     snprintf(what, sizeof(what), "The host saved everything: %d KB, %.0f ms", b, ms);
            break;
        case eShLogRestored:  snprintf(what, sizeof(what), "Restored from the host's project: %d KB", b);
            break;
        case eShLogPrepared:  snprintf(what, sizeof(what), "The host runs at %d Hz, up to %d frames", a, b);
            break;
        case eShLogLate:      snprintf(what, sizeof(what), "Late: a block took %.1f ms", ms);
            break;
        case eShLogWindow:    snprintf(what, sizeof(what), "Plug-in window %s", (a == 1) ? "opened" : "closed");
            break;
    }
    snprintf(out, len, "%02d:%02d:%02d.%03d   %s", local.tm_hour, local.tm_min, local.tm_sec, (int)(fmod(line->at, 1.0) * 1000.0), what);
}
