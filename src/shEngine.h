/*
 * SwapHost - the hosted plug-in, its table and the switch between them.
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
// Notes: Docs/code-notes/shEngine.md - "// notes §k" refers there.

#ifndef SH_ENGINE_H
#define SH_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shHost.h"
#include "shLog.h"
#include "shMonitor.h"
#include "shSwitch.h"
#include "shTable.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tShEngine tShEngine;

enum {                  // when held notes come back: shSwitch notes §4
    eShReturnNow = 0,
    eShReturnBeat,
    eShReturnBar,
    eShReturnNewNotes,
};

typedef struct {
    bool   fade;
    double floorGain, fadeSeconds, riseSeconds, settleSeconds;
    int    warmNote;    // -1 none; it is silent whatever fade says
    bool   pause;       // the plug-in is not run while its state goes in
    double gain;        // output
    int    returns;     // eShReturn...
} tShSettings;

typedef struct {
    void (*latencyChanged)(void * user);
    void (*programChanged)(void * user, int program);
    void * user;
} tShTell;

typedef struct {
    double   rate;
    uint32_t maxBlock;
    bool     offline, running;    // running: it has asked for a block just now
} tShHostNow;

tShEngine * sh_engine_create(bool effect, const tShTell * tell);
void sh_engine_destroy(tShEngine * e);

// Main thread
bool sh_engine_load(tShEngine * e, const char * bundle);     // keeps the table if it is the same plug-in, else empties it
void sh_engine_prepare(tShEngine * e, double rate, uint32_t maxBlock, bool offline);
void sh_engine_set_keep_edits(tShEngine * e, bool keep);
void sh_engine_store(tShEngine * e, int program);            // the plug-in as it stands, which becomes the current one
void sh_engine_clear(tShEngine * e, int program);
void sh_engine_rename(tShEngine * e, int program, const char * name);
bool sh_engine_window(tShEngine * e, bool open);
void sh_engine_edit(tShEngine * e, int program);             // goes to it, then opens the plug-in's window
uint32_t sh_engine_latency(tShEngine * e);

// Any thread
bool sh_engine_ask(tShEngine * e, int program);              // false: empty, or it is in already
int sh_engine_current(tShEngine * e);
bool sh_engine_used(tShEngine * e, int program);
bool sh_engine_switching(tShEngine * e);
double sh_engine_last_seconds(tShEngine * e);                // how long the last state took to go in
double sh_engine_whole_seconds(tShEngine * e, int program);  // from being asked for to sounding again, last time; 0 not known

// Main thread; for the panel
const char * sh_engine_name(tShEngine * e, int program);
const char * sh_engine_plugin(tShEngine * e);                                        // "" for none
const char * sh_engine_problem(tShEngine * e);                                       // why it is not there, or ""
void sh_engine_warning(tShEngine * e, double settleSeconds, char * out, size_t len); // what the user should know, or "": shKnown notes §3
bool sh_engine_window_open(tShEngine * e);

tShLog * sh_engine_log(tShEngine * e);
tShMonitor * sh_engine_monitor(tShEngine * e);
tShHostNow sh_engine_host_now(tShEngine * e);

// The saved state. notes §4
uint8_t * sh_engine_save(tShEngine * e, size_t * len);       // the caller frees
bool sh_engine_restore(tShEngine * e, const uint8_t * data, size_t len);

// Audio thread. left and right in place: input, then output
void sh_engine_reset(tShEngine * e);
void sh_engine_process(tShEngine * e, const tShSettings * settings, const tShTime * time, const tShEvent * events, uint32_t count, float * left, float * right, uint32_t frames);

#ifdef __cplusplus
}
#endif

#endif
