#!/usr/bin/env python3
#
# SwapHost - an Ableton Live set's many copies of one instrument made into a few SwapHosts.
#
# Copyright (C) 2026 Chris Turner <chris_purusha@icloud.com>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Notes: Docs/code-notes/convertset.md - "# notes §k" refers there.
"""convertset.py <set.als> [--only NAME]... [--skip NAME]... [--quick NAME]... [--instant WORD]... [--no-instant] [--list] [--out <new set.als>] [--dry-run] [--no-prepare]

Writes a new set and a report beside it. The set it reads is never changed. A NAME is a plug-in, a track or a group, whole and as Live
shows it. --list says what could be merged and writes nothing. --quick: a plug-in that reads no samples, given a short fade and no wait.
Tracks with "kick" or "bass" in their name or their group's are left as they are, as they must sound at once: --instant adds a word to those two,
--no-instant forgets them, and one named with --only is merged all the same."""

import argparse
import copy
import gzip
import os
import re
import struct
import sys
import xml.etree.ElementTree as ET

PROGRAMS = 128
SELECT_ID = 10          # shPlugin.h's kSelect
NEVER = '-63072000'     # an envelope's value from before the clip
INSTRUMENT = ('SwapHost', '23c2889e99e247bdbc3cb7cf008e714e')
EFFECT = ('SwapHost FX', '83d6b3b9bdbe420fb09126320f3b5427')
PLUGIN_FOLDERS = ('/Library/Audio/Plug-Ins/VST3', os.path.expanduser('~/Library/Audio/Plug-Ins/VST3'))
LIGHT = {'OneShot', 'Big Kick'}                                              # a copy costs next to nothing: left alone unless asked for. notes §8
QUICK = {'Serum', 'Serum 2', 'Diva', 'Zebra2', 'ZebraHZ', 'Hive', 'Repro-1', 'Repro-5', 'TB-303', 'Modular V3', 'B-3 V2'}   # notes §8
FADE_TIME, SETTLE = (2, 500.0), (3, 2000.0)     # shPlugin.h's ids, and the most of each in ms
INSTANT = {'kick', 'bass'}      # in a track's name or its group's: left alone unless asked for. notes §8
TARGETS = ('AutomationTarget', 'ModulationTarget')

# What two tracks may differ in without sounding different. notes §2
COSMETIC = {'LomId', 'LomIdView', 'Pointee', 'IsExpanded', 'BreakoutIsExpanded', 'ParametersListWrapper', 'LastPresetRef', 'LockedScripts',
            'LastSelectedTimeableIndex', 'LastSelectedClipEnvelopeIndex', 'SourceContext', 'ViewData', 'WinPosX', 'WinPosY', 'IsFolded',
            'ShouldShowPresetName', 'UserName', 'Annotation', 'ParameterList', 'ViewStateSessionTrackWidth', 'OverwriteProtectionNumber',
            'IsContentSelectedInDocument', 'ParametersListWrapperLomId', 'DeviceLomId', 'DeviceViewLomId', 'IsOnLomId', 'PresetRef',
            'ControllerState', 'MidiControllerRange', 'MidiCCOnOffThresholds', 'LockEnvelope', 'UpperDisplayString', 'LowerDisplayString'}


def value(e, path, default=None):
    f = e.find(path) if e is not None else None
    return f.get('Value') if f is not None else default


def put(e, path, text):
    e.find(path).set('Value', text)


# ---- What a track holds -----------------------------------------------------------------------------------------------


def steps(e, path=''):
    """Each child with its place, told apart from others of its name by number"""
    seen = {}
    for c in e:
        n = seen.get(c.tag, 0)
        seen[c.tag] = n + 1
        yield c, f'{path}/{c.tag}[{n}]'


def leaves(e, path, plain, dials):
    """The settings: dials are those a clip's envelope can move, as (value, element). notes §2"""
    manual = e.find('Manual')
    target = e.find('AutomationTarget')
    for c, p in steps(e, path):
        if (c.tag in COSMETIC) or (c.tag in TARGETS):
            continue
        if (c is manual) and (target is not None):
            dials[path] = (c.get('Value'), e)
            continue
        if c.get('Value') is not None:
            plain[p] = c.get('Value')
        elif (len(c) == 0) and (c.text or '').strip():
            plain[p] = ''.join(c.text.split())
        leaves(c, p, plain, dials)


def ids_by_place(e, path=''):
    """Every automation target in the track: id to place, so a clip's envelopes can follow it to another track"""
    out = {}
    for c, p in steps(e, path):
        if c.tag in ('ClipSlotList', 'Events', 'ArrangerAutomation', 'FreezeSequencer'):
            continue
        if (c.tag in TARGETS) or re.match(r'ControllerTargets\.\d+$', c.tag):
            out[c.get('Id')] = p
        out.update(ids_by_place(c, p))
    return out


def plugin_info(d):
    return d.find('PluginDesc/Vst3PluginInfo') if d.tag == 'PluginDevice' else None


def uid_of(info):
    return tuple(int(info.find(f'Uid/Fields.{i}').get('Value')) & 0xFFFFFFFF for i in range(4))


def state_of(info):
    """As SwapHost keeps one: the processor's length, the processor's, the controller's"""
    p, c = (bytes.fromhex(''.join((info.findtext(f'Preset/Vst3Preset/{k}') or '').split())) for k in ('ProcessorState', 'ControllerState'))
    return struct.pack('<I', len(p)) + p + c


def is_effect_that_differs(states):
    return len({s[4:4 + struct.unpack('<I', s[:4])[0]] for s in states}) > 1


class Track:
    def __init__(self, span, text):
        self.span = span
        self.e = ET.fromstring(text[span[0]:span[1]])
        self.id = self.e.get('Id')
        self.name = value(self.e, 'Name/EffectiveName')
        self.chain = self.e.find('DeviceChain')
        self.mixer = self.chain.find('Mixer')
        self.devices = list(self.chain.find('DeviceChain/Devices'))
        self.slots = self.chain.findall('MainSequencer/ClipSlotList/ClipSlot')
        self.clips = {i: s.find('ClipSlot/Value/MidiClip') for i, s in enumerate(self.slots) if s.find('ClipSlot/Value/MidiClip') is not None}
        self.at = next((k for k, d in enumerate(self.devices) if (plugin_info(d) is not None) and (value(plugin_info(d), 'DeviceType') == '1')), None)
        self.plain, self.dials = {}, {}
        if self.at is None:
            return
        self.kinds = [('PluginDevice', uid_of(plugin_info(d))) if plugin_info(d) is not None else (d.tag,) for d in self.devices]
        plain = {}
        leaves(self.mixer, 'mixer', plain, self.dials)
        self.plain.update({p: v for p, v in plain.items() if 'EnabledByUser' not in p})
        for part in ('AudioOutputRouting', 'MidiInputRouting', 'MidiOutputRouting'):
            self.plain[part] = value(self.chain, f'{part}/Target')
        self.plain['delay'] = value(self.e, 'TrackDelay/Value')
        self.instrument = plugin_info(self.devices[self.at])
        self.plugin = value(self.instrument, 'Name')
        self.kind = (self.plugin, uid_of(self.instrument), value(self.e, 'TrackGroupId'))

    def lay_over(self, places):
        """Its devices, by their places in the merged chain. notes §7"""
        self.over = dict(zip(places, self.devices))
        self.own = {}                       # place in the merged chain -> (settings no clip can move, dials)
        for k, d in self.over.items():
            plain, dials = {}, {}
            leaves(d, f'device{k}', plain, dials)
            if d.tag == 'PluginDevice':     # its states are compared apart
                skip = 'PluginDesc' if d is self.devices[self.at] else 'ProcessorState'
                plain = {p: v for p, v in plain.items() if skip not in p}
                if value(plugin_info(d), 'DeviceType') != '1':      # an effect has no notes to bend
                    plain = {p: v for p, v in plain.items() if 'Mpe' not in p}
            self.own[k] = (plain, dials)

    def stays_out(self, heard, held):
        """Why this one cannot be taken in, or None. notes §3"""
        if value(self.e, 'Freeze') == 'true':
            return 'frozen'
        if value(self.mixer, 'Speaker/Manual') == 'false':
            return 'switched off'
        if self.chain.find('MainSequencer/ClipTimeable/ArrangerAutomation/Events/MidiClip') is not None:
            return 'has clips in the arrangement'
        if self.e.find('AutomationEnvelopes/Envelopes/AutomationEnvelope') is not None:
            return 'has automation in the arrangement'
        if not self.clips:
            return 'has no clips'
        if value(self.e, 'LinkedTrackGroupId', '-1') != '-1':
            return 'is linked with other tracks'
        if next(self.e.iter('KeyMidi'), None) is not None:
            return 'has controls mapped to a controller or key'
        if self.id in heard:
            return 'another track takes sound or notes from it, or sends to it'
        if any((x.get('Value') in held) and (x not in own) for own in [set(self.e.iterfind('.//MxDIdRef/LomId'))] for x in self.e.iter('LomId')):
            return 'a Max for Live device is mapped to one of its dials'
        if any(d.tag == 'PluginDevice' and plugin_info(d) is None for d in self.devices):
            return 'has a plug-in that is not a VST3'
        places = ids_by_place(self.e)
        for c in self.clips.values():
            for t in c.findall('Envelopes/Envelopes/ClipEnvelope/EnvelopeTarget/PointeeId'):
                place = places.get(t.get('Value'))
                if (place is None) or ('ParameterList' in place):
                    return "a clip's envelope moves a plug-in's own dial"
        return None


# ---- One chain that holds every track's. notes §7 ---------------------------------------------------------------------


def places_in(chain, kinds):
    """Where each of these comes in the chain, in order, or None"""
    out, k = [], 0
    for kind in kinds:
        while (k < len(chain)) and (chain[k] != kind):
            k += 1
        if k == len(chain):
            return None
        out.append(k)
        k += 1
    return out


def chain_of_both(a, b):
    """The shortest one both are in, their orders kept"""
    n, m = len(a), len(b)
    best = [[0] * (m + 1) for _ in range(n + 1)]
    for i in range(n - 1, -1, -1):
        for j in range(m - 1, -1, -1):
            best[i][j] = 1 + best[i + 1][j + 1] if a[i] == b[j] else max(best[i + 1][j], best[i][j + 1])
    out, i, j = [], 0, 0
    while (i < n) and (j < m):
        if a[i] == b[j]:
            out.append(a[i])
            i, j = i + 1, j + 1
        elif best[i + 1][j] >= best[i][j + 1]:
            out.append(a[i])
            i += 1
        else:
            out.append(b[j])
            j += 1
    return out + a[i:] + b[j:]


def differs(t, able):
    """A setting no clip can move, that t has another way from one of these; or None"""
    for o in able:
        for p in sorted(set(t.plain) | set(o.plain)):
            if t.plain.get(p) != o.plain.get(p):
                return p
        for k in set(t.own) & set(o.own):
            a, b = t.own[k][0], o.own[k][0]
            for p in sorted(set(a) | set(b)):
                if a.get(p) != b.get(p):
                    return f'{said_device(t.over[k])} {short(p)}'
    return None


def said_device(d):
    return value(plugin_info(d), 'Name') if plugin_info(d) is not None else d.tag


def short(place):
    return re.sub(r'\[\d+\]', '', place.split('/', 1)[1]).replace('/', ' ').strip()


# ---- Which clips go where. notes §4 -----------------------------------------------------------------------------------


class Block:
    """One track's clips in rows that follow each other"""

    def __init__(self, track, first):
        self.track, self.first, self.last = track, first, first


def blocks_of(track):
    out = []
    for row in range(len(track.slots)):
        if row in track.clips:
            if out and (out[-1].last == row - 1):
                out[-1].last = row
            else:
                out.append(Block(track, row))
        elif out and (out[-1].last == row - 1) and (value(track.slots[row], 'HasStop') == 'false'):   # it plays on here
            out[-1].last = row
    return out


class Lane:
    def __init__(self):
        self.blocks = []

    @property
    def sources(self):
        return list(dict.fromkeys(b.track for b in self.blocks))


def share_out(tracks):
    lanes = []
    for b in sorted((b for t in tracks for b in blocks_of(t)), key=lambda b: (b.first, int(b.track.id))):
        free = [lane for lane in lanes if lane.blocks[-1].last < b.first]
        same = [lane for lane in free if lane.blocks[-1].track is b.track]
        # the one idle longest has the most time to change ahead
        lane = same[0] if same else (min(free, key=lambda x: x.blocks[-1].last) if free else None)
        if lane is None:
            lane = Lane()
            lanes.append(lane)
        lane.blocks.append(b)
    # Spare tracks cost memory each, so there are never more than play at once
    return lanes


# ---- Written ----------------------------------------------------------------------------------------------------------


BUNDLES = []


def known():
    """src/shKnown.c's rows, by file name: (kind, amount, why). shKnown notes §2"""
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'shKnown.c')) as f:
        text = f.read()
    words = dict(re.findall(r'^#define (\w+) +"(.*)"$', text, re.M))
    rows = re.findall(r'^    \{"([^"]+)", +eShKnown(\w+), +(\d+), +(?:"([^"]*)"|(\w+)) *\},$', text, re.M)
    if not rows or (len(rows) != len(re.findall(r'^    \{"', text, re.M))):
        raise SystemExit('src/shKnown.c does not read as it should')
    return {name: (kind, int(settle), words[word] if word else why) for name, kind, settle, why, word in rows}


KNOWN = known()


def known_of(bundle):
    return KNOWN.get(os.path.basename(bundle)[:-5], ('', 0, ''))


def bundle_of(name, uid):
    """By the class id where the bundle states it, else by its name, with or without its maker's. notes §6"""
    if not BUNDLES:
        for folder in PLUGIN_FOLDERS:
            for at, folders, _ in os.walk(folder):
                BUNDLES.extend(os.path.join(at, f) for f in folders if f.endswith('.vst3'))
                folders[:] = [f for f in folders if not f.endswith('.vst3')]
    cid = ''.join(f'{w:08X}' for w in uid)
    def bare(text):
        return re.sub(r'[\W_]', '', text).lower()
    called = [b for b in BUNDLES if re.search(r'(^| )' + re.escape(name) + r'\.vst3$', os.path.basename(b))]
    called = called or [b for b in BUNDLES if bare(os.path.basename(b)[:-5]) == bare(name)]
    for b in called + BUNDLES:
        for info in ('Contents/Resources/moduleinfo.json', 'Contents/moduleinfo.json'):
            path = os.path.join(b, info)
            if os.path.exists(path):
                with open(path, encoding='utf-8', errors='replace') as f:
                    if cid in f.read().upper():
                        return b
    return min(called, key=len) if called else None


def with_dials(blob, dials):
    """What SynthLib puts before a plug-in's own state: (id, value from 0 to 1) for each"""
    return b'SLP2' + struct.pack('<I', len(dials)) + b''.join(struct.pack('<Id', i, v) for i, v in dials) + struct.pack('<I', len(blob)) + blob


def table(bundle, programs):
    """shTable notes §1"""
    def block(data):
        return struct.pack('<I', len(data)) + data
    out = b'SWH1' + struct.pack('<I', 0) + block(bundle.encode()) + block(b'') + struct.pack('<I', len(programs))
    for number, (name, state) in enumerate(programs):
        out += struct.pack('<I', number) + block(name.encode()[:47]) + block(state)
    return out


def read_back(blob):
    """What SwapHost will find in it: the plug-in's path, and each program's name and state"""
    if blob[:4] == b'SLP2':
        dials, = struct.unpack_from('<I', blob, 4)
        length, = struct.unpack_from('<I', blob, 8 + 12 * dials)
        blob = blob[12 + 12 * dials:]
        if len(blob) != length:
            raise ValueError('its length is wrong')
    if blob[:4] != b'SWH1':
        raise ValueError('it is not a table')
    at = 8

    def block():
        nonlocal at
        size, = struct.unpack_from('<I', blob, at)
        at += 4 + size
        if at > len(blob):
            raise ValueError('it is cut short')
        return blob[at - size:at]
    bundle, _ = block().decode(), block()
    count, = struct.unpack_from('<I', blob, at)
    at += 4
    programs = []
    for number in range(count):
        if struct.unpack_from('<I', blob, at)[0] != number:
            raise ValueError('its programs are out of order')
        at += 4
        programs.append((block().decode(errors='replace'), block()))
    if at != len(blob):
        raise ValueError('something is left over')
    return bundle, programs


def make_swaphost(device, which, blob):
    """The plug-in's element turned into SwapHost's, with Program Select its first parameter; its automation id"""
    info = plugin_info(device)
    name, uid = which
    words = struct.unpack('>4i', bytes.fromhex(uid))
    for u in info.iter('Uid'):
        for i, w in enumerate(words):
            put(u, f'Fields.{i}', str(w))
    put(info, 'Name', name)
    put(info, 'NumAudioInputs', '0' if which is INSTRUMENT else '1')
    put(info, 'NumAudioOutputs', '1')
    preset = info.find('Preset/Vst3Preset')
    text = blob.hex().upper()
    preset.find('ProcessorState').text = '\n' + '\n'.join(text[i:i + 80] for i in range(0, len(text), 80)) + '\n'
    preset.find('ControllerState').text = None
    source = device.find('SourceContext/Value')
    if source is not None:
        for c in list(source):
            source.remove(c)
    params = device.find('ParameterList')
    first = params.find('PluginFloatParameter')
    for p in list(params)[1:]:         # the rest were the old plug-in's
        put(p, 'ParameterName', '')
        put(p, 'ParameterId', '-1')
    for x in params.iter('LomId'):     # nothing may go on holding the old plug-in's dials
        x.set('Value', '0')
    put(first, 'ParameterName', 'Program Select')
    put(first, 'ParameterId', str(SELECT_ID))
    put(first, 'VisualIndex', '0')
    put(first, 'ParameterValue/Manual', '0')
    for part, last in (('LastUserRange', '127'), ('LastInternalRange', '1')):
        if first.find(part) is not None:
            put(first, part + '/First', '0')
            put(first, part + '/Last', last)
    return first.find('ParameterValue/AutomationTarget').get('Id')


def add_envelope(clip, target, text):
    """One value for the whole clip"""
    all_of = clip.find('Envelopes/Envelopes')
    if any(p.get('Value') == target for p in all_of.iter('PointeeId')):
        return False
    kind = 'BoolEvent' if text in ('true', 'false') else 'FloatEvent'
    number = 1 + max([int(e.get('Id')) for e in all_of] + [-1])
    all_of.append(ET.fromstring(
        f'<ClipEnvelope Id="{number}"><EnvelopeTarget><PointeeId Value="{target}" /></EnvelopeTarget><Automation><Events>'
        f'<{kind} Id="0" Time="{NEVER}" Value="{text}" /></Events><AutomationTransformViewState><IsTransformPending Value="false" />'
        '<TimeAndValueTransforms /></AutomationTransformViewState></Automation><LoopSlot><Value /></LoopSlot><ScrollerTimePreserver>'
        '<LeftTime Value="0" /><RightTime Value="0" /></ScrollerTimePreserver></ClipEnvelope>'))
    return True


def quiet_clip(like, name):
    """A bar of nothing, to change program ahead. notes §5"""
    c = copy.deepcopy(like)
    put(c, 'Name', name)
    for path, text in (('CurrentStart', '0'), ('CurrentEnd', '4'), ('Loop/LoopStart', '0'), ('Loop/LoopEnd', '4'), ('Loop/StartRelative', '0'),
                       ('Loop/OutMarker', '4'), ('Loop/LoopOn', 'true'), ('LaunchMode', '0'), ('Legato', 'false'),
                       ('FollowAction/FollowActionEnabled', 'false'), ('GrooveSettings/GrooveId', '-1')):
        if c.find(path) is not None:
            put(c, path, text)
    for path in ('Notes/KeyTracks', 'Envelopes/Envelopes', 'Notes/PerNoteEventStore/EventLists', 'Notes/NoteProbabilityGroups'):
        e = c.find(path)
        if e is not None:
            for x in list(e):
                e.remove(x)
    return c


def merged_ids(track, places):
    """ids_by_place(), each device by its place in the merged chain"""
    chain = track.find('DeviceChain')
    out = {i: p for i, p in ids_by_place(track).items() if not p.startswith('/DeviceChain[0]/DeviceChain[0]/Devices[0]/')}
    for k, d in zip(places, chain.find('DeviceChain/Devices')):
        out.update({i: f'device{k}{p}' for i, p in ids_by_place(d).items()})
    return out


class Converter:
    def __init__(self, text, prepare, quick):
        self.text, self.prepare, self.report, self.quick, self.care = text, prepare, [], quick, {}
        self.next_id = int(re.search(r'<NextPointeeId Value="(\d+)"', text).group(1))

    def say(self, line=''):
        self.report.append(line)

    def fresh(self, e):
        """A copy with automation ids of its own"""
        e = copy.deepcopy(e)
        for x in e.iter():
            if (x.tag in TARGETS) or (x.tag == 'Pointee'):
                x.set('Id', str(self.next_id))
                self.next_id += 1
        return e

    def blob(self, bundle, programs, instrument):
        data = table(bundle, programs)                  # the effects wait as long as the instrument does
        kind, settle, why = known_of(bundle)
        if (kind == 'Keeps') and (instrument in self.quick):
            data = with_dials(data, [(FADE_TIME[0], 5 / FADE_TIME[1]), (SETTLE[0], 10 / SETTLE[1])])
        if kind == 'Slow':
            data = with_dials(data, [(SETTLE[0], settle / SETTLE[1])])
            self.care[os.path.basename(bundle)[:-5]] = f'{why}, so each change waits {settle / 1000:g} s (Settle)'
        elif kind == 'Keeps':
            self.care[os.path.basename(bundle)[:-5]] = f'its memory grows by about {settle} MB at every change, so watch it in a long set' + (f'; {why}' if why else '')
        elif kind == 'Untried':
            self.care[os.path.basename(bundle)[:-5]] = f'not checked in SwapHost: {why}. Listen to it first'
        elif instrument in self.quick:
            data = with_dials(data, [(FADE_TIME[0], 5 / FADE_TIME[1]), (SETTLE[0], 10 / SETTLE[1])])
        if read_back(data) != (bundle, [(n.encode()[:47].decode(errors='replace'), state) for n, state in programs]):
            raise SystemExit(f'{bundle}: its programs do not read back as they were written')
        return data

    def lane_track(self, lane, base, number, of):
        """The lane's own track: base's, with SwapHosts and every clip"""
        sources = lane.sources
        e = copy.deepcopy(base.e)
        new = Track.__new__(Track)
        new.chain = e.find('DeviceChain')
        wanted = sorted({k for t in sources for k in t.over})
        holder = new.chain.find('DeviceChain/Devices')
        devices = dict(zip(base.over, list(holder)))
        first = {k: next(t for t in sources if k in t.over) for k in wanted}
        for d in list(holder):
            holder.remove(d)
        for n, k in enumerate(wanted):          # base's own, and those only others have; one only base has, if it plays elsewhere, goes
            if (k not in devices) or (base not in sources):
                devices[k] = self.fresh(first[k].over[k])
            devices[k].set('Id', str(n))
            holder.append(devices[k])
        slots = new.chain.findall('MainSequencer/ClipSlotList/ClipSlot')
        title = f'{base.plugin} Swap {number}' if of > 1 else f'{base.plugin} Swap'
        put(e, 'Name/EffectiveName', title)
        put(e, 'Name/UserName', title)
        self.say(f'### {title}')
        self.say()

        # the instrument, and each effect that is set differently from track to track
        selects = []                                    # (its parameter, source track -> program)
        at = next(k for k, d in base.over.items() if d is base.devices[base.at])
        for k in wanted:
            d = first[k].over[k]
            if plugin_info(d) is None:
                continue
            states = [state_of(plugin_info(t.over.get(k, d))) for t in sources]    # one without it is given the first's, and it off
            if (k != at) and not is_effect_that_differs(states):
                continue
            name = value(plugin_info(d), 'Name')
            programs, where = [], {}
            for t, s in zip(sources, states):
                same = next((i for i, (_, x) in enumerate(programs) if x == s), None)
                if same is None:
                    same = len(programs)
                    programs.append((t.name, s))
                where[t] = same
            if len(programs) > PROGRAMS:
                raise SystemExit(f'{title}: more than {PROGRAMS} sounds')
            bundle = bundle_of(name, uid_of(plugin_info(d)))
            selects.append((make_swaphost(devices[k], INSTRUMENT if k == at else EFFECT, self.blob(bundle, programs, name if k == at else base.plugin)), where, k == at))
            if k == at:
                for t in sources:
                    self.say(f'- Program {where[t] + 1}: {t.name}, {sum(1 for b in lane.blocks if b.track is t for r in range(b.first, b.last + 1) if r in t.clips)} clips')
            else:
                self.say(f'- {name}: {len(programs)} settings between these tracks, so it is in a SwapHost FX')

        # dials that differ: a value in every clip
        moved = []
        for k in wanted:
            own = {}
            leaves(devices[k], f'device{k}', {}, own)
            for place, (_, dial) in own.items():
                off = place == f'device{k}/On[0]'
                texts = {t: (t.own[k][1][place][0] if k in t.over else ('false' if off else None)) for t in sources}
                there = [x for x in texts.values() if x is not None]
                texts = {t: (x if x is not None else there[0]) for t, x in texts.items()}
                if len(set(texts.values())) > 1:
                    moved.append((dial.find('AutomationTarget').get('Id'), texts, f'{said_device(first[k].over[k])} {short(place)}'))
                    dial.find('Manual').set('Value', texts[sources[0]])
        for place, (_, dial) in base.dials.items():
            texts = {t: t.dials[place][0] for t in sources}
            dial_of(new.chain.find('Mixer'), place).find('Manual').set('Value', texts[sources[0]])
            if re.search(r'mixer/Sends', place):
                holder = re.match(r'(mixer/Sends\[0\]/TrackSendHolder\[\d+\])', place).group(1)
                used = {t: sends_used(t)[holder] for t in sources}
                if any(used.values()):
                    texts = {t: (texts[t] if used[t] else dial.find('MidiControllerRange/Min').get('Value')) for t in sources}
                    put_send_used(new.chain, holder)
            if len(set(texts.values())) > 1:
                moved.append((dial.find('AutomationTarget').get('Id'), texts, said(place)))
        if moved:
            self.say(f'- Set by each clip, as they differ from track to track: {", ".join(p for _, _, p in moved)}')

        here = {p: i for i, p in merged_ids(e, wanted).items()}
        playing = {}
        for b in lane.blocks:
            there = merged_ids(b.track.e, list(b.track.over))
            for row in range(b.first, b.last + 1):
                playing[row] = b
                holder = slots[row].find('ClipSlot/Value')
                for x in list(holder):
                    holder.remove(x)
                put(slots[row], 'HasStop', value(b.track.slots[row], 'HasStop'))
                if row not in b.track.clips:
                    continue
                clip = copy.deepcopy(b.track.clips[row])
                for p in clip.findall('Envelopes/Envelopes/ClipEnvelope/EnvelopeTarget/PointeeId'):
                    p.set('Value', here[there[p.get('Value')]])
                if value(clip, 'Name') == '':
                    put(clip, 'Name', b.track.name)
                for target, where, instrument in selects:
                    add_envelope(clip, target, repr(where[b.track] / 127.0))
                    if instrument:
                        put(clip, 'ProgramChange', str(where[b.track]))
                for target, texts, _ in moved:
                    add_envelope(clip, target, texts[b.track])
                holder.append(clip)

        prepared, cold = 0, []
        before = None
        for b in lane.blocks:
            start = (before.last + 1) if before is not None else 0
            rows = list(range(start, b.first))
            changes = any(w[b.track] != (w[before.track] if before is not None else 0) for _, w, _ in selects)
            if (before is not None) and (len(rows) > 1):
                rows = rows[1:]                          # the last sound may ring out there
            if changes and not (self.prepare and rows):
                cold.append(b.first)
            for row in rows if self.prepare and (len(sources) > 1) else ():
                clip = quiet_clip(b.track.clips[b.first], f'Next: {b.track.name}')
                for target, where, instrument in selects:
                    add_envelope(clip, target, repr(where[b.track] / 127.0))
                    if instrument:
                        put(clip, 'ProgramChange', str(where[b.track]))
                holder = slots[row].find('ClipSlot/Value')
                for x in list(holder):
                    holder.remove(x)
                holder.append(clip)
                prepared += 1
            before = b
        for row, s in enumerate(slots):
            if row not in playing:
                put(s, 'HasStop', 'true')
                if (s.find('ClipSlot/Value/MidiClip') is not None) and (row in base.clips) and not value(s.find('ClipSlot/Value/MidiClip'), 'Name').startswith('Next: '):
                    holder = s.find('ClipSlot/Value')
                    holder.remove(holder[0])
        if prepared:
            self.say(f'- {prepared} silent clips named "Next: ..." change it ahead of time, in scenes where it is idle')
        if cold:
            self.say(f'- **Changes as the scene starts, so its first half second or so is missing: scenes {", ".join(str(r + 1) for r in cold)}**')
        self.say()
        for c, _ in steps(e):
            c.tail = c.tail                             # its own layout stays
        out = ET.tostring(e, encoding='unicode')
        return out.rstrip()

    def run(self, only, skip, instant):
        text = self.text
        spans = [(m.start(1), text.index(f'\n\t\t\t</MidiTrack>', m.start()) + len('\n\t\t\t</MidiTrack>'))
                 for m in re.finditer(r'\n\t\t\t(<MidiTrack )', text)]
        heard = set(re.findall(r'Value="(?:Audio|Midi)(?:In|Out)/Track\.(\d+)', text))     # tracks others are routed from or to
        held = {x for x in re.findall(r'<MxDIdRef Id=.*?<LomId Value="(\d+)"', text, re.S) if x != '0'}     # dials a Max for Live device moves. notes §3
        named = {}
        for m in re.finditer(r'\n\t\t\t<GroupTrack Id="(\d+)"', text):
            at = text.index('<EffectiveName Value="', m.end()) + 22
            named[m.group(1)] = text[at:text.index('"', at)]
        groups, out = {}, []
        known, left_out = set(), []
        for span in spans:
            if '<Vst3PluginInfo' not in text[span[0]:span[1]]:
                continue
            t = Track(span, text)
            if (t.at is None) or t.plugin.startswith('SwapHost'):
                continue
            called = {t.plugin, t.name, named.get(t.kind[2])}
            known |= called
            word = next((w for w in sorted(instant) if any(w in n.lower() for n in (t.name, named.get(t.kind[2]) or ''))), None)
            if (called & skip) or (only and not (called & only)):
                left_out.append((t, 'left out, as asked'))
                continue
            if (word or (t.plugin in LIGHT)) and not (called & only):
                left_out.append((t, f'"{word}": it must sound at once' if word else 'costs next to nothing by itself'))
                continue
            groups.setdefault(t.kind, []).append(t)

        for name in sorted((only | skip) - known):
            raise SystemExit(f'no plug-in, track or group is called "{name}"')
        edits, left, before, after = [], [x for x in left_out if not only], 0, 0
        for kind, tracks in groups.items():
            if len(tracks) < 2:
                left += [(t, 'nothing alike in its group') for t in tracks]
                continue
            chain = []
            for t in tracks:
                chain = chain_of_both(chain, t.kinds)
            able = []
            for t in tracks:
                t.lay_over(places_in(chain, t.kinds))
                why = t.stays_out(heard, held)
                other = differs(t, able) if not why else None
                if other is not None:
                    why = f'differs in something no clip can set: {other}'
                if why:
                    left.append((t, why))
                else:
                    able.append(t)
            missing, cannot = set(), {}
            for k in {k for t in able for k in t.over}:
                having = [t for t in able if k in t.over]
                info = plugin_info(having[0].over[k])
                if (info is not None) and ((having[0].over[k] is having[0].devices[having[0].at]) or is_effect_that_differs([state_of(plugin_info(t.over[k])) for t in having])):
                    bundle = bundle_of(value(info, 'Name'), uid_of(info))
                    if bundle is None:
                        missing.add(value(info, 'Name'))
                    elif known_of(bundle)[0] == 'No':
                        cannot[value(info, 'Name')] = known_of(bundle)[2]
            if missing:
                left += [(t, f'no {" or ".join(sorted(missing))}.vst3 in the plug-in folders') for t in able]
                continue
            if cannot:
                left += [(t, 'not compatible: ' + '; '.join(f'{n}: {why}' for n, why in sorted(cannot.items()))) for t in able]
                continue
            lanes = share_out(able)
            if len(lanes) >= len(able):
                left += [(t, 'they all play at once: nothing to save') for t in able]
                continue
            group = named.get(kind[2])
            self.say(f'## {kind[0]}{f" in {group}" if group else ""}: {len(able)} tracks became {len(lanes)}')
            self.say()
            before, after = before + len(able), after + len(lanes)
            spare = list(able)
            for number, lane in enumerate(lanes, 1):
                base = next((t for t in lane.sources if t in spare), spare[0])
                spare.remove(base)
                edits.append((base.span, self.lane_track(lane, base, number, len(lanes))))
            for t in spare:
                edits.append(((t.span[0] - 4, t.span[1]), ''))    # with the line it began on
        if self.care:
            self.say('## Take care with')
            self.say()
            for name, what in sorted(self.care.items()):
                self.say(f'- {name}: {what}.')
            self.say()
        if left:
            self.say('## Left as they were')
            self.say()
            for t, why in left:
                self.say(f'- {t.name} ({t.plugin}): {why}')
            self.say()
        last = 0
        for (a, b), new in sorted(edits):
            out += [text[last:a], new]
            last = b
        out.append(text[last:])
        whole = re.sub(r'<NextPointeeId Value="\d+"', f'<NextPointeeId Value="{self.next_id}"', ''.join(out), count=1)
        return whole, before, after


def dial_of(mixer, place):
    e = mixer
    for tag, n in re.findall(r'/([^/\[]+)\[(\d+)\]', place):
        e = e.findall(tag)[int(n)]
    return e


def sends_used(track):
    holders = track.mixer.findall('Sends/TrackSendHolder')
    return {f'mixer/Sends[0]/TrackSendHolder[{i}]': value(h, 'EnabledByUser') == 'true' for i, h in enumerate(holders)}


def put_send_used(chain, holder):
    n = int(re.search(r'\[(\d+)\]$', holder).group(1))
    put(chain.findall('Mixer/Sends/TrackSendHolder')[n], 'EnabledByUser', 'true')


def said(place):
    m = re.match(r'mixer/Sends\[0\]/TrackSendHolder\[(\d+)\]', place)
    return f'send {chr(65 + int(m.group(1)))}' if m else short(place).lower()


def main():
    ap = argparse.ArgumentParser(usage=__doc__)
    ap.add_argument('set')
    for name in ('--only', '--skip', '--quick', '--instant'):
        ap.add_argument(name, action='append', default=[])
    ap.add_argument('--no-instant', action='store_true')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--out')
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--no-prepare', action='store_true')
    a = ap.parse_args()
    out = a.out or (os.path.splitext(a.set)[0] + ' SwapHost.als')
    if os.path.realpath(out) == os.path.realpath(a.set):
        raise SystemExit('the new set must not replace the old one')
    if os.path.exists(out) and not (a.dry_run or a.list):
        raise SystemExit(f'{out} is there already')
    with gzip.open(a.set, 'rb') as f:
        text = f.read().decode('utf-8')
    c = Converter(text, not a.no_prepare, QUICK | set(a.quick))
    new, before, after = c.run(set(a.only), set(a.skip), (set() if a.no_instant else INSTANT) | {w.lower() for w in a.instant})
    head = [f'# {os.path.basename(a.set)}, converted', '', f'{before} tracks became {after}. The set it was made from is unchanged.' if before else 'Nothing in it could be merged.', '']
    report = '\n'.join(head + c.report)
    print(report)
    if a.dry_run or a.list or (before == 0):
        return
    ET.fromstring(new)                 # it still reads as a whole
    with gzip.open(out, 'wb', compresslevel=5) as f:
        f.write(new.encode('utf-8'))
    with open(os.path.splitext(out)[0] + ' report.md', 'w') as f:
        f.write(report)
    print(f'wrote {out}')


if __name__ == '__main__':
    main()
