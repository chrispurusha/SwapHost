/*
 * SwapHost - the VST3 plug-in it hosts.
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
// Notes: Docs/code-notes/shHost.md - "// notes §k" refers there.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include "shHost.h"
#include "shHostParts.h"
#include "shLock.h"
#include "shPlatform.h"

#define RING         (4096u)

#if defined (_WIN32)
#define VIEW_TYPE    kPlatformTypeHWND
#elif defined (__linux__)
#define VIEW_TYPE    kPlatformTypeX11EmbedWindowID
#else
#define VIEW_TYPE    kPlatformTypeNSView
#endif

namespace
{

#if defined (__linux__)
// notes §10: a plug-in there has its files and timers from its host
class RunLoop : public Linux::IRunLoop
{
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, Linux::IRunLoop)
        QUERY_INTERFACE(iid, o, Linux::IRunLoop::iid, Linux::IRunLoop)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}

    tresult PLUGIN_API registerEventHandler(Linux::IEventHandler * handler, Linux::FileDescriptor fd) override {
        return ((handler != nullptr) && (fd >= 0) && sh_watch(fd, 0.0, heard, handler)) ? kResultTrue : kInvalidArgument;
    }
    tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler * handler) override {return sh_unwatch(heard, handler) ? kResultTrue : kInvalidArgument;}

    tresult PLUGIN_API registerTimer(Linux::ITimerHandler * handler, Linux::TimerInterval milliseconds) override {
        return ((handler != nullptr) && (milliseconds > 0) && sh_watch(-1, (double)milliseconds * 0.001, due, handler)) ? kResultTrue : kInvalidArgument;
    }
    tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler * handler) override {return sh_unwatch(due, handler) ? kResultTrue : kInvalidArgument;}

private:
    static void heard(void * handler, int fd) {((Linux::IEventHandler *)handler)->onFDIsSet(fd);}
    static void due(void * handler, int) {((Linux::ITimerHandler *)handler)->onTimer();}
};

RunLoop        gRunLoop;

class LoopingHostApp : public HostApp
{
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        return (HostApp::queryInterface(iid, o) == kResultOk) ? kResultOk : gRunLoop.queryInterface(iid, o);
    }
};

LoopingHostApp gHostApp;
#else
HostApp        gHostApp;
#endif

// Parameters moved on one thread for another; the audio side never waits
class Ring
{
public:
    void put(ParamID id, double value, bool wait) {
        if (wait) {
            sh_lock(&lock);
        } else if (!sh_try_lock(&lock)) {
            return;
        }
        uint32_t w = head.load();

        if ((w - tail.load()) < RING) {
            ids[w % RING]    = id;
            values[w % RING] = value;
            head.store(w + 1u);
        }
        sh_unlock(&lock);
    }

    bool take(ParamID * id, double * value) {
        uint32_t r = tail.load(), from = keep.load();

        if ((int32_t)(from - r) > 0) {
            r = from;
        }

        if (r == head.load()) {
            tail.store(r);
            return false;
        }
        *id    = ids[r % RING];
        *value = values[r % RING];
        tail.store(r + 1u);
        return true;
    }

    void forget(void) {   // notes §9: what is in it now is not wanted; the audio side steps over it
        sh_lock(&lock);
        keep.store(head.load());
        sh_unlock(&lock);
    }

private:
    tShLock               lock = SH_LOCK_INIT;
    std::atomic<uint32_t> head{0}, tail{0}, keep{0};
    ParamID               ids[RING];
    double                values[RING];
};

class Handler : public IComponentHandler, public IComponentHandler2
{
public:
    Ring              moved;
    std::atomic<bool> latency{false};

    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IComponentHandler)
        QUERY_INTERFACE(iid, o, IComponentHandler::iid, IComponentHandler)
        QUERY_INTERFACE(iid, o, IComponentHandler2::iid, IComponentHandler2)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}
    tresult PLUGIN_API setDirty(TBool) override {return kResultOk;}
    tresult PLUGIN_API requestOpenEditor(FIDString) override {return kResultFalse;}
    tresult PLUGIN_API startGroupEdit(void) override {return kResultOk;}
    tresult PLUGIN_API finishGroupEdit(void) override {return kResultOk;}
    tresult PLUGIN_API beginEdit(ParamID) override {return kResultOk;}
    tresult PLUGIN_API endEdit(ParamID) override {return kResultOk;}
    tresult PLUGIN_API performEdit(ParamID id, ParamValue value) override {moved.put(id, value, true); return kResultOk;}

    tresult PLUGIN_API restartComponent(int32 flags) override {
        if ((flags & kLatencyChanged) != 0) {latency = true;}
        return kResultOk;
    }
};

class Frame : public IPlugFrame
{
public:
    tShWindow * window   = nullptr;
    bool        resizing = false;

    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IPlugFrame)
        QUERY_INTERFACE(iid, o, IPlugFrame::iid, IPlugFrame)
#if defined (__linux__)
        return gRunLoop.queryInterface(iid, o);
#else
        *o = nullptr;
        return kNoInterface;
#endif
    }
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}

    tresult PLUGIN_API resizeView(IPlugView * view, ViewRect * to) override {
        if ((view == nullptr) || (to == nullptr) || (window == nullptr) || resizing) {
            return kInvalidArgument;
        }
        resizing = true;
        sh_window_fit(window, to->getWidth(), to->getHeight());
        view->onSize(to);
        resizing = false;
        return kResultTrue;
    }
};

struct Bus {
    std::vector<std::vector<float> > store;
    std::vector<float *>             ptr;
};

}

struct tShHost {
    std::string                  bundle, name, vendor;
    IComponent *                 component  = nullptr;
    IEditController *            controller = nullptr;
    bool                         separate   = false;
    IAudioProcessor *            processor  = nullptr;
    IConnectionPoint *           cpComp = nullptr, * cpCtrl = nullptr;
    Handler                      handler;
    Ring                         said;           // from the audio thread, for the window
    bool                         active     = false;
    uint32_t                     maxBlock   = 0;
    std::vector<Bus>             ins, outs;
    std::vector<AudioBusBuffers> inBus, outBus;
    ProcessData                  data       = {};
    ProcessContext               ctx        = {};
    EventList                    events, played;
    ParamChanges                 params, report;
    ParamID                      control[16][SH_CONTROLS];
    std::atomic<bool>            silence{false};
    std::atomic<bool>            watched{false};
    IPlugView *                  view       = nullptr;
    Frame                        frame;
    void                         (*closed)(void * user) = nullptr;
    void *                       user       = nullptr;
};

// ---- Bundles: told when their last plug-in has gone, their code kept (notes §5) ----------------------------------

typedef struct {
    void *           handle;
    IPluginFactory * factory;
    unsigned         uses;
} tBundle;

static std::map<std::string, tBundle> gBundle;

static IPluginFactory * take_bundle(const std::string &bundle) {
    tBundle          &b = gBundle[bundle];

    if (b.uses > 0) {
        b.uses++;
        return b.factory;
    }

    if (b.handle == nullptr) {
        b.handle = sh_image_load(bundle.c_str());
    }

    if ((b.handle == nullptr) || !sh_image_enter(b.handle, bundle.c_str())) {
        return nullptr;
    }
    IPluginFactory * (PLUGIN_API *get)(void) = (IPluginFactory * (PLUGIN_API *)(void))sh_image_symbol(b.handle, "GetPluginFactory");

    b.factory = (get != nullptr) ? get() : nullptr;
    b.uses    = (b.factory != nullptr) ? 1 : 0;
    return b.factory;
}

static void let_go_of_bundle(const std::string &bundle) {
    tBundle &b = gBundle[bundle];

    if ((b.uses == 0) || (--b.uses > 0)) {
        return;
    }
    b.factory->release();
    b.factory = nullptr;
    sh_image_leave(b.handle);
}

// The first class of the kind wanted, or else the first there is
static bool choose_class(IPluginFactory * factory, bool effect, TUID cid, tShHost * h) {
    IPluginFactory2 * two   = nullptr;
    bool              found = false;

    factory->queryInterface(IPluginFactory2::iid, (void **)&two);

    for (int32 i = 0; i < factory->countClasses(); i++) {
        PClassInfo2 info  = {};
        PClassInfo  plain = {};

        if ((factory->getClassInfo(i, &plain) != kResultTrue) || (strcmp(plain.category, kVstAudioEffectClass) != 0)) {
            continue;
        }
        bool        known = (two != nullptr) && (two->getClassInfo2(i, &info) == kResultTrue);
        bool        kind  = known && ((strstr(info.subCategories, "Instrument") == nullptr) == effect);

        if (!found || kind) {
            memcpy(cid, plain.cid, sizeof(TUID));
            h->name   = plain.name;
            h->vendor = known ? info.vendor : "";
            found     = true;
        }

        if (kind) {
            break;
        }
    }

    if (two != nullptr) {
        two->release();
    }

    if (h->vendor.empty()) {
        PFactoryInfo info = {};

        if (factory->getFactoryInfo(&info) == kResultTrue) {
            h->vendor = info.vendor;
        }
    }
    return found;
}

bool sh_host_find(const char * bundle, char * out, size_t len) {
    const char * name = strrchr(bundle, '/');

    snprintf(out, len, "%s", bundle);
    return sh_file_exists(bundle) || sh_find_plugin((name != nullptr) ? name + 1 : bundle, out, len);
}

// ---- Made and taken down ----------------------------------------------------------------------------------------

tShHost * sh_host_create(const char * bundle, bool effect, char * error, size_t errorLen) {
    IPluginFactory * factory = take_bundle(bundle);

    if (factory == nullptr) {
        snprintf(error, errorLen, "%s", sh_file_exists(bundle) ? "It could not be loaded." : "It is not installed.");
        return nullptr;
    }
    tShHost *        h       = new tShHost();
    TUID             cid, controllerId;

    h->bundle = bundle;

    if (  !choose_class(factory, effect, cid, h) || (factory->createInstance(cid, IComponent::iid, (void **)&h->component) != kResultTrue)
       || (h->component == nullptr)) {
        snprintf(error, errorLen, "It holds no plug-in that can be made.");
        delete h;
        let_go_of_bundle(bundle);
        return nullptr;
    }
    h->component->initialize(&gHostApp);

    if (h->component->queryInterface(IEditController::iid, (void **)&h->controller) != kResultTrue) {
        h->controller = nullptr;
    }

    if (  (h->controller == nullptr) && (h->component->getControllerClassId(controllerId) == kResultTrue)
       && (factory->createInstance(controllerId, IEditController::iid, (void **)&h->controller) == kResultTrue) && (h->controller != nullptr)) {
        h->separate = true;
        h->controller->initialize(&gHostApp);
    }

    if (h->controller != nullptr) {
        h->controller->setComponentHandler(&h->handler);
    }

    if (h->separate) {
        h->component->queryInterface(IConnectionPoint::iid, (void **)&h->cpComp);
        h->controller->queryInterface(IConnectionPoint::iid, (void **)&h->cpCtrl);

        if ((h->cpComp != nullptr) && (h->cpCtrl != nullptr)) {
            h->cpComp->connect(h->cpCtrl);
            h->cpCtrl->connect(h->cpComp);
        }
    }

    if (h->controller != nullptr) {    // some controllers do nothing before they are told how a new one stands
        MemStream s;

        if ((h->component->getState(&s) == kResultTrue) && !s.buf.empty()) {
            s.pos = 0;
            h->controller->setComponentState(&s);
        }
    }

    if ((h->component->queryInterface(IAudioProcessor::iid, (void **)&h->processor) != kResultTrue) || (h->processor == nullptr)) {
        snprintf(error, errorLen, "It has no audio of its own.");
        sh_host_destroy(h);
        return nullptr;
    }
    return h;
}

void sh_host_stop(tShHost * h) {
    if (h->active) {
        h->processor->setProcessing(false);
        h->component->setActive(false);
        h->active = false;
    }
}

void sh_host_destroy(tShHost * h) {
    if (h == nullptr) {
        return;
    }
    sh_host_close_window(h);

    if (h->processor != nullptr) {
        sh_host_stop(h);
    }

    if ((h->cpComp != nullptr) && (h->cpCtrl != nullptr)) {
        h->cpComp->disconnect(h->cpCtrl);
        h->cpCtrl->disconnect(h->cpComp);
    }

    for (IConnectionPoint * point : {h->cpComp, h->cpCtrl}) {
        if (point != nullptr) {
            point->release();
        }
    }

    if (h->processor != nullptr) {
        h->processor->release();
    }

    if (h->controller != nullptr) {
        h->controller->setComponentHandler(nullptr);

        if (h->separate) {
            h->controller->terminate();
        }
        h->controller->release();
    }
    h->component->terminate();
    h->component->release();
    std::string bundle = h->bundle;

    delete h;
    let_go_of_bundle(bundle);
}

static void find_controls(tShHost * h) {
    IMidiMapping * mapping = nullptr;

    if (h->controller != nullptr) {
        h->controller->queryInterface(IMidiMapping::iid, (void **)&mapping);
    }

    for (int16 channel = 0; channel < 16; channel++) {
        for (int c = 0; c < SH_CONTROLS; c++) {
            ParamID to = kNoParamId;

            if ((mapping == nullptr) || (mapping->getMidiControllerAssignment(0, channel, (CtrlNumber)c, to) != kResultTrue)) {
                to = kNoParamId;
            }
            h->control[channel][c] = to;
        }
    }

    if (mapping != nullptr) {
        mapping->release();
    }
}

static void make_buses(tShHost * h, BusDirection dir, std::vector<Bus> &buses, std::vector<AudioBusBuffers> &buffers) {
    int32 n = h->component->getBusCount(kAudio, dir);

    buses.assign((size_t)n, Bus());
    buffers.assign((size_t)n, AudioBusBuffers());

    for (int32 b = 0; b < n; b++) {
        BusInfo info = {};
        Bus     &bus = buses[(size_t)b];

        h->component->getBusInfo(kAudio, dir, b, info);
        h->component->activateBus(kAudio, dir, b, true);
        bus.store.assign((size_t)info.channelCount, std::vector<float>(h->maxBlock, 0.0f));

        for (auto &channel : bus.store) {
            bus.ptr.push_back(channel.data());
        }

        buffers[(size_t)b].numChannels      = info.channelCount;
        buffers[(size_t)b].channelBuffers32 = bus.ptr.data();
    }
}

bool sh_host_start(tShHost * h, double rate, uint32_t maxBlock, bool offline) {
    IComponent *                    c = h->component;

    std::vector<SpeakerArrangement> in((size_t)c->getBusCount(kAudio, kInput)), out((size_t)c->getBusCount(kAudio, kOutput));

    sh_host_stop(h);

    for (size_t b = 0; b < in.size(); b++) {
        h->processor->getBusArrangement(kInput, (int32)b, in[b]);
    }

    for (size_t b = 0; b < out.size(); b++) {
        h->processor->getBusArrangement(kOutput, (int32)b, out[b]);
    }

    if (!in.empty()) {
        in[0] = SpeakerArr::kStereo;
    }

    if (!out.empty()) {
        out[0] = SpeakerArr::kStereo;
    }
    h->processor->setBusArrangements(in.data(), (int32)in.size(), out.data(), (int32)out.size());
    h->maxBlock                    = maxBlock;
    make_buses(h, kInput, h->ins, h->inBus);
    make_buses(h, kOutput, h->outs, h->outBus);

    for (int32 b = 0; b < c->getBusCount(kEvent, kInput); b++) {
        c->activateBus(kEvent, kInput, b, true);
    }

    find_controls(h);

    ProcessSetup setup = {offline ? kOffline : kRealtime, kSample32, (int32)maxBlock, rate};

    if (h->processor->setupProcessing(setup) == kResultFalse) {
        return false;
    }
    c->setActive(true);
    h->processor->setProcessing(true);
    h->active                      = true;
    h->ctx.sampleRate              = rate;
    h->report.output               = true;
    h->data.processMode            = setup.processMode;
    h->data.symbolicSampleSize     = kSample32;
    h->data.numInputs              = (int32)h->inBus.size();
    h->data.inputs                 = h->inBus.empty() ? nullptr : h->inBus.data();
    h->data.numOutputs             = (int32)h->outBus.size();
    h->data.outputs                = h->outBus.empty() ? nullptr : h->outBus.data();
    h->data.inputEvents            = &h->events;
    h->data.outputEvents           = &h->played;
    h->data.inputParameterChanges  = &h->params;
    h->data.outputParameterChanges = &h->report;
    h->data.processContext         = &h->ctx;
    return true;
}

const char * sh_host_name(const tShHost * h) {
    return h->name.c_str();
}

uint32_t sh_host_latency(tShHost * h) {
    return h->processor->getLatencySamples();
}

bool sh_host_take_latency_change(tShHost * h) {
    return h->handler.latency.exchange(false);
}

// ---- Its state: the component's length, the component's, the controller's. notes §2 -----------------------------

uint8_t * sh_host_get_state(tShHost * h, size_t * len) {
    MemStream component, controller;

    *len   = 0u;

    if (h->component->getState(&component) != kResultTrue) {
        return nullptr;
    }

    if ((h->controller != nullptr) && h->separate) {
        h->controller->getState(&controller);
    }
    uint32_t  first = (uint32_t)component.buf.size();
    uint8_t * all   = (uint8_t *)malloc(4u + component.buf.size() + controller.buf.size());

    if (all == nullptr) {
        return nullptr;
    }
    all[0] = (uint8_t)first;
    all[1] = (uint8_t)(first >> 8);
    all[2] = (uint8_t)(first >> 16);
    all[3] = (uint8_t)(first >> 24);
    memcpy(all + 4, component.buf.data(), component.buf.size());
    memcpy(all + 4 + component.buf.size(), controller.buf.data(), controller.buf.size());
    *len   = 4u + component.buf.size() + controller.buf.size();
    return all;
}

bool sh_host_set_state(tShHost * h, const uint8_t * data, size_t len) {
    size_t    first = (len >= 4u) ? ((size_t)data[0] | ((size_t)data[1] << 8) | ((size_t)data[2] << 16) | ((size_t)data[3] << 24)) : 0u;

    if ((len < 4u) || (first > (len - 4u))) {
        return false;
    }
    MemStream component, controller;

    component.buf.assign((const char *)data + 4, first);
    controller.buf.assign((const char *)data + 4 + first, len - 4u - first);

    if ((h->controller != nullptr) && (h->vendor.find("Roland") != std::string::npos)) {   // notes §2
        h->controller->setComponentState(&component);
        component.pos = 0;
    }
    h->handler.moved.forget();   // notes §9
    bool      took  = h->component->setState(&component) == kResultTrue;

    if (h->controller != nullptr) {
        component.pos = 0;
        h->controller->setComponentState(&component);

        if (h->separate && !controller.buf.empty()) {
            h->controller->setState(&controller);
        }
    }
    return took;
}

// ---- A block ----------------------------------------------------------------------------------------------------

static void move(tShHost * h, ParamID id, int32 offset, double value) {
    int32              at    = 0;
    IParamValueQueue * queue = h->params.addParameterData(id, at);

    if (queue != nullptr) {
        queue->addPoint(offset, value, at);
    }
}

static void give_event(tShHost * h, const tShEvent * in) {
    Event e = {};

    e.sampleOffset = (int32)in->offset;
    e.flags        = Event::kIsLive;

    switch (in->kind) {
        case eShNoteOn:
            e.type                  = Event::kNoteOnEvent;
            e.noteOn.channel        = in->channel;
            e.noteOn.pitch          = in->key;
            e.noteOn.velocity       = in->value;
            e.noteOn.noteId         = -1;
            break;

        case eShNoteOff:
            e.type                  = Event::kNoteOffEvent;
            e.noteOff.channel       = in->channel;
            e.noteOff.pitch         = in->key;
            e.noteOff.velocity      = in->value;
            e.noteOff.noteId        = -1;
            break;

        case eShPressure:
            e.type                  = Event::kPolyPressureEvent;
            e.polyPressure.channel  = in->channel;
            e.polyPressure.pitch    = in->key;
            e.polyPressure.pressure = in->value;
            e.polyPressure.noteId   = -1;
            break;

        case eShControl:

            if ((in->key < SH_CONTROLS) && (h->control[in->channel & 15][in->key] != kNoParamId)) {
                move(h, h->control[in->channel & 15][in->key], e.sampleOffset, in->value);
            }
            return;
    }
    h->events.addEvent(e);
}

void sh_host_silence(tShHost * h) {
    h->silence = true;
}

void sh_host_process(tShHost * h, const tShTime * t, const tShEvent * events, uint32_t count, const float * inL, const float * inR,
                     float * outL, float * outR, uint32_t frames) {
    ParamID id;
    double  value;

    h->events.count             = 0;
    h->params.count             = 0;
    h->report.count             = 0;
    h->played.count             = 0;

    if (h->silence.exchange(false)) {
        for (int k = 0; k < 128; k++) {
            tShEvent off = {eShNoteOff, 0u, 0u, (uint8_t)k, 0.0f};

            give_event(h, &off);
        }
    }

    for (int i = 0; (i < 64) && h->handler.moved.take(&id, &value); i++) {
        move(h, id, 0, value);
    }

    for (uint32_t i = 0; i < count; i++) {
        give_event(h, &events[i]);
    }

    h->ctx.state                = ProcessContext::kTempoValid | ProcessContext::kTimeSigValid | ProcessContext::kProjectTimeMusicValid
                                  | ProcessContext::kBarPositionValid | ProcessContext::kContTimeValid
                                  | (t->cycle ? (ProcessContext::kCycleValid | ProcessContext::kCycleActive) : 0)
                                  | (t->playing ? ProcessContext::kPlaying : 0) | (t->recording ? ProcessContext::kRecording : 0);
    h->ctx.tempo                = t->tempo;
    h->ctx.timeSigNumerator     = t->timeSigNum;
    h->ctx.timeSigDenominator   = t->timeSigDen;
    h->ctx.projectTimeMusic     = t->beat;
    h->ctx.barPositionMusic     = t->barStart;
    h->ctx.cycleStartMusic      = t->cycleStart;
    h->ctx.cycleEndMusic        = t->cycleEnd;
    h->ctx.projectTimeSamples   = t->sample;
    h->ctx.continousTimeSamples = t->continuous;

    for (size_t b = 0; b < h->ins.size(); b++) {
        for (size_t c = 0; c < h->ins[b].ptr.size(); c++) {
            const float * from = (b == 0u) ? ((c == 0u) ? inL : inR) : nullptr;

            if (from != nullptr) {
                memcpy(h->ins[b].ptr[c], from, frames * sizeof(float));
            } else {
                memset(h->ins[b].ptr[c], 0, frames * sizeof(float));
            }
        }
    }

    h->data.numSamples          = (int32)frames;
    h->processor->process(h->data);

    if (h->watched) {
        for (int32 i = 0; i < h->report.count; i++) {
            const ParamQueue &q = h->report.queues[i];

            if (q.count > 0) {
                h->said.put(q.id, q.values[q.count - 1], false);
            }
        }
    }

    if (h->outs.empty() || h->outs[0].ptr.empty()) {
        memset(outL, 0, frames * sizeof(float));
        memset(outR, 0, frames * sizeof(float));
        return;
    }
    memcpy(outL, h->outs[0].ptr[0], frames * sizeof(float));
    memcpy(outR, h->outs[0].ptr[(h->outs[0].ptr.size() > 1u) ? 1u : 0u], frames * sizeof(float));
}

void sh_host_tick(tShHost * h) {
    ParamID id;
    double  value;

    while (h->said.take(&id, &value)) {
        if (h->controller != nullptr) {
            h->controller->setParamNormalized(id, value);
        }
    }
}

// ---- Its window. notes §3 ---------------------------------------------------------------------------------------

bool sh_host_window_open(const tShHost * h) {
    return h->view != nullptr;
}

void sh_host_close_window(tShHost * h) {
    if (h->view == nullptr) {
        return;
    }
    tShWindow * window = h->frame.window;

    h->watched      = false;
    sh_window_hide(window);
    h->view->setFrame(nullptr);
    h->view->removed();
    h->view->release();
    h->view         = nullptr;
    h->frame.window = nullptr;
    sh_window_destroy(window);
}

void sh_host_title(tShHost * h, const char * title) {
    if (h->frame.window != nullptr) {
        sh_window_title(h->frame.window, title);
    }
}

static void window_resized(void * user, int width, int height) {
    tShHost * h = (tShHost *)user;

    if (h->frame.resizing || (h->view == nullptr)) {
        return;
    }
    ViewRect  r(0, 0, width, height);

    h->frame.resizing = true;

    if ((h->view->checkSizeConstraint(&r) == kResultTrue) && ((r.getWidth() != width) || (r.getHeight() != height))) {
        sh_window_fit(h->frame.window, r.getWidth(), r.getHeight());
    }
    h->view->onSize(&r);
    h->frame.resizing = false;
}

static void window_closed(void * user) {
    tShHost * h = (tShHost *)user;

    if (h->view != nullptr) {
        h->closed(h->user);
    }
}

static void tell_scale(IPlugView * view, float scale) {
    IPlugViewContentScaleSupport * support = nullptr;

    if ((scale > 0.0f) && (view->queryInterface(IPlugViewContentScaleSupport::iid, (void **)&support) == kResultTrue) && (support != nullptr)) {
        support->setContentScaleFactor(scale);
        support->release();
    }
}

static void window_scaled(void * user, float scale) {
    tShHost * h = (tShHost *)user;

    if (h->view != nullptr) {
        tell_scale(h->view, scale);
    }
}

bool sh_host_open_window(tShHost * h, const char * title, void (*closed)(void * user), void * user) {
    if (h->view != nullptr) {
        sh_window_show(h->frame.window, false);
        return true;
    }
    IPlugView *   view   = (h->controller != nullptr) ? h->controller->createView(ViewType::kEditor) : nullptr;

    if (view == nullptr) {
        return false;
    }

    if (view->isPlatformTypeSupported(VIEW_TYPE) != kResultTrue) {
        view->release();
        return false;
    }
    tShWindowTell tell   = {window_resized, window_closed, window_scaled, h};
    tShWindow *   window = sh_window_create(640, 400, view->canResize() == kResultTrue, title, &tell);

    if (window == nullptr) {
        view->release();
        return false;
    }
    tell_scale(view, sh_window_scale(window));    // before its size is asked
    ViewRect      size(0, 0, 0, 0);

    if ((view->getSize(&size) == kResultTrue) && (size.getWidth() > 0) && (size.getHeight() > 0)) {   // or it says once it is attached
        sh_window_fit(window, size.getWidth(), size.getHeight());
    }
    h->frame.window = window;
    view->setFrame(&h->frame);

    if (view->attached(sh_window_parent(window), VIEW_TYPE) != kResultTrue) {
        view->setFrame(nullptr);
        view->release();
        h->frame.window = nullptr;
        sh_window_destroy(window);
        return false;
    }
    h->closed       = closed;
    h->user         = user;
    h->view         = view;

    if ((view->getSize(&size) == kResultTrue) && (size.getWidth() > 0) && (size.getHeight() > 0)) {
        h->frame.resizing = true;
        sh_window_fit(window, size.getWidth(), size.getHeight());
        h->frame.resizing = false;
    }
    h->watched      = true;
    sh_window_show(window, true);
    return true;
}
