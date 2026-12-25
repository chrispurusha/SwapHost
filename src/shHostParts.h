/*
 * SwapHost - the host objects a VST3 plug-in may ask for, and one block of events and parameters.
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

#ifndef SH_HOST_PARTS_H
#define SH_HOST_PARTS_H

#include <algorithm>
#include <atomic>
#include <map>
#include <string>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

// In no other image's way: a hosted plug-in may have classes by these names
namespace
{

using namespace Steinberg;
using namespace Steinberg::Vst;

enum {
    kMaxEvents         = 4096,
    kMaxParamQueues    = 256,
    kMaxPointsPerQueue = 64
};

class Attributes final : public IAttributeList
{
public:
    std::map<std::string, int64>          ints;
    std::map<std::string, double>         floats;
    std::map<std::string, std::string>    bins;
    std::map<std::string, std::u16string> strs;
    std::atomic<int32>                    rc{1};

    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IAttributeList)
        QUERY_INTERFACE(iid, o, IAttributeList::iid, IAttributeList)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return (uint32)++ rc;}

    uint32 PLUGIN_API release(void) override {
        int32 c = --rc;

        if (c == 0) {
            delete this;
        }
        return (uint32)c;
    }
    tresult PLUGIN_API setInt(AttrID id, int64 v) override {ints[id] = v; return kResultOk;}

    tresult PLUGIN_API getInt(AttrID id, int64 &v) override {
        auto it = ints.find(id);

        if (it == ints.end()) {return kResultFalse;}
        v = it->second;
        return kResultOk;
    }
    tresult PLUGIN_API setFloat(AttrID id, double v) override {floats[id] = v; return kResultOk;}

    tresult PLUGIN_API getFloat(AttrID id, double &v) override {
        auto it = floats.find(id);

        if (it == floats.end()) {return kResultFalse;}
        v = it->second;
        return kResultOk;
    }
    tresult PLUGIN_API setString(AttrID id, const TChar * s) override {strs[id] = (const char16_t *)s; return kResultOk;}

    tresult PLUGIN_API getString(AttrID id, TChar * s, uint32 bytes) override {
        auto   it = strs.find(id);

        if (it == strs.end()) {return kResultFalse;}
        uint32 n  = std::min<uint32>((uint32)it->second.size(), bytes / 2 - 1);
        memcpy(s, it->second.data(), n * 2);
        s[n] = 0;
        return kResultOk;
    }
    tresult PLUGIN_API setBinary(AttrID id, const void * d, uint32 n) override {bins[id] = std::string((const char *)d, n); return kResultOk;}

    tresult PLUGIN_API getBinary(AttrID id, const void *&d, uint32 &n) override {
        auto it = bins.find(id);

        if (it == bins.end()) {return kResultFalse;}
        d = it->second.data();
        n = (uint32)it->second.size();
        return kResultOk;
    }
};

class Message final : public IMessage
{
public:
    std::string        id;
    Attributes *       attrs = new Attributes();
    std::atomic<int32> rc{1};

    ~Message() {attrs->release();}

    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IMessage)
        QUERY_INTERFACE(iid, o, IMessage::iid, IMessage)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return (uint32)++ rc;}

    uint32 PLUGIN_API release(void) override {
        int32 c = --rc;

        if (c == 0) {
            delete this;
        }
        return (uint32)c;
    }
    FIDString PLUGIN_API getMessageID(void) override {return id.c_str();}
    void PLUGIN_API setMessageID(FIDString s) override {id = (s != nullptr) ? s : "";}
    IAttributeList * PLUGIN_API getAttributes(void) override {return attrs;}
};

class HostApp : public IHostApplication
{
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IHostApplication)
        QUERY_INTERFACE(iid, o, IHostApplication::iid, IHostApplication)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}

    tresult PLUGIN_API getName(String128 name) override {
        const char * n = "SwapHost";

        for (int i = 0; ; i++) {
            name[i] = (char16)n[i];

            if (n[i] == 0) {
                break;
            }
        }

        return kResultOk;
    }

    tresult PLUGIN_API createInstance(TUID cid, TUID, void ** obj) override {
        if (memcmp(cid, IMessage::iid.toTUID(), sizeof(TUID)) == 0) {*obj = (IMessage *)new Message(); return kResultOk;}

        if (memcmp(cid, IAttributeList::iid.toTUID(), sizeof(TUID)) == 0) {*obj = (IAttributeList *)new Attributes(); return kResultOk;}
        *obj = nullptr;
        return kResultFalse;
    }
};

class MemStream : public IBStream
{
public:
    std::string buf;
    size_t      pos = 0;

    tresult PLUGIN_API queryInterface(const TUID iid, void ** o) override {
        QUERY_INTERFACE(iid, o, FUnknown::iid, IBStream)
        QUERY_INTERFACE(iid, o, IBStream::iid, IBStream)
        * o = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}

    tresult PLUGIN_API read(void * b, int32 n, int32 * got) override {
        size_t avail = buf.size() - pos, take = ((size_t)n < avail) ? (size_t)n : avail;

        memcpy(b, buf.data() + pos, take);
        pos += take;

        if (got != nullptr) {*got = (int32)take;}
        return kResultOk;
    }

    tresult PLUGIN_API write(void * b, int32 n, int32 * put) override {
        if (pos == buf.size()) {buf.append((const char *)b, (size_t)n);} else {buf.replace(pos, (size_t)n, (const char *)b, (size_t)n);}
        pos += (size_t)n;

        if (put != nullptr) {*put = n;}
        return kResultOk;
    }

    tresult PLUGIN_API seek(int64 p, int32 mode, int64 * r) override {
        int64 base = (mode == kIBSeekSet) ? 0 : ((mode == kIBSeekCur) ? (int64)pos : (int64)buf.size());

        pos = (size_t)std::min<int64>((int64)buf.size(), std::max<int64>(0, base + p));

        if (r != nullptr) {*r = (int64)pos;}
        return kResultOk;
    }

    tresult PLUGIN_API tell(int64 * p) override {
        if (p != nullptr) {*p = (int64)pos;}
        return kResultOk;
    }
};

// ---- one block's events and parameter changes, preallocated: the audio thread never allocates ----------

class EventList : public IEventList
{
public:
    Event events[kMaxEvents];
    int32 count = 0;

    tresult PLUGIN_API queryInterface(const TUID, void ** o) override {*o = nullptr; return kNoInterface;}
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}
    int32 PLUGIN_API getEventCount(void) override {return count;}

    tresult PLUGIN_API getEvent(int32 i, Event &e) override {
        if ((i < 0) || (i >= count)) {return kResultFalse;}
        e = events[i];
        return kResultOk;
    }

    tresult PLUGIN_API addEvent(Event &e) override {
        if (count >= kMaxEvents) {return kResultFalse;}
        events[count++] = e;
        return kResultOk;
    }
};

class ParamQueue : public IParamValueQueue
{
public:
    ParamID id    = 0;
    int32   count = 0;
    int32   offsets[kMaxPointsPerQueue];
    double  values[kMaxPointsPerQueue];

    tresult PLUGIN_API queryInterface(const TUID, void ** o) override {*o = nullptr; return kNoInterface;}
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}
    ParamID PLUGIN_API getParameterId(void) override {return id;}
    int32 PLUGIN_API getPointCount(void) override {return count;}

    tresult PLUGIN_API getPoint(int32 i, int32 &offset, ParamValue &v) override {
        if ((i < 0) || (i >= count)) {return kResultFalse;}
        offset = offsets[i];
        v      = values[i];
        return kResultOk;
    }

    tresult PLUGIN_API addPoint(int32 offset, ParamValue v, int32 &index) override {
        int32 at = count;

        while ((at > 0) && (offsets[at - 1] > offset)) {   // in order, whoever says it first
            at--;
        }

        if ((at > 0) && (offsets[at - 1] == offset)) {
            values[at - 1] = v;
            index          = at - 1;
            return kResultOk;
        }

        if (count >= kMaxPointsPerQueue) {return kResultFalse;}
        memmove(&offsets[at + 1], &offsets[at], sizeof(offsets[0]) * (size_t)(count - at));
        memmove(&values[at + 1], &values[at], sizeof(values[0]) * (size_t)(count - at));
        offsets[at] = offset;
        values[at]  = v;
        index       = at;
        count++;
        return kResultOk;
    }
};

class ParamChanges final : public IParameterChanges
{
public:
    ParamQueue queues[kMaxParamQueues];
    int32      count  = 0;
    ParamQueue spare;              // for a plug-in with more to say than there is room for: written, never read
    bool       output = false;

    tresult PLUGIN_API queryInterface(const TUID, void ** o) override {*o = nullptr; return kNoInterface;}
    uint32 PLUGIN_API addRef(void) override {return 1;}
    uint32 PLUGIN_API release(void) override {return 1;}
    int32 PLUGIN_API getParameterCount(void) override {return count;}
    IParamValueQueue * PLUGIN_API getParameterData(int32 i) override {return ((i >= 0) && (i < count)) ? &queues[i] : nullptr;}

    IParamValueQueue * PLUGIN_API addParameterData(const ParamID &id, int32 &index) override {
        for (int32 i = 0; i < count; i++) {
            if (queues[i].id == id) {index = i; return &queues[i];}
        }

        if (count >= kMaxParamQueues) {
            spare.count = 0;
            index       = kMaxParamQueues;
            return output ? &spare : nullptr;
        }
        queues[count].id    = id;
        queues[count].count = 0;
        index               = count;
        return &queues[count++];
    }
};

}

#endif
