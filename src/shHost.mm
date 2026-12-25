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

#import <Cocoa/Cocoa.h>
#include <dlfcn.h>
#include <os/lock.h>
#include <vector>

#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include "shHost.h"
#include "shHostParts.h"

#define RING    (4096u)

namespace
{

HostApp gHostApp;

// Parameters moved on one thread for another; the audio side never waits
class Ring
{
public:
    void put(ParamID id, double value, bool wait) {
        if (wait) {
            os_unfair_lock_lock(&lock);
        } else if (!os_unfair_lock_trylock(&lock)) {
            return;
        }
        uint32_t w = head.load();

        if ((w - tail.load()) < RING) {
            ids[w % RING]    = id;
            values[w % RING] = value;
            head.store(w + 1u);
        }
        os_unfair_lock_unlock(&lock);
    }

    bool take(ParamID * id, double * value) {
        uint32_t r = tail.load();

        if (r == head.load()) {
            return false;
        }
        *id        = ids[r % RING];
        *value     = values[r % RING];
        tail.store(r + 1u);
        return true;
    }

private:
    os_unfair_lock        lock = OS_UNFAIR_LOCK_INIT;
    std::atomic<uint32_t> head{0}, tail{0};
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
    NSWindow *__weak window   = nil;
    bool             resizing = false;

    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IPlugFrame)
        QUERY_INTERFACE(iid, o, IPlugFrame::iid, IPlugFrame)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}

    void fit(int width, int height) {   // the top left corner stays
        NSWindow * w = window;
        NSRect     was = w.frame, now = [w frameRectForContentRect:NSMakeRect(0, 0, width, height)];

        now.origin = NSMakePoint(NSMinX(was), NSMaxY(was) - now.size.height);
        [w setFrame:now display:YES];
    }

    tresult PLUGIN_API resizeView(IPlugView * view, ViewRect * to) override {
        if ((view == nullptr) || (to == nullptr) || (window == nil) || resizing) {
            return kInvalidArgument;
        }
        resizing = true;
        fit(to->getWidth(), to->getHeight());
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
    NSPanel *                    panel      = nil;
    id                           onSize = nil, onClose = nil;
};

// ---- Bundles: told when their last plug-in has gone, their code kept (notes §5) ----------------------------------

typedef struct {
    void *           handle;
    IPluginFactory * factory;
    unsigned         uses;
} tBundle;

static std::map<std::string, tBundle> gBundle;

static IPluginFactory * take_bundle(const std::string &bundle) {
    tBundle          &b   = gBundle[bundle];

    if (b.uses > 0) {
        b.uses++;
        return b.factory;
    }
    NSString *       path = @(bundle.c_str());

    if (b.handle == nullptr) {
        NSString * binary = [[NSBundle bundleWithPath:path] executablePath];

        b.handle = (binary != nil) ? dlopen(binary.UTF8String, RTLD_NOW | RTLD_LOCAL) : nullptr;
    }

    if (b.handle == nullptr) {
        return nullptr;
    }
    bool             (*entry)(CFBundleRef) = (bool (*)(CFBundleRef))dlsym(b.handle, "bundleEntry");
    IPluginFactory * (*get)(void) = (IPluginFactory * (*)(void))dlsym(b.handle, "GetPluginFactory");

    if (entry != nullptr) {
        entry(CFBundleCreate(nullptr, (__bridge CFURLRef)[NSURL fileURLWithPath:path isDirectory:YES]));
    }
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
    bool    (*leave)(void) = (bool (*)(void))dlsym(b.handle, "bundleExit");

    if (leave != nullptr) {
        leave();
    }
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
    NSFileManager * files = [NSFileManager defaultManager];
    NSString *      want  = @(bundle);

    snprintf(out, len, "%s", bundle);

    if ([files fileExistsAtPath:want]) {
        return true;
    }

    for (NSString * folder in @[[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Audio/Plug-Ins/VST3"], @"/Library/Audio/Plug-Ins/VST3"]) {
        NSDirectoryEnumerator * all = [files enumeratorAtPath:folder];

        for (NSString * at in all) {
            if (![at.pathExtension.lowercaseString isEqualToString:@"vst3"]) {
                continue;
            }
            [all skipDescendants];

            if ([at.lastPathComponent isEqualToString:want.lastPathComponent]) {
                snprintf(out, len, "%s", [folder stringByAppendingPathComponent:at].fileSystemRepresentation);
                return true;
            }
        }
    }

    return false;
}

// ---- Made and taken down ----------------------------------------------------------------------------------------

tShHost * sh_host_create(const char * bundle, bool effect, char * error, size_t errorLen) {
    IPluginFactory * factory = take_bundle(bundle);

    if (factory == nullptr) {
        snprintf(error, errorLen, "%s", [[NSFileManager defaultManager] fileExistsAtPath:@(bundle)] ? "It could not be loaded." : "It is not installed.");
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
    IComponent * c = h->component;

    std::vector<SpeakerArrangement> in ((size_t)c->getBusCount(kAudio, kInput)), out((size_t)c->getBusCount(kAudio, kOutput));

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
    h->processor->setBusArrangements(in.data(), (int32) in.size(), out.data(), (int32)out.size());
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

    e.sampleOffset = (int32) in->offset;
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
    [[NSNotificationCenter defaultCenter] removeObserver:h->onSize];
    [[NSNotificationCenter defaultCenter] removeObserver:h->onClose];
    h->onSize  = h->onClose = nil;
    h->watched = false;
    [h->panel orderOut:nil];
    h->view->setFrame(nullptr);
    h->view->removed();
    h->view->release();
    h->view    = nullptr;
    [h->panel close];
    h->panel   = nil;
}

void sh_host_title(tShHost * h, const char * title) {
    if (h->panel != nil) {
        h->panel.title = @(title);
    }
}

bool sh_host_open_window(tShHost * h, const char * title, void (*closed)(void * user), void * user) {
    if (h->view != nullptr) {
        [h->panel makeKeyAndOrderFront:nil];
        return true;
    }
    IPlugView *       view  = (h->controller != nullptr) ? h->controller->createView(ViewType::kEditor) : nullptr;

    if (view == nullptr) {
        return false;
    }

    if (view->isPlatformTypeSupported(kPlatformTypeNSView) != kResultTrue) {
        view->release();
        return false;
    }
    ViewRect          size(0, 0, 0, 0);

    if ((view->getSize(&size) != kResultTrue) || (size.getWidth() <= 0) || (size.getHeight() <= 0)) {
        size = ViewRect(0, 0, 640, 400);   // it says once it is attached
    }
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                              | ((view->canResize() == kResultTrue) ? NSWindowStyleMaskResizable : 0);
    NSPanel *         panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, size.getWidth(), size.getHeight()) styleMask:style
                               backing:NSBackingStoreBuffered defer:NO];

    panel.releasedWhenClosed = NO;
    panel.floatingPanel      = YES;
    panel.hidesOnDeactivate  = YES;
    panel.title              = @(title);
    panel.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary;
    h->frame.window          = panel;
    view->setFrame(&h->frame);

    if (view->attached((__bridge void *)panel.contentView, kPlatformTypeNSView) != kResultTrue) {
        view->setFrame(nullptr);
        view->release();
        [panel close];
        return false;
    }
    h->view                  = view;
    h->panel                 = panel;

    if ((view->getSize(&size) == kResultTrue) && (size.getWidth() > 0) && (size.getHeight() > 0)) {
        h->frame.resizing = true;
        h->frame.fit(size.getWidth(), size.getHeight());
        h->frame.resizing = false;
    }
    h->onSize                = [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowDidResizeNotification object:panel queue:nil
                                usingBlock:^(NSNotification *) {
                                    if (!h->frame.resizing && (h->view != nullptr)) {
                                        NSSize now = h->panel.contentView.frame.size;
                                        ViewRect r(0, 0, (int32)now.width, (int32)now.height);

                                        h->frame.resizing = true;

                                        if ((h->view->checkSizeConstraint(&r) == kResultTrue) && ((r.getWidth() != (int32)now.width) || (r.getHeight() != (int32)now.height))) {
                                            h->frame.fit(r.getWidth(), r.getHeight());
                                        }
                                        h->view->onSize(&r);
                                        h->frame.resizing = false;
                                    }
                                }];
    h->onClose               = [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowWillCloseNotification object:panel queue:nil
                                usingBlock:^(NSNotification *) {
                                    closed(user);
                                }];
    h->watched               = true;
    [panel center];
    [panel makeKeyAndOrderFront:nil];
    return true;
}
