# convertset.py

Makes a Live set's many copies of one instrument into a few SwapHosts. It writes a new set and a report beside it; the set it reads is opened for reading only,
and an existing file is never written over. `--list` says what could be merged. `--only` and `--skip` take plug-ins, tracks or groups by name.

## 1. Lanes

Tracks with the same instrument in the same group are taken together. As many tracks ("lanes") are made as the most of them that have a clip in one scene, and each
track's run of scenes goes whole to one lane, so what played together still does.

## 2. What may differ

- An instrument's state: a program each.
- An effect plug-in's state: that effect goes into a SwapHost FX with a program for each different setting. One set alike everywhere stays as it is.
- A dial of Live's own devices, the volume, the pan, a send, a device's On: a value in every clip's envelope.
- Anything else no clip can move (routing, track delay): the track is left out and the report says why. Names, colours and folding do not count, nor does an
  effect's MPE setting, as it is given no notes.

## 3. What is left alone

Frozen or switched off tracks, clips or automation in the arrangement, controls mapped to a controller or key, tracks others are routed from, plug-ins that are not
VST3, and clips whose envelopes move a plug-in's own dial. The same for a dial that a Max for Live device is mapped to (Live's Envelope MIDI, an LFO): the set names it by
its `LomId`. Program Select takes the place of the old plug-in's first dial, so until 2026-12-25 such a device went on to sweep through the programs.

## 4. Changing ahead of time

A lane that is idle in the scenes before a program is needed is given a silent clip there, "Next: <track>", which changes it early. The first idle scene after a
sound has none, so its tail rings out. Played in the set's order hardly any change is then heard. Played in another order, a change comes as the scene starts:
about 0.04 s for a synth, 0.2 s for a small sampler, 0.55 s for Session Percussionist, held notes coming back in step after it.

## 5. The program in a clip

Both the clip's own program change and an envelope on Program Select (parameter 10): the second of the two asks for the program already in, and is ignored.

## 6. Finding the plug-in

SwapHost keeps a path, a set a class id. The bundle that states the id is taken, else the one of that name, with or without its maker's name, spaces or dashes.

## 7. Tracks with different effects

The merged chain is the shortest one that holds every track's in its own order. A device a track did not have is switched off in its clips. Two tracks with the
same two effects in opposite orders therefore get one of them twice. All stay separate devices in Live, so their order can be changed there.

## 8. Light ones, and quick ones

A copy of OneShot or Big Kick costs next to nothing (17 Big Kicks: 1078 MB against 1057), so they are left alone unless named with `--only`.
Kicks and basses must always sound at once, so any track with "kick" or "bass" in its name or its group's stays on its own. `--instant WORD` adds
a word, `--no-instant` drops the two, and `--only NAME` merges what it names whatever it is called.
Synths that read no samples need no wait: they get a 5 ms fade and 10 ms to settle in place of 20 and 150 (`QUICK`, or `--quick NAME`). Their effects follow them.

Plug-ins in `src/shKnown.c` come first (shKnown notes §1): tracks with one that cannot be switched, as instrument or as an effect that differs, stay as they were; a slow
one gets the Settle it needs, quick or not; and the report ends with "Take care with" for those, for ones that keep memory and for ones not checked.

## 9. Compared with the original

2026-12-25, a set of 283 tracks, the same scenes from the same beat, levels each quarter second: Battery 4, Serum 2, Big Kick and TB-303 the same within 1 dB
throughout; Diva and Zebra3, which drift, within what they vary by themselves; Session Percussionist in time, its own small variations apart.
Nothing in this shows how it is in Live itself.
