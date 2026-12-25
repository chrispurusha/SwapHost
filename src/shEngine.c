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

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shEngine.h"
#include "shGrow.h"
#include "shKnown.h"
#include "shLock.h"
#include "shPlatform.h"

#define IDLE_SECONDS       (0.25)   // no block for this long: the host is not running us
#define OFFLINE_SECONDS    (20.0)   // the longest a render waits for a switch
#define HELD_SECONDS       (0.25)   // no tick for this long in a render: the host is waiting for us on its main thread. notes §9
#define LONG_SECONDS       (0.03)   // a state slower than this lets the others ask first. notes §6
#define ROOM_SECONDS       (0.02)   // ... for this long

struct tShEngine {
    bool            effect;
    tShTell         tell;
    tShLock         lock;           // notes §1: round host, held by the audio thread for a block
    tShHost *       host;
    double          rate;
    uint32_t        maxBlock;
    bool            offline;
    _Atomic bool    pause;
    bool            held;           // a render's switch went back to the host unfinished. notes §9

    pthread_mutex_t tableLock;
    tShTable        table;
    _Atomic bool    used[SH_PROGRAMS];
    _Atomic int     current;
    _Atomic int     target;         // where it is going: a host may say the same program again. notes §2
    bool            keepEdits;
    bool            shut;           // its window, by hand
    bool            opens;          // ... to be opened once the program asked for is in
    bool            touched;        // its window has been open since the program went in
    char            problem[128];
    int             refused;        // the program whose state it would not take, -1 none

    tShSwitch       swap;
    _Atomic double  lastBlock;
    _Atomic double  lastSeconds;
    tShGrow         grow;               // the host's memory at each change. shGrow notes §1
    bool            seen[SH_PROGRAMS];  // has been in since the plug-in was loaded
    _Atomic double  whole[SH_PROGRAMS]; // seconds from being asked for to sounding again, last time. notes §7
    tShTicker *     ticker;
    bool            same;               // what was restored is for the plug-in already here
    _Atomic double  askedAt;
    int             waiting;            // the program to put in once it is this one's turn, -1 none. notes §6
    double          waitsFrom;
    double          cost[SH_PROGRAMS];  // seconds each took last time, 0 not known
    tShEngine *     nextWaiting;
    tShLog          log;
    tShMonitor      monitor;
};

static _Atomic double gTicked;         // when the main thread last came round to us
static tShEngine *    gWaiting = NULL; // every instance with a program to put in: main thread

static _Atomic int    gInside  = 0;    // calls into a hosted plug-in under way: it may run the messages, and so our tick, from inside. notes §8

static void run_on_main(void ( *work )(void * user, int number), tShEngine * e) {
    if (sh_on_main_thread()) {
        work(e, 0);
    } else {
        sh_later(work, e, 0);
    }
}

// ---- The hosted plug-in -----------------------------------------------------------------------------------------

static void set_host(tShEngine * e, tShHost * host) {
    sh_lock(&e->lock);
    tShHost * old = e->host;

    e->host = host;
    sh_unlock(&e->lock);
    sh_host_destroy(old);
    e->tell.latencyChanged(e->tell.user);
}

static bool start_host(tShEngine * e, const char * bundle) {
    char             why[128] = "";
    char             found[SH_PATH_MAX];
    double           start    = sh_now();
    bool             there    = sh_host_find(bundle, found, sizeof(found));

    atomic_fetch_add(&gInside, 1);
    tShHost *        host     = there ? sh_host_create(found, e->effect, why, sizeof(why)) : NULL;

    if (!there) {
        snprintf(why, sizeof(why), "It is not installed. Its programs are kept.");
    }

    if ((host != NULL) && (e->maxBlock > 0u) && !sh_host_start(host, e->rate, e->maxBlock, e->offline)) {
        snprintf(why, sizeof(why), "It would not run at this sample rate.");
        sh_host_destroy(host);
        host = NULL;
    }
    atomic_fetch_sub(&gInside, 1);
    snprintf(e->problem, sizeof(e->problem), "%s", why);
    sh_log(&e->log, (host != NULL) ? eShLogLoaded : eShLogNotLoaded, 0, 0, sh_now() - start);
    e->refused = -1;
    sh_grow_clear(&e->grow);
    memset(e->seen, 0, sizeof(e->seen));
    const tShKnown * known    = sh_known(bundle);

    if ((host != NULL) && (known != NULL)) {
        sh_log(&e->log, eShLogCare, (int)known->kind, known->amount, 0.0);
    }
    set_host(e, host);
    return host != NULL;
}

static void watch_memory(tShEngine * e, int program) {
    if (e->seen[program] && sh_grow_change(&e->grow, sh_megabytes()) && (sh_grow_leaking(&e->grow) > 0.0)) {
        sh_log(&e->log, eShLogGrown, (int)sh_grow_leaking(&e->grow), SH_GROW_CHANGES * SH_GROW_RISES, 0.0);
    }
    e->seen[program] = true;
}

// What a program sounds as, into the plug-in. notes §2
static void put_in(tShEngine * e, int program, const tShBlob * state) {
    double   start   = sh_now();
    bool     pause   = atomic_load(&e->pause);

    if ((e->host == NULL) || (state->data == NULL)) {
        return;
    }
    uint32_t latency = sh_host_latency(e->host);

    watch_memory(e, program);
    start      = sh_now();

    if (pause) {
        sh_lock(&e->lock);
    }
    atomic_fetch_add(&gInside, 1);
    bool     took    = sh_host_set_state(e->host, state->data, state->len);

    atomic_fetch_sub(&gInside, 1);

    if (pause) {
        sh_unlock(&e->lock);
    }
    atomic_store(&e->lastSeconds, sh_now() - start);
    e->refused = took ? -1 : program;

    if (!took) {
        sh_log(&e->log, eShLogRefused, program, 0, 0.0);
    }

    if (sh_host_latency(e->host) != latency) {    // not every plug-in says so itself
        e->tell.latencyChanged(e->tell.user);
    }
}

static bool take_state(tShEngine * e, tShBlob * to) {
    tShBlob now = {NULL, 0u};

    if (e->host != NULL) {
        atomic_fetch_add(&gInside, 1);
        now.data = sh_host_get_state(e->host, &now.len);
        atomic_fetch_sub(&gInside, 1);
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

static void window_title(tShEngine * e, char * out, size_t len) {    // the plug-in, and the program being edited
    int program = atomic_load(&e->current);

    snprintf(out, len, "%s - %d %s", sh_host_name(e->host), program + 1, e->table.program[program].name);
}

static void change_program(tShEngine * e, int program) {
    if (!atomic_load(&e->used[program])) {   // cleared since it was asked for
        atomic_store(&e->target, atomic_load(&e->current));
        return;
    }
    keep_edits(e);
    put_in(e, program, &e->table.program[program].state);
    e->cost[program] = atomic_load(&e->lastSeconds);
    atomic_store(&e->current, program);
    sh_log(&e->log, eShLogIn, program, 0, atomic_load(&e->lastSeconds));
    e->touched       = (e->host != NULL) && sh_host_window_open(e->host);

    if (e->touched) {
        char title[256];

        window_title(e, title, sizeof(title));
        sh_host_title(e->host, title);
    }
    e->tell.programChanged(e->tell.user, program);
}

static void window_closed(tShEngine * e);

// ---- Whose turn it is. notes §6 ---------------------------------------------------------------------------------

static double cost_of(const tShEngine * e) {
    double known = e->cost[e->waiting];

    return (known > 0.0) ? known : atomic_load(&e->lastSeconds);
}

static void stop_waiting(tShEngine * e) {
    for (tShEngine ** at = &gWaiting; *at != NULL; at = &(*at)->nextWaiting) {
        if (*at == e) {
            *at        = e->nextWaiting;
            e->waiting = -1;
            return;
        }
    }
}

static void start_waiting(tShEngine * e, int program) {
    stop_waiting(e);
    e->waiting     = program;
    e->waitsFrom   = sh_now();
    e->nextWaiting = gWaiting;
    gWaiting       = e;
}

static bool my_turn(const tShEngine * e) {
    double cost = cost_of(e);

    if (e->offline) {    // nothing else may be running
        return true;
    }

    if ((cost > LONG_SECONDS) && ((sh_now() - e->waitsFrom) < ROOM_SECONDS)) {
        return false;
    }

    for (const tShEngine * o = gWaiting; o != NULL; o = o->nextWaiting) {
        double theirs = cost_of(o);

        if ((o != e) && !o->offline && ((theirs < cost) || ((theirs == cost) && (o->waitsFrom < e->waitsFrom)))) {
            return false;
        }
    }

    return true;
}

static void service(void * user) {
    tShEngine * e       = (tShEngine *)user;

    atomic_store(&gTicked, sh_now());

    if (atomic_load(&gInside) > 0) {
        return;
    }
    int         program = sh_switch_take(&e->swap);

    sh_log_to_file(&e->log);

    if (e->shut) {
        e->shut = false;
        window_closed(e);
    }

    if (program >= 0) {
        start_waiting(e, program);
    }

    if (e->waiting >= 0) {
        if (my_turn(e)) {
            program = e->waiting;
            stop_waiting(e);
            sh_monitor_changes(&e->monitor, sh_now());
            change_program(e, program);
            sh_switch_finished(&e->swap);
        }
    } else if (((sh_now() - atomic_load(&e->lastBlock)) > IDLE_SECONDS) && (atomic_load(&e->swap.asked) >= 0)) {   // nothing is playing
        change_program(e, atomic_exchange(&e->swap.asked, -1));
    }

    if (e->opens && !sh_switch_busy(&e->swap)) {
        e->opens = false;
        (void)sh_engine_window(e, true);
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
    e->lock      = (tShLock)SH_LOCK_INIT;
    e->keepEdits = true;
    e->waiting   = -1;
    e->refused   = -1;
    pthread_mutex_init(&e->tableLock, NULL);
    sh_monitor_init(&e->monitor);
    sh_switch_init(&e->swap);
    e->ticker    = sh_ticker_start(service, e);
    return e;
}

static void finish(void * user, int number) {
    tShEngine * e = (tShEngine *)user;

    (void)number;
    stop_waiting(e);
    sh_host_destroy(e->host);
    sh_table_clear(&e->table);
    pthread_mutex_destroy(&e->tableLock);
    free(e);
}

void sh_engine_destroy(tShEngine * e) {
    sh_ticker_stop(e->ticker);
    run_on_main(finish, e);
}

static void refresh_used(tShEngine * e) {
    for (int p = 0; p < SH_PROGRAMS; p++) {
        atomic_store(&e->used[p], e->table.program[p].state.data != NULL);
    }
}

static bool same_plugin(const char * a, const char * b) {    // by its file's name
    const char * nameA = strrchr(a, '/'), * nameB = strrchr(b, '/');

    return strcmp((nameA != NULL) ? nameA : a, (nameB != NULL) ? nameB : b) == 0;
}

bool sh_engine_load(tShEngine * e, const char * bundle) {
    char path[SH_PATH_MAX];

    snprintf(path, sizeof(path), "%s", bundle);
    pthread_mutex_lock(&e->tableLock);

    if (same_plugin(path, e->table.path)) {    // the same one from another folder keeps its programs. shHost notes §8
        snprintf(e->table.path, sizeof(e->table.path), "%s", path);
    } else {
        sh_table_clear(&e->table);
        snprintf(e->table.path, sizeof(e->table.path), "%s", path);

        for (int i = 0; i < SH_PROGRAMS; i++) {
            atomic_store(&e->whole[i], 0.0);
            e->cost[i] = 0.0;
        }

        atomic_store(&e->current, 0);
        atomic_store(&e->target, 0);
        refresh_used(e);
    }
    pthread_mutex_unlock(&e->tableLock);
    e->touched = false;

    if (!start_host(e, path)) {
        return false;
    }
    put_in(e, atomic_load(&e->current), &e->table.program[atomic_load(&e->current)].state);
    return true;
}

void sh_engine_prepare(tShEngine * e, double rate, uint32_t maxBlock, bool offline) {
    if ((rate == e->rate) && (maxBlock == e->maxBlock) && (offline == e->offline)) {
        return;
    }
    sh_log(&e->log, eShLogPrepared, (int)lround(rate), (int)maxBlock, 0.0);
    sh_lock(&e->lock);
    e->rate     = rate;
    e->maxBlock = maxBlock;
    e->offline  = offline;

    if (e->host != NULL) {
        sh_host_start(e->host, rate, maxBlock, offline);
    }
    sh_unlock(&e->lock);
}

void sh_engine_set_keep_edits(tShEngine * e, bool keep) {
    e->keepEdits = keep;
}

uint32_t sh_engine_latency(tShEngine * e) {
    return (e->host != NULL) ? sh_host_latency(e->host) : 0u;
}

// ---- The table --------------------------------------------------------------------------------------------------

void sh_engine_store(tShEngine * e, int program) {
    tShBlob      state = {NULL, 0u};
    double       start = sh_now();

    if (!take_state(e, &state)) {
        return;
    }
    pthread_mutex_lock(&e->tableLock);
    tShProgram * to    = &e->table.program[program];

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
    sh_log(&e->log, eShLogStored, program, (int)(state.len / 1024u), sh_now() - start);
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
    atomic_store(&e->askedAt, sh_now());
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

double sh_engine_whole_seconds(tShEngine * e, int program) {
    return atomic_load(&e->whole[program]);
}

const char * sh_engine_name(tShEngine * e, int program) {
    return e->table.program[program].name;
}

const char * sh_engine_plugin(tShEngine * e) {
    static char  name[128];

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

void sh_engine_warning(tShEngine * e, double settleSeconds, char * out, size_t len) {
    const tShKnown * known = (e->host != NULL) ? sh_known(e->table.path) : NULL;

    out[0] = '\0';

    if ((known != NULL) && (known->kind == eShKnownNo)) {
        snprintf(out, len, "Not compatible: %s.", known->why);
    } else if (e->refused >= 0) {
        snprintf(out, len, "It did not take the sound of program %d. It may not be compatible.", e->refused + 1);
    } else if ((known != NULL) && (known->kind == eShKnownSlow) && ((settleSeconds * 1000.0) < (known->amount - 0.5))) {
        snprintf(out, len, "This plug-in changes slowly: set Settle to %d ms or more.", known->amount);
    } else if (sh_grow_leaking(&e->grow) > 0.0) {
        snprintf(out, len, "Memory grew by %.0f MB over %d changes. This plug-in may be leaking.", sh_grow_leaking(&e->grow), SH_GROW_CHANGES * SH_GROW_RISES);
    } else if ((known != NULL) && (known->kind == eShKnownKeeps)) {
        snprintf(out, len, "This plug-in keeps about %d MB more at every change.", known->amount);
    }
}

static void window_shut(void * user) {    // by hand: service() does the rest, once the window has finished with it
    ((tShEngine *)user)->shut = true;
}

// ---- Its window -------------------------------------------------------------------------------------------------

static void window_closed(tShEngine * e) {
    if (e->host != NULL) {
        atomic_fetch_add(&gInside, 1);
        sh_host_close_window(e->host);
        atomic_fetch_sub(&gInside, 1);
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
    window_title(e, title, sizeof(title));
    atomic_fetch_add(&gInside, 1);
    bool opened = sh_host_open_window(e->host, title, window_shut, e);

    atomic_fetch_sub(&gInside, 1);

    if (!opened) {
        return false;
    }
    e->touched = true;
    sh_log(&e->log, eShLogWindow, 1, 0, 0.0);
    return true;
}

void sh_engine_edit(tShEngine * e, int program) {
    (void)sh_engine_ask(e, program);
    e->opens = true;
}

bool sh_engine_window_open(tShEngine * e) {
    sh_main_hold();
    bool open = (e->host != NULL) && sh_host_window_open(e->host);

    sh_main_release();
    return open;
}

// ---- Saved. notes §4 --------------------------------------------------------------------------------------------

uint8_t * sh_engine_save(tShEngine * e, size_t * len) {
    int       current = atomic_load(&e->current);
    tShBlob   live    = {NULL, 0u};
    double    start   = sh_now();
    bool      differs = (e->host != NULL) && (e->touched || !atomic_load(&e->used[current]));

    if (differs) {
        take_state(e, &live);
    }
    pthread_mutex_lock(&e->tableLock);

    if (e->host != NULL) {    // without it, what was loaded goes back as it came
        sh_blob_free(&e->table.live);
        e->table.live = live;
    }
    e->table.current = current;
    uint8_t * out     = sh_table_write(&e->table, len);

    pthread_mutex_unlock(&e->tableLock);
    sh_log(&e->log, eShLogSaved, 0, (int)(*len / 1024u), sh_now() - start);
    return out;
}

static void restored(void * user, int number) {
    tShEngine *     e     = (tShEngine *)user;

    (void)number;
    const tShBlob * state = (e->table.live.data != NULL) ? &e->table.live : &e->table.program[atomic_load(&e->current)].state;

    e->touched = false;

    if (e->table.path[0] == '\0') {
        set_host(e, NULL);
    } else if ((e->host != NULL) && e->same) {    // the host's undo: the plug-in is here already
        put_in(e, atomic_load(&e->current), state);
    } else if (start_host(e, e->table.path)) {
        put_in(e, atomic_load(&e->current), state);
    }
    e->touched = (e->host != NULL) && ((e->table.live.data != NULL) || sh_host_window_open(e->host));
    e->tell.programChanged(e->tell.user, atomic_load(&e->current));
}

bool sh_engine_restore(tShEngine * e, const uint8_t * data, size_t len) {
    char was[SH_PATH_MAX];

    snprintf(was, sizeof(was), "%s", e->table.path);
    pthread_mutex_lock(&e->tableLock);
    bool ok = sh_table_read(&e->table, data, len);

    e->same = strcmp(was, e->table.path) == 0;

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
    run_on_main(restored, e);
    return true;
}

tShLog * sh_engine_log(tShEngine * e) {
    return &e->log;
}

tShMonitor * sh_engine_monitor(tShEngine * e) {
    return &e->monitor;
}

tShHostNow sh_engine_host_now(tShEngine * e) {
    return (tShHostNow){
        e->rate, e->maxBlock, e->offline, (sh_now() - atomic_load(&e->lastBlock)) < IDLE_SECONDS
    };
}

// ---- Audio ------------------------------------------------------------------------------------------------------

void sh_engine_reset(tShEngine * e) {
    sh_switch_forget(&e->swap);

    if (sh_try_lock(&e->lock)) {
        if (e->host != NULL) {
            sh_host_silence(e->host);
        }
        sh_unlock(&e->lock);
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
        sh_monitor_wants(&e->monitor, sh_now());
        sh_log(&e->log, eShLogSwap, 0, (int)sh_switch_notes(&e->swap, eShNoteOff), 0.0);
    } else if (now == eShUp) {
        double whole = sh_now() - atomic_load(&e->askedAt);

        atomic_store(&e->whole[atomic_load(&e->current)], whole);
        sh_log(&e->log, eShLogUp, 0, (int)sh_switch_notes(&e->swap, eShNoteOn), whole);
    }
}

static bool main_held(double since) {
    double ticked = atomic_load(&gTicked);

    return (atomic_load(&gInside) == 0) && ((sh_now() - ((ticked > since) ? ticked : since)) > HELD_SECONDS);
}

// Off line there is no time to pass: wait for the switch itself, then the settling in real time. notes §9
static void wait_offline(tShEngine * e, const tShSettings * settings) {
    double start = sh_now();

    while (!atomic_load(&e->swap.done) && ((sh_now() - start) < OFFLINE_SECONDS)) {
        if (sh_on_main_thread()) {
            service(e);
        } else if (main_held(start)) {
            e->held = true;
            return;
        } else {
            sh_sleep(0.001);
        }
    }
    e->held = false;
    sh_sleep(settings->settleSeconds);
}

static uint32_t frames_to_return(const tShSettings * settings, const tShTime * time, double rate) {
    double unit = (settings->returns == eShReturnBar) ? ((time->timeSigNum * 4.0) / time->timeSigDen) : 1.0;

    if (!time->playing || ((settings->returns != eShReturnBeat) && (settings->returns != eShReturnBar))) {
        return 0u;
    }
    double from = (time->beat - time->barStart) / unit;
    double left = (ceil(from - 1e-6) - from) * unit;

    return (left > 0.0) ? (uint32_t)lround((left * 60.0 / time->tempo) * rate) : 0u;
}

void sh_engine_process(tShEngine * e, const tShSettings * settings, const tShTime * time, const tShEvent * events, uint32_t count,
                       float * left, float * right, uint32_t frames) {
    double       rate  = (e->rate > 0.0) ? e->rate : 48000.0;
    tShSwitchHow how   = {
        settings->fade || (settings->warmNote >= 0), (settings->warmNote >= 0) ? 0.0f : (float)settings->floorGain,
        (uint32_t)(settings->fadeSeconds * rate),    (uint32_t)(settings->riseSeconds * rate),                     e->offline ? 0u : (uint32_t)(settings->settleSeconds * rate),settings->warmNote,
        frames_to_return(settings,                   time,                                                         rate),                                 settings->returns == eShReturnNewNotes
    };

    if (e->held && atomic_load(&e->swap.done)) {
        e->held = false;
        sh_sleep(settings->settleSeconds);
    }
    double       start = sh_now();

    atomic_store(&e->lastBlock, start);
    atomic_store(&e->pause, settings->pause);
    int          was   = atomic_load(&e->swap.phase);

    sh_switch_begin(&e->swap, &how, events, count, frames);
    log_phase(e, was, atomic_load(&e->swap.phase));

    bool         ran   = false;

    if (sh_try_lock(&e->lock)) {
        ran = e->effect && (e->host == NULL);    // no effect: the sound goes by as it came

        if ((e->host != NULL) && (frames <= e->maxBlock)) {
            sh_host_process(e->host, time, e->swap.out, e->swap.outCount, left, right, left, right, frames);
            ran = true;
        }
        sh_unlock(&e->lock);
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

    tShMonitorBlock this = {
        (double)frames / rate, sh_now() - start, frames, !e->offline, time->playing, sh_switch_busy(&e->swap), time->tempo, atomic_load(&e->current)
    };

    if (sh_monitor_block(&e->monitor, &this)) {
        sh_log(&e->log, eShLogLate, 0, 0, this.took);
    }

    if (e->offline && (atomic_load(&e->swap.phase) == eShSwap)) {
        wait_offline(e, settings);
    }
}
