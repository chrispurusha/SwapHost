/*
 * SwapHost - the plug-in, as SynthLib's wrappers see it.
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
// Notes: Docs/code-notes/shPlugin.md - "// notes §k" refers there.

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "synthlibDefs.h"
#include "synthlibPanelUi.h"
#include "shPlugin.h"
#include "shPlatform.h"

#ifndef SH_VERSION_STRING
#define SH_VERSION_STRING    "0.0.0"
#endif
#ifndef SH_AU_VERSION
#define SH_AU_VERSION        (0)
#endif

#define NONE                 SYNTHLIB_MIDI_NONE
#define DEFAULT_TEMPO        (120.0)

static const uint8_t gInstrumentUid[16] = {0x23, 0xC2, 0x88, 0x9E, 0x99, 0xE2, 0x47, 0xBD, 0xBC, 0x3C, 0xB7, 0xCF, 0x00, 0x8E, 0x71, 0x4E};
static const uint8_t  gInstrumentControllerUid[16] = {0xA0, 0xD1, 0xF8, 0x30, 0x57, 0x0A, 0x40, 0xE1, 0x99, 0x25, 0x0F, 0x72, 0xAA, 0x2D, 0x14, 0xEB};
static const uint8_t  gEffectUid[16]               = {0x83, 0xD6, 0xB3, 0xB9, 0xBD, 0xBE, 0x42, 0x0F, 0xB0, 0x91, 0x26, 0x32, 0x0F, 0x3B, 0x54, 0x27};
static const uint8_t  gEffectControllerUid[16]     = {0x11, 0xD1, 0x2D, 0x40, 0x2F, 0x75, 0x49, 0xDD, 0xBF, 0xD6, 0xF1, 0x20, 0x18, 0x29, 0x26, 0x8D};

// The controllers are filled in at load
static tSynthLibParam gParams[kParamCount]         = {
    {kFade,      "Fade",                  "Fade",    eSynthLibUnitIndexed,              0.0,    1.0,            1.0,   1, NONE, SYNTHLIB_PARAM_LIST                                                  },
    {kFadeLevel, "Fade Level",            "Level",   eSynthLibUnitDecibels,     FADE_OFF_DB,    0.0,            0.0, 120, NONE,                                                                     0},
    {kFadeTime,  "Fade Time",             "Time",    eSynthLibUnitMilliseconds,         0.0,  500.0,   20.0 / 500.0, 100, NONE,                                                                     0},
    {kSettle,    "Settle",                "Settle",  eSynthLibUnitMilliseconds,         0.0, 2000.0, 150.0 / 2000.0, 200, NONE,                                                                     0},
    {kWarm,      "Warm-up",               "Warm-up", eSynthLibUnitIndexed,              0.0,    1.0,            0.0,   1, NONE, SYNTHLIB_PARAM_LIST                                                  },
    {kWarmNote,  "Warm-up Note",          "Note",    eSynthLibUnitGeneric,              0.0,  127.0,   60.0 / 127.0, 127, NONE,                                                                     0},
    {kPause,     "Pause While Switching", "Pause",   eSynthLibUnitIndexed,              0.0,    1.0,            0.0,   1, NONE, SYNTHLIB_PARAM_LIST                                                  },
    {kKeepEdits, "Keep Edits",            "Keep",    eSynthLibUnitIndexed,              0.0,    1.0,            1.0,   1, NONE, SYNTHLIB_PARAM_LIST                                                  },
    {kOutput,    "Output",                "Output",  eSynthLibUnitDecibels,           -24.0,   12.0,    24.0 / 36.0,  72, NONE,                                                                     0},
    {kProgram,   "Program",               "Program", eSynthLibUnitIndexed,              0.0,  127.0,            0.0, 127, NONE, SYNTHLIB_PARAM_LIST | SYNTHLIB_PARAM_PROGRAM | SYNTHLIB_PARAM_NO_SAVE},
    {kSelect,    "Program Select",        "Select",  eSynthLibUnitIndexed,              0.0,  127.0,            0.0, 127, NONE, SYNTHLIB_PARAM_LIST | SYNTHLIB_PARAM_NO_SAVE                         },
    {kReturn,    "Held Notes Return",     "Return",  eSynthLibUnitIndexed,              0.0,    3.0,            0.0,   3, NONE, SYNTHLIB_PARAM_LIST                                                  },
    {kDown,      "Fade Down Length",      "Down",    eSynthLibUnitIndexed,              0.0,    6.0,            0.0,   6, NONE, SYNTHLIB_PARAM_LIST                                                  },
    {kUp,        "Fade Up Length",        "Up",      eSynthLibUnitIndexed,              0.0,    6.0,            0.0,   6, NONE, SYNTHLIB_PARAM_LIST                                                  },
};

typedef struct {
    tShEngine *      engine;
    _Atomic double   value[kPanelCount];
    tShEvent         events[SH_EVENTS_MAX];
    uint32_t         count;
    int64_t          run;                // samples since it was made
    bool             moved[SH_CONTROLS]; // notes §2
    uint8_t *        saved;              // between the host asking how much and taking it
    size_t           savedLen;
#if defined (__linux__)
    _Atomic uint32_t latency;          // shPlatform notes §6
#endif
} tSwapHost;

tShEngine * sh_plugin_engine(void * inst) {
    return ((tSwapHost *)inst)->engine;
}

double sh_param_default(uint32_t id) {
    return gParams[id].defaultNormalized;
}

static double plain_of(uint32_t id, double normalized) {
    return gParams[id].plainMin + (normalized * (gParams[id].plainMax - gParams[id].plainMin));
}

static double plain(tSwapHost * t, uint32_t id) {
    return plain_of(id, atomic_load(&t->value[id]));
}

double sh_plugin_settle(void * inst) {
    return plain((tSwapHost *)inst, kSettle) * 0.001;
}

static double gain_of(double db) {
    return pow(10.0, db / 20.0);
}

// ---- One copy ---------------------------------------------------------------------------------------------------

#if defined (__linux__)

static void tell_host(void * user, int number) {
    (void)number;
    synthlib_plugin_latency_changed(user);
}

static void latency_changed(void * user) {    // the host asks for it at once, perhaps from a thread that must not wait
    tSwapHost * t   = (tSwapHost *)user;
    uint32_t    now = sh_engine_latency(t->engine);

    if (atomic_exchange(&t->latency, now) != now) {
        sh_aside(tell_host, user, 0);
    }
}
#else

static void latency_changed(void * user) {
    synthlib_plugin_latency_changed(user);
}
#endif

// Not told to the host: it would hand the program back as one to go to. shEngine notes §2
static void program_changed(void * user, int program) {
    atomic_store(&((tSwapHost *)user)->value[kProgram], program / 127.0);
    atomic_store(&((tSwapHost *)user)->value[kSelect], program / 127.0);
}

static void * sh_create(const tSynthLibPluginDesc * desc) {
    tSwapHost * t    = (tSwapHost *)calloc(1, sizeof(tSwapHost));

    if (t == NULL) {
        return NULL;
    }
    synthlib_panel_ui_prefs_init("SwapHost");
    tShTell     tell = {latency_changed, program_changed, t};

    t->engine = sh_engine_create(!desc->isInstrument, &tell);

    if (t->engine == NULL) {
        free(t);
        return NULL;
    }

    for (uint32_t id = 0; id < kPanelCount; id++) {
        atomic_store(&t->value[id], gParams[id].defaultNormalized);
    }

    return t;
}

static void sh_destroy(void * inst) {
    tSwapHost * t = (tSwapHost *)inst;

    sh_forget(inst);
    sh_engine_destroy(t->engine);
    free(t->saved);
    free(t);
}

typedef struct {
    tSwapHost *            of;
    const tSynthLibSetup * setup;
    const uint8_t *        data;
    size_t                 len;
} tAsked;

static void prepare_now(void * user, int number) {
    tAsked * asked = (tAsked *)user;

    (void)number;
    sh_engine_prepare(asked->of->engine, asked->setup->sampleRate, asked->setup->maxFrames, asked->setup->offline);
#if defined (__linux__)
    atomic_store(&asked->of->latency, sh_engine_latency(asked->of->engine));    // the host asks once this is done
#endif
}

static void sh_prepare(void * inst, const tSynthLibSetup * setup) {
    tAsked asked = {.of = (tSwapHost *)inst, .setup = setup};

    sh_at_once(prepare_now, &asked, 0);
}

static void sh_reset(void * inst) {
    sh_engine_reset(((tSwapHost *)inst)->engine);
}

static uint32_t sh_latency(void * inst) {
#if defined (__linux__)
    return atomic_load(&((tSwapHost *)inst)->latency);
#else
    return sh_engine_latency(((tSwapHost *)inst)->engine);
#endif
}

// ---- A block ----------------------------------------------------------------------------------------------------

static void hear(tSwapHost * t, tShEvent event) {
    if (t->count < SH_EVENTS_MAX) {
        t->events[t->count++] = event;
    }
}

static void sh_note_on(void * inst, uint8_t channel, uint8_t note, float velocity, uint32_t offset) {
    hear((tSwapHost *)inst, (tShEvent){(velocity > 0.0f) ? eShNoteOn : eShNoteOff, offset, channel, note, velocity});
}

static void sh_note_off(void * inst, uint8_t channel, uint8_t note, float velocity, uint32_t offset) {
    hear((tSwapHost *)inst, (tShEvent){eShNoteOff, offset, channel, note, velocity});
}

static void sh_pressure(void * inst, uint8_t channel, uint8_t note, float pressure, uint32_t offset) {
    hear((tSwapHost *)inst, (tShEvent){eShPressure, offset, channel, note, pressure});
}

// By the tempo of the block, so it follows a change of it
static double fade_seconds(tSwapHost * t, uint32_t id, const tShTime * time) {
    static const double kBeats[] = {0.0, 0.125, 0.25, 0.5, 1.0, 2.0};
    int                 length   = (int)lround(plain(t, id));

    if (length == 0) {
        return plain(t, kFadeTime) * 0.001;
    }
    return ((length < 6) ? kBeats[length] : ((time->timeSigNum * 4.0) / time->timeSigDen)) * 60.0 / time->tempo;
}

static void sh_process(void * inst, const float *const * in, uint32_t numIn, float ** out, uint32_t numOut, uint32_t frames,
                       const tSynthLibTransport * at) {
    tSwapHost * t        = (tSwapHost *)inst;
    bool        known    = (at != NULL) && at->valid;
    double      floorDb  = plain(t, kFadeLevel);

    if ((out == NULL) || (numOut < 2u)) {
        t->count = 0u;
        return;
    }
    tShSettings settings = {
        .fade          = plain(t,                                           kFade) >= 0.5,
        .floorGain     = (floorDb <= FADE_OFF_DB) ? 0.0 : gain_of(floorDb),
        .settleSeconds = plain(t,                                           kSettle) * 0.001,
        .warmNote      = (plain(t,                                          kWarm) >= 0.5) ? (int)lround(plain(t,kWarmNote)) : -1,
        .pause         = plain(t,                                           kPause) >= 0.5,
        .gain          = gain_of(plain(t,                                   kOutput)),
        .returns       = (int)lround(plain(t,                               kReturn)),
    };
    tShTime     time     = {
        .playing    = known && at->playing,
        .recording  = known && at->recording,
        .tempo      = (known && at->tempoValid && (at->tempo > 0.0)) ? at->tempo : DEFAULT_TEMPO,
        .beat       = (known && at->musicTimeValid) ? at->projectTimeMusic : 0.0,
        .barStart   = (known && at->barPositionValid) ? at->barPositionMusic : 0.0,
        .cycle      = known && at->cycleActive && at->cycleValid,
        .cycleStart = known ? at->cycleStartMusic : 0.0,
        .cycleEnd   = known ? at->cycleEndMusic : 0.0,
        .timeSigNum = (known && at->timeSigValid && (at->timeSigNumerator > 0)) ? at->timeSigNumerator : 4,
        .timeSigDen = (known && at->timeSigValid && (at->timeSigDenominator > 0)) ? at->timeSigDenominator : 4,
        .sample     = known ? at->projectTimeSamples : 0,
        .continuous = t->run,
    };

    settings.fadeSeconds = fade_seconds(t, kDown, &time);
    settings.riseSeconds = fade_seconds(t, kUp, &time);

    for (uint32_t c = 0; c < 2u; c++) {
        const float * from = ((in != NULL) && (numIn > 0u)) ? in[(c < numIn) ? c : 0u] : NULL;

        if (from == NULL) {
            memset(out[c], 0, frames * sizeof(float));
        } else if (from != out[c]) {
            memmove(out[c], from, frames * sizeof(float));
        }
    }

    sh_engine_process(t->engine, &settings, &time, t->events, t->count, out[0], out[1], frames);
    t->run              += frames;
    t->count             = 0u;
}

// ---- Parameters -------------------------------------------------------------------------------------------------

static double at_rest(uint32_t control) {   // notes §2
    switch (control) {
        case 7u:
            return 100.0 / 127.0;

        case 11u:
            return 1.0;

        case 8u:
        case 10u:
            return 64.0 / 127.0;

        case 129u:
            return 0.5;

        default:
            return 0.0;
    }
}

static void set_at(tSwapHost * t, uint32_t id, double normalized, uint32_t offset) {
    if ((id >= kControl) && (id < (kControl + SH_CONTROLS))) {
        uint32_t control = id - kControl;

        if (!t->moved[control] && (fabs(normalized - at_rest(control)) < 1e-4)) {   // a host saying where all of them stand
            return;
        }
        t->moved[control] = true;
        hear(t, (tShEvent){eShControl, offset, 0u, (uint8_t)(id - kControl), (float)normalized});
        return;
    }

    if (id >= kPanelCount) {
        return;
    }

    if ((id == kProgram) || (id == kSelect)) {     // its value follows once the program is in
        sh_monitor_asked(sh_engine_monitor(t->engine), (int)lround(normalized * 127.0), id == kSelect, sh_now());
        sh_engine_ask(t->engine, (int)lround(normalized * 127.0));
        return;
    }
    atomic_store(&t->value[id], fmin(fmax(normalized, 0.0), 1.0));

    if (id == kKeepEdits) {
        sh_engine_set_keep_edits(t->engine, normalized >= 0.5);
    }
}

static void sh_set_param(void * inst, uint32_t id, double normalized) {
    set_at((tSwapHost *)inst, id, normalized, 0u);
}

static void sh_param_points(void * inst, uint32_t id, const tSynthLibParamPoint * points, uint32_t count) {
    if ((id < kControl) && (count > 0u)) {
        points += count - 1u;      // the last says where it is
        count   = 1u;
    }

    for (uint32_t i = 0; i < count; i++) {
        set_at((tSwapHost *)inst, id, points[i].value, points[i].sampleOffset);
    }
}

static double sh_get_param(void * inst, uint32_t id) {
    return (id < kPanelCount) ? atomic_load(&((tSwapHost *)inst)->value[id]) : 0.0;
}

static const char * kKeyName[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};   // note 60 is C3, as Live counts

bool sh_dial_text(uint32_t id, double normalized, char * out, size_t len) {
    double at = plain_of(id, normalized);

    switch (id) {
        case kFadeLevel:

            if (at <= FADE_OFF_DB) {
                snprintf(out, len, "Silent");
                return true;
            }
            snprintf(out, len, "%.1f dB", at);
            return true;

        case kFadeTime:
        case kSettle:
            snprintf(out, len, "%.0f ms", at);
            return true;

        case kWarmNote:
            snprintf(out, len, "%s%d (%.0f)", kKeyName[(int)lround(at) % 12], ((int)lround(at) / 12) - 2, at);
            return true;

        case kOutput:
            snprintf(out, len, "%+.1f dB", (rint(at * 10.0) / 10.0) + 0.0);   // never -0.0
            return true;

        default:
            return false;
    }
}

static bool sh_param_text(const tSynthLibPluginDesc * desc, void * inst, uint32_t id, double normalized, char * out, size_t len) {
    (void)desc;

    if ((id == kProgram) || (id == kSelect)) {
        int          program = (int)lround(normalized * 127.0);
        const char * name    = (inst != NULL) ? sh_engine_name(sh_plugin_engine(inst), program) : "";

        snprintf(out, len, (name[0] != '\0') ? "%d %s" : "%d", program + 1, name);
        return true;
    }
    return (id < kPanelCount) && (sh_panel_value_name(id, normalized, out, len) || sh_dial_text(id, normalized, out, len));
}

// ---- Saved. shEngine notes §4 -----------------------------------------------------------------------------------

static void save_now(void * user, int number) {
    tSwapHost * t = (tSwapHost *)user;

    (void)number;
    free(t->saved);
    t->saved = sh_engine_save(t->engine, &t->savedLen);
}

static size_t sh_get_state(void * inst, void * out, size_t len) {
    tSwapHost * t = (tSwapHost *)inst;

    if (out == NULL) {    // the size, then the same bytes: a plug-in's own state may be another length each time
        sh_at_once(save_now, t, 0);
        return t->savedLen;
    }
    size_t      n = (len < t->savedLen) ? len : t->savedLen;

    if (t->saved == NULL) {
        return 0u;
    }
    memcpy(out, t->saved, n);
    free(t->saved);
    t->saved = NULL;
    return n;
}

static void restore_now(void * user, int number) {
    tAsked * asked = (tAsked *)user;

    (void)number;
    (void)sh_engine_restore(asked->of->engine, asked->data, asked->len);
}

static void sh_set_state(void * inst, const void * data, size_t len) {
    tAsked asked = {.of = (tSwapHost *)inst, .data = (const uint8_t *)data, .len = len};

    sh_at_once(restore_now, &asked, 0);
}

static uint32_t sh_state_params(const tSynthLibPluginDesc * desc, const void * data, size_t len, tSynthLibParamValue * out, uint32_t capacity) {
    int program = 0;

    (void)desc;

    if ((capacity == 0u) || !sh_table_read_current((const uint8_t *)data, len, &program)) {
        return 0u;
    }
    out[0] = (tSynthLibParamValue){
        kProgram, program / 127.0
    };

    if (capacity < 2u) {
        return 1u;
    }
    out[1] = (tSynthLibParamValue){
        kSelect, program / 127.0
    };
    return 2u;
}

// ---- The plug-ins -----------------------------------------------------------------------------------------------

static const tSynthLibBus gInputs[1]  = {{"In", 2, false, true}};
static const tSynthLibBus gOutputs[1] = {{"Out", 2, false, true}};

#define CALLBACKS                              \
   {                                           \
       .create         = sh_create,            \
       .destroy        = sh_destroy,           \
       .prepare        = sh_prepare,           \
       .reset          = sh_reset,             \
       .latencySamples = sh_latency,           \
       .process        = sh_process,           \
       .noteOn         = sh_note_on,           \
       .noteOff        = sh_note_off,          \
       .polyPressure   = sh_pressure,          \
       .setParam       = sh_set_param,         \
       .getParam       = sh_get_param,         \
       .paramPoints    = sh_param_points,      \
       .paramText      = sh_param_text,        \
       .getState       = sh_get_state,         \
       .setState       = sh_set_state,         \
       .stateParams    = sh_state_params,      \
       .createView     = sh_panel_create_view, \
   }

#define SHARED                                           \
   .vendor             = "Chris Purusha",                \
   .url                = "",                             \
   .email              = "",                             \
   .version            = SH_VERSION_STRING,              \
   .outputs            = gOutputs,                       \
   .numOutputs         = 1,                              \
   .wantsMidiIn        = true,                           \
   .wantsTransport     = true,                           \
   .auManufacturer     = 'CPur',                         \
   .auVersion          = SH_AU_VERSION,                  \
   .auBundleId         = "com.chrispurusha.swaphost.au", \
   .params             = gParams,                        \
   .numParams          = kParamCount,                    \
   .editorDefaultWidth = CANVAS_W,                       \
   .editorMinWidth     = CANVAS_W * 0.75,                \
   .editorMaxWidth     = CANVAS_W * 2.0,                 \
   .editorAspect       = CANVAS_W / CANVAS_H,            \
   .cb                 = CALLBACKS

static const tSynthLibPluginDesc gVariants[2] = {
    {
        .name              = "SwapHost",
        .isInstrument      = true,
        .vst3SubCategory   = "Instrument|Synth",
        .vst3ProcessorUid  = gInstrumentUid,
        .vst3ControllerUid = gInstrumentControllerUid,
        .auType            = 'aumu',
        .auSubType         = 'SwHi',
        SHARED
    },
    {
        .name              = "SwapHost FX",
        .isInstrument      = false,
        .vst3SubCategory   = "Fx",
        .inputs            = gInputs,
        .numInputs         = 1,
        .vst3ProcessorUid  = gEffectUid,
        .vst3ControllerUid = gEffectControllerUid,
        .auType            = 'aumf',
        .auSubType         = 'SwHe',
        SHARED
    },
};

static const tSynthLibPluginSet  gSet = {.variants = gVariants, .count = 2};

static const tSynthLibPluginSet * plugin_variants(void) {
    static char titles[SH_CONTROLS][16];

    for (uint32_t c = 0; c < SH_CONTROLS; c++) {
        if (c < 128u) {
            snprintf(titles[c], sizeof(titles[c]), "CC %u", c);
        } else {
            snprintf(titles[c], sizeof(titles[c]), "%s", (c == 128u) ? "Pressure" : "Bend");
        }
        gParams[kPanelCount + c] = (tSynthLibParam){
            kControl + c, titles[c], titles[c], eSynthLibUnitGeneric, 0.0, 1.0, at_rest(c), 0, (int16_t)c,
            SYNTHLIB_PARAM_HIDDEN | SYNTHLIB_PARAM_NO_SAVE
        };
    }

    return &gSet;
}

SYNTHLIB_PLUGIN_REGISTER(plugin_variants, "swaphost")
