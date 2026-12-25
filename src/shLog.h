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
#ifndef SH_LOG_H
#define SH_LOG_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#define SH_LOG_LINES    (1024)

typedef enum {
    eShLogAsked = 0,     // a program change: a program
    eShLogEmpty,
    eShLogAlready,
    eShLogDown,          // the fade out begins
    eShLogSwap,          // b notes released, the state is asked for
    eShLogIn,            // a program's state is in, after seconds
    eShLogRefused,       // the plug-in would not take a program's state
    eShLogCare,          // it is one known to need care: a its tShKnownKind, b its amount
    eShLogGrown,         // it may leak: a MB over b changes
    eShLogUp,            // b notes sent again, seconds since it was asked for
    eShLogStored,        // b kilobytes
    eShLogCleared,
    eShLogLoaded,        // the plug-in, after seconds
    eShLogNotLoaded,
    eShLogSaved,         // the host took the whole state: b kilobytes
    eShLogRestored,
    eShLogPrepared,      // a rate, b frames
    eShLogLate,          // a block took seconds, longer than it lasts
    eShLogWindow,        // a 1 opened, 0 closed
} tShLogKind;

typedef struct {
    uint64_t   number;   // 0: being written
    double     at;       // wall clock, seconds since 1970
    tShLogKind kind;
    int        a, b;
    double     seconds;
} tShLogLine;

typedef struct {
    atomic_bool      on;
    atomic_bool      filed;      // written to a file as well
    uint64_t         written;    // ... up to here
    _Atomic uint64_t count;
    _Atomic uint64_t from;       // cleared up to here
    struct {
        _Atomic uint64_t number;
        double           at;
        int              kind, a, b;
        double           seconds;
    } line[SH_LOG_LINES];
} tShLog;

// Any thread, the audio thread's among them: no lock and nothing made
void sh_log(tShLog * log, tShLogKind kind, int a, int b, double seconds);
void sh_log_clear(tShLog * log);
uint32_t sh_log_count(tShLog * log);
void sh_log_to_file(tShLog * log);                               // often, from one thread: what is new since
bool sh_log_line(tShLog * log, uint32_t back, tShLogLine * out); // back: 0 the newest
void sh_log_text(const tShLogLine * line, char * out, size_t len);

#endif
