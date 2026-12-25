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

#import <Foundation/Foundation.h>
#include <math.h>
#include <os/lock.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "shEngine.h"

#define TICK_NS          (5 * NSEC_PER_MSEC)
#define IDLE_SECONDS     (0.25)     // no block for this long: the host is not running us
#define OFFLINE_SECONDS  (20.0)     // the longest a render waits for a switch

struct tShEngine {
    bool              effect;
    tShTell           tell;
    os_unfair_lock    lock;         // notes §1: round host, held by the audio thread for a block
    tShHost *         host;
    double            rate;
    uint32_t          maxBlock;
    bool              offline;
    _Atomic bool      pause;

    pthread_mutex_t   tableLock;
    tShTable          table;
    _Atomic bool      used[SH_PROGRAMS];
    _Atomic int       current;
    _Atomic int       target;       // where it is going: a host may say the same program again. notes §2
    bool              keepEdits;
    bool              shut;         // its window, by hand
    bool              touched;      // its window has been open since the program went in
    char              problem[128];

    tShSwitch         swap;
    _Atomic double    lastBlock;
    _Atomic double    lastSeconds;
    dispatch_source_t timer;
    _Atomic double    askedAt;
    tShLog            log;
};

static double now_seconds(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;
}

static void on_main(void (^work)(void)) {
    if (pthread_main_np() != 0) {
        work();
    } else {
        dispatch_async(dispatch_get_main_queue(), work);
    }
}

// ---- The hosted plug-in -----------------------------------------------------------------------------------------

static void set_host(tShEngine * e, tShHost * host) {
    os_unfair_lock_lock(&e->lock);
    tShHost * old = e->host;

    e->host = host;
    os_unfair_lock_unlock(&e->lock);
    sh_host_destroy(old);
    e->tell.latencyChanged(e->tell.user);
}

static bool start_host(tShEngine * e, const char * bundle) {
    char      why[128] = "";
    double    start    = now_seconds();
    tShHost * host     = sh_host_create(bundle, e->effect, why, sizeof(why));

    if ((host != NULL) && (e->maxBlock > 0u) && !sh_host_start(host, e->rate, e->maxBlock, e->offline)) {
        snprintf(why, sizeof(why), "It would not run at this sample rate.");
        sh_host_destroy(host);
        host = NULL;
    }
    snprintf(e->problem, sizeof(e->problem), "%s", why);
    sh_log(&e->log, (host != NULL) ? eShLogLoaded : eShLogNotLoaded, 0, 0, now_seconds() - start);
    set_host(e, host);
    return host != NULL;
}

// What a program sounds as, into the plug-in. notes §2
static void put_in(tShEngine * e, const tShBlob * state) {
    double start = now_seconds();
    bool   pause = atomic_load(&e->pause);

    if ((e->host == NULL) || (state->data == NULL)) {
        return;
    }

    if (pause) {
        os_unfair_lock_lock(&e->lock);
    }
    sh_host_set_state(e->host, state->data, state->len);

    if (pause) {
        os_unfair_lock_unlock(&e->lock);
    }
    atomic_store(&e->lastSeconds, now_seconds() - start);
}

static bool take_state(tShEngine * e, tShBlob * to) {
    tShBlob now = {NULL, 0u};

    if (e->host != NULL) {
        now.data = sh_host_get_state(e->host, &now.len);
    }

    if (now.data == NULL) {
        return false;
    }
    sh_blob_free(to);
    *to = now;
    return true;
}

// notes §3
static void keep_edits(tShEngine * e) {
    if (e->keepEdits && e->touched) {
        sh_engine_store(e, atomic_load(&e->current));
    }
}

static void change_program(tShEngine * e, int program) {
    if (!atomic_load(&e->used[program])) {   // cleared since it was asked for
        atomic_store(&e->target, atomic_load(&e->current));
        return;
    }
    keep_edits(e);
    put_in(e, &e->table.program[program].state);
    atomic_store(&e->current, program);
    sh_log(&e->log, eShLogIn, program, 0, atomic_load(&e->lastSeconds));
    e->touched = (e->host != NULL) && sh_host_window_open(e->host);
    e->tell.programChanged(e->tell.user, program);
}

static void window_closed(tShEngine * e);

static void service(tShEngine * e) {
    int program = sh_switch_take(&e->swap);

    if (e->shut) {
        e->shut = false;
        window_closed(e);
    }

    if (program >= 0) {
        change_program(e, program);
        sh_switch_finished(&e->swap);
    } else if (((now_seconds() - atomic_load(&e->lastBlock)) > IDLE_SECONDS) && (atomic_load(&e->swap.asked) >= 0)) {   // nothing is playing
        change_program(e, atomic_exchange(&e->swap.asked, -1));
    }

    if (e->host != NULL) {
        sh_host_tick(e->host);

        if (sh_host_take_latency_change(e->host)) {
            e->tell.latencyChanged(e->tell.user);
        }
    }
}

tShEngine * sh_engine_create(bool effect, const tShTell * tell) {
    tShEngine * e = (tShEngine *)calloc(1, sizeof(tShEngine));

    if (e == NULL) {
        return NULL;
    }
    e->effect    = effect;
    e->tell      = *tell;
    e->lock      = OS_UNFAIR_LOCK_INIT;
    e->keepEdits = true;
    pthread_mutex_init(&e->tableLock, NULL);
    sh_switch_init(&e->swap);
    e->timer     = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(e->timer, DISPATCH_TIME_NOW, TICK_NS, NSEC_PER_MSEC);
    dispatch_source_set_event_handler(e->timer, ^{
        service(e);
    });
    dispatch_resume(e->timer);
    return e;
}

static void finish(tShEngine * e) {
    sh_host_destroy(e->host);
    sh_table_clear(&e->table);
    pthread_mutex_destroy(&e->tableLock);
    e->timer = nil;
    free(e);
}

void sh_engine_destroy(tShEngine * e) {
    dispatch_source_cancel(e->timer);
    on_main(^{
        finish(e);
    });
}

static void refresh_used(tShEngine * e) {
    for (int p = 0; p < SH_PROGRAMS; p++) {
        atomic_store(&e->used[p], e->table.program[p].state.data != NULL);
    }
}

bool sh_engine_load(tShEngine * e, const char * bundle) {
    char path[SH_PATH_MAX];

    snprintf(path, sizeof(path), "%s", bundle);
    pthread_mutex_lock(&e->tableLock);

    if (strcmp(path, e->table.path) != 0) {
        sh_table_clear(&e->table);
        snprintf(e->table.path, sizeof(e->table.path), "%s", path);
        atomic_store(&e->current, 0);
        atomic_store(&e->target, 0);
        refresh_used(e);
    }
    pthread_mutex_unlock(&e->tableLock);
    e->touched = false;

    if (!start_host(e, path)) {
        return false;
    }
    put_in(e, &e->table.program[atomic_load(&e->current)].state);
    return true;
}

void sh_engine_prepare(tShEngine * e, double rate, uint32_t maxBlock, bool offline) {
    if ((rate == e->rate) && (maxBlock == e->maxBlock) && (offline == e->offline)) {
        return;
    }
    sh_log(&e->log, eShLogPrepared, (int)lround(rate), (int)maxBlock, 0.0);
    os_unfair_lock_lock(&e->lock);
    e->rate     = rate;
    e->maxBlock = maxBlock;
    e->offline  = offline;

    if (e->host != NULL) {
        sh_host_start(e->host, rate, maxBlock, offline);
    }
    os_unfair_lock_unlock(&e->lock);
}

void sh_engine_set_keep_edits(tShEngine * e, bool keep) {
    e->keepEdits = keep;
}

uint32_t sh_engine_latency(tShEngine * e) {
    return (e->host != NULL) ? sh_host_latency(e->host) : 0u;
}

// ---- The table --------------------------------------------------------------------------------------------------

void sh_engine_store(tShEngine * e, int program) {
    tShBlob state = {NULL, 0u};
    double  start = now_seconds();

    if (!take_state(e, &state)) {
        return;
    }
    pthread_mutex_lock(&e->tableLock);
    tShProgram * to = &e->table.program[program];

    sh_blob_free(&to->state);
    to->state  = state;

    if (to->name[0] == '\0') {
        snprintf(to->name, sizeof(to->name), "Program %d", program + 1);
    }
    atomic_store(&e->used[program], true);
    atomic_store(&e->current, program);

    if (!sh_switch_busy(&e->swap)) {    // not the store before a switch
        atomic_store(&e->target, program);
    }
    pthread_mutex_unlock(&e->tableLock);
    sh_log(&e->log, eShLogStored, program, (int)(state.len / 1024u), now_seconds() - start);
    e->touched = sh_host_window_open(e->host);
}

void sh_engine_clear(tShEngine * e, int program) {
    pthread_mutex_lock(&e->tableLock);
    sh_blob_free(&e->table.program[program].state);
    e->table.program[program].name[0] = '\0';
    atomic_store(&e->used[program], false);
    sh_log(&e->log, eShLogCleared, program, 0, 0.0);
    pthread_mutex_unlock(&e->tableLock);
}

void sh_engine_rename(tShEngine * e, int program, const char * name) {
    pthread_mutex_lock(&e->tableLock);
    snprintf(e->table.program[program].name, sizeof(e->table.program[program].name), "%s", name);
    pthread_mutex_unlock(&e->tableLock);
}

bool sh_engine_ask(tShEngine * e, int program) {
    if ((program < 0) || (program >= SH_PROGRAMS)) {
        return false;
    }
    sh_log(&e->log, eShLogAsked, program, 0, 0.0);

    if (!atomic_load(&e->used[program])) {
        sh_log(&e->log, eShLogEmpty, program, 0, 0.0);
        return false;
    }

    if (atomic_exchange(&e->target, program) == program) {
        sh_log(&e->log, eShLogAlready, program, 0, 0.0);
        return false;
    }
    atomic_store(&e->askedAt, now_seconds());
    sh_switch_ask(&e->swap, program);
    return true;
}

int sh_engine_current(tShEngine * e) {
    return atomic_load(&e->current);
}

bool sh_engine_used(tShEngine * e, int program) {
    return atomic_load(&e->used[program]);
}

bool sh_engine_switching(tShEngine * e) {
    return sh_switch_busy(&e->swap);
}

double sh_engine_last_seconds(tShEngine * e) {
    return atomic_load(&e->lastSeconds);
}

const char * sh_engine_name(tShEngine * e, int program) {
    return e->table.program[program].name;
}

const char * sh_engine_plugin(tShEngine * e) {
    static char name[128];

    if (e->host != NULL) {
        return sh_host_name(e->host);
    }
    const char * last = strrchr(e->table.path, '/');

    snprintf(name, sizeof(name), "%s", (last != NULL) ? (last + 1) : e->table.path);
    return name;
}

const char * sh_engine_problem(tShEngine * e) {
    return e->problem;
}

static void window_shut(void * user) {    // by hand: service() does the rest, once the window has finished with it
    ((tShEngine *)user)->shut = true;
}

// ---- Its window -------------------------------------------------------------------------------------------------

static void window_closed(tShEngine * e) {
    if (e->host != NULL) {
        sh_host_close_window(e->host);
        sh_log(&e->log, eShLogWindow, 0, 0, 0.0);
        keep_edits(e);
        e->touched = e->touched && !e->keepEdits;
    }
}

bool sh_engine_window(tShEngine * e, bool open) {
    char title[256];

    if (e->host == NULL) {
        return false;
    }

    if (!open) {
        if (sh_host_window_open(e->host)) {
            window_closed(e);
        }
        return true;
    }
    snprintf(title, sizeof(title), "%s", sh_host_name(e->host));

    if (!sh_host_open_window(e->host, title, window_shut, e)) {
        return false;
    }
    e->touched = true;
    sh_log(&e->log, eShLogWindow, 1, 0, 0.0);
    return true;
}

bool sh_engine_window_open(tShEngine * e) {
    return (e->host != NULL) && sh_host_window_open(e->host);
}

// ---- Saved. notes §4 --------------------------------------------------------------------------------------------

uint8_t * sh_engine_save(tShEngine * e, size_t * len) {
    int     current = atomic_load(&e->current);
    tShBlob live    = {NULL, 0u};
    double  start   = now_seconds();
    bool    differs = (e->host != NULL) && (e->touched || !atomic_load(&e->used[current]));

    if (differs) {
        take_state(e, &live);
    }
    pthread_mutex_lock(&e->tableLock);

    if (e->host != NULL) {    // without it, what was loaded goes back as it came
        sh_blob_free(&e->table.live);
        e->table.live = live;
    }
    e->table.current = current;
    uint8_t * out   = sh_table_write(&e->table, len);

    pthread_mutex_unlock(&e->tableLock);
    sh_log(&e->log, eShLogSaved, 0, (int)(*len / 1024u), now_seconds() - start);
    return out;
}

bool sh_engine_restore(tShEngine * e, const uint8_t * data, size_t len) {
    char was[SH_PATH_MAX];

    snprintf(was, sizeof(was), "%s", e->table.path);
    pthread_mutex_lock(&e->tableLock);
    bool ok   = sh_table_read(&e->table, data, len);
    bool same = strcmp(was, e->table.path) == 0;

    if (ok) {
        atomic_store(&e->current, e->table.current);
        atomic_store(&e->target, e->table.current);
        refresh_used(e);
    }
    pthread_mutex_unlock(&e->tableLock);

    if (!ok) {
        return false;
    }
    sh_log(&e->log, eShLogRestored, 0, (int)(len / 1024u), 0.0);
    on_main(^{
        const tShBlob * state = (e->table.live.data != NULL) ? &e->table.live : &e->table.program[atomic_load(&e->current)].state;

        e->touched = false;

        if (e->table.path[0] == '\0') {
            set_host(e, NULL);
        } else if ((e->host != NULL) && same) {    // the host's undo: the plug-in is here already
            put_in(e, state);
        } else if (start_host(e, e->table.path)) {
            put_in(e, state);
        }
        e->touched = (e->host != NULL) && ((e->table.live.data != NULL) || sh_host_window_open(e->host));
        e->tell.programChanged(e->tell.user, atomic_load(&e->current));
    });
    return true;
}

tShLog * sh_engine_log(tShEngine * e) {
    return &e->log;
}

// ---- Audio ------------------------------------------------------------------------------------------------------

void sh_engine_reset(tShEngine * e) {
    sh_switch_forget(&e->swap);

    if (os_unfair_lock_trylock(&e->lock)) {
        if (e->host != NULL) {
            sh_host_silence(e->host);
        }
        os_unfair_lock_unlock(&e->lock);
    }
}

static void log_phase(tShEngine * e, int was, int now) {
    if (was == now) {
        return;
    }

    if (now == eShDown) {
        sh_log(&e->log, eShLogDown, 0, 0, 0.0);
    }

    if (now == eShSwap) {
        sh_log(&e->log, eShLogSwap, 0, (int)sh_switch_notes(&e->swap, eShNoteOff), 0.0);
    } else if (now == eShUp) {
        sh_log(&e->log, eShLogUp, 0, (int)sh_switch_notes(&e->swap, eShNoteOn), now_seconds() - atomic_load(&e->askedAt));
    }
}

// Off line there is no time to pass: wait for the switch itself, then the settling in real time
static void wait_offline(tShEngine * e, const tShSettings * settings) {
    double end = now_seconds() + OFFLINE_SECONDS;

    while (!atomic_load(&e->swap.done) && (now_seconds() < end)) {
        if (pthread_main_np() != 0) {
            service(e);
        } else {
            usleep(1000);
        }
    }

    usleep((useconds_t)(settings->settleSeconds * 1e6));
}

void sh_engine_process(tShEngine * e, const tShSettings * settings, const tShTime * time, const tShEvent * events, uint32_t count,
                       float * left, float * right, uint32_t frames) {
    double       rate = (e->rate > 0.0) ? e->rate : 48000.0;
    tShSwitchHow how  = {
        settings->fade || (settings->warmNote >= 0), (settings->warmNote >= 0) ? 0.0f : (float)settings->floorGain,
        (uint32_t)(settings->fadeSeconds * rate), e->offline ? 0u : (uint32_t)(settings->settleSeconds * rate), settings->warmNote
    };

    double       start = now_seconds();

    atomic_store(&e->lastBlock, start);
    atomic_store(&e->pause, settings->pause);
    int          was  = atomic_load(&e->swap.phase);

    sh_switch_begin(&e->swap, &how, events, count, frames);
    log_phase(e, was, atomic_load(&e->swap.phase));

    bool         ran  = false;

    if (os_unfair_lock_trylock(&e->lock)) {
        if ((e->host != NULL) && (frames <= e->maxBlock)) {
            sh_host_process(e->host, time, e->swap.out, e->swap.outCount, left, right, left, right, frames);
            ran = true;
        }
        os_unfair_lock_unlock(&e->lock);
    }

    if (!ran) {
        memset(left, 0, frames * sizeof(float));
        memset(right, 0, frames * sizeof(float));
    }
    sh_switch_end(&e->swap, &how, left, right, frames);

    for (uint32_t f = 0; f < frames; f++) {
        left[f]  *= (float)settings->gain;
        right[f] *= (float)settings->gain;
    }

    double       took = now_seconds() - start;

    if (!e->offline && (took > ((double)frames / rate))) {
        sh_log(&e->log, eShLogLate, 0, 0, took);
    }

    if (e->offline && (atomic_load(&e->swap.phase) == eShSwap)) {
        wait_offline(e, settings);
    }
}
