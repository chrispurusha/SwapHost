/*
 * SwapHost - one switch from a program to another, on the audio thread.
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
// Notes: Docs/code-notes/shSwitch.md - "// notes §k" refers there.

#ifndef SH_SWITCH_H
#define SH_SWITCH_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#define SH_CONTROLS      (130)     // 128 controllers, channel pressure, pitch bend
#define SH_EVENTS_MAX    (4096)

typedef enum {
    eShNoteOff = 0,
    eShNoteOn,
    eShPressure,    // one key's
    eShControl,     // key is the controller, 128 channel pressure, 129 bend; value 0 to 1
} tShEventKind;

typedef struct {
    tShEventKind kind;
    uint32_t     offset;
    uint8_t      channel;
    uint8_t      key;
    float        value;
} tShEvent;

typedef enum {
    eShPlaying = 0,
    eShDown,        // fading out
    eShSwap,        // the main thread is putting the state in
    eShSettle,      // notes §2
    eShUp,          // fading in
} tShPhase;

typedef struct {
    bool     fade;
    float    floor;          // gain while switching
    uint32_t fadeFrames;     // from 1 to 0
    uint32_t riseFrames;     // ... and back
    uint32_t settleFrames;
    int      warmNote;       // played while it settles, -1 none: notes §3
    uint32_t returnFrames;   // from this block to where the held notes may come back: notes §4
    bool     newNotesOnly;   // ... or they do not
} tShSwitchHow;

// notes §1: one per instance
typedef struct {
    atomic_int  asked;       // a program to go to, -1 none: any thread
    atomic_int  request;     // audio thread to main thread, -1 none
    atomic_bool done;        // main thread to audio thread
    atomic_int  phase;       // the audio thread's; others may look
    float       gain;
    uint32_t    settleLeft;
    int         warming;              // the note now warming it, -1 none
    bool        requested;
    float       held[16][128];        // velocity, 0 when up
    float       control[SH_CONTROLS]; // the last value, below 0 never seen
    tShEvent    out[SH_EVENTS_MAX];
    uint32_t    outCount;
} tShSwitch;

void sh_switch_init(tShSwitch * s);
void sh_switch_ask(tShSwitch * s, int program);
bool sh_switch_busy(tShSwitch * s);
void sh_switch_forget(tShSwitch * s);    // the host's reset: every note is up

// Audio thread, in this order round the hosted plug-in's own block. begin leaves in out[] what the plug-in is to be given
void sh_switch_begin(tShSwitch * s, const tShSwitchHow * how, const tShEvent * events, uint32_t count, uint32_t frames);
void sh_switch_end(tShSwitch * s, const tShSwitchHow * how, float * left, float * right, uint32_t frames);

uint32_t sh_switch_notes(const tShSwitch * s, tShEventKind kind);   // how many of these are in out[]

// Main thread: the program to put in now, or -1; finished once it is in
int sh_switch_take(tShSwitch * s);
void sh_switch_finished(tShSwitch * s);

#endif
