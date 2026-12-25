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
#ifndef SH_MONITOR_H
#define SH_MONITOR_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    // From the audio thread, a block at a time
    _Atomic double   load;            // part of a block's time that it takes: over about a second
    _Atomic double   worst;           // ... and the most since cleared
    _Atomic uint32_t late;            // blocks that took longer than they last
    _Atomic double   lateSeconds;     // the last of them
    _Atomic int      lateProgram;
    _Atomic bool     lateChanging;    // ... while going to another
    _Atomic uint32_t frames;
    _Atomic bool     playing;
    _Atomic double   tempo;
    _Atomic double   wantedAt;        // the switch began to wait for the main thread
    // From the main thread
    _Atomic double   wait;            // until its state began to go in
    _Atomic double   waitWorst;
    // From any
    _Atomic int      asked;           // the last program change from the host, -1 none yet
    _Atomic bool     askedByDial;     // ... on Program Select
    _Atomic double   askedAt;
    _Atomic bool     clear;
} tShMonitor;

typedef struct {
    double   seconds, took;           // how long the block lasts, and took
    uint32_t frames;
    bool     timed;                   // false off line, where a block may take as long as it likes
    bool     playing, changing;
    double   tempo;
    int      program;
} tShMonitorBlock;

void sh_monitor_init(tShMonitor * m);
bool sh_monitor_block(tShMonitor * m, const tShMonitorBlock * block);    // audio thread; true if it was late
void sh_monitor_asked(tShMonitor * m, int program, bool byDial, double now);
void sh_monitor_wants(tShMonitor * m, double now);                       // audio thread
void sh_monitor_changes(tShMonitor * m, double now);                     // main thread
void sh_monitor_clear(tShMonitor * m);                                   // the worst and the late ones

#endif
