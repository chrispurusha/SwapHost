# shHost

## 1. What it is
One VST3 plug-in, hosted: the first class of the kind wanted in its bundle. A bundle's code is never unloaded, but it is told when its last plug-in has gone (§5). The host objects are in
`shHostParts.h`, inside an unnamed namespace so that nothing in a hosted plug-in's image can be taken for them.

## 2. A state
The component's length in four bytes, the component's state, then the controller's own. Roland's plug-ins take the component
state on the controller first, or crash: their controllers have no parameters until then.

## 3. The window
A plain floating `NSPanel` with notification observers (`shPlatformMac.m`), not a class of our own: Objective-C class names are global to the
process, and the VST3 and the Audio Unit may both be loaded in one host. When it is shut by hand, `closed` is called from
inside the closing, and the engine takes the view away on its next tick.

## 4. The sweep
`build/shSweep <plug-in> <folder of states>` hosts one plug-in as SwapHost does and prints its level freshly loaded, again (what it varies by itself), with another
state, back after a 150 ms wait, and back after 10 ms. Silent after a switch, or far from the first two, is a fault. Hardware editors are left out: they talk to
their instruments. With a third argument it does §5's
test instead: the last copy taken down, another made, and its level.

It also takes a level 1.5 s after the switch (`later`), which tells a slow plug-in from a wrong one. Every VST3 on the machine it was written on, 258 of them
(2026-12-25): 223 the same after a switch, 19 silent even freshly loaded with these states so not judged, 3 that did not finish in a minute (Kontakt 7, LegacyCell,
WaveLab), and 13 that differed. Of those five are right after a longer settle (Goldfinger, GoldfingerFX, JadeFX, Vavra; Gearmulator MM needs 1.5 s), five vary as
much by themselves, and three were faults of our own, mended. 10 ms is too short for some that are right at 150: Augmented VOICES, BFDPlayer, DX7 V, Xenia,
uaudio_polymax, Tekno, Jade, Noisy2, Zebra3. They are not in the converter's list of quick ones.

## 5. The last one out
A bundle is entered (`bundleEntry`) for its first plug-in and left (`bundleExit`) when its last has gone; its code stays loaded, and it is
entered again if it is wanted again. Until 2026-12-25 it was never left, and Ableton Live "quit unexpectedly" each time a set with Kontakt 8
in SwapHost was closed by quitting: Kontakt was still running a worker of its own while the process was coming down. The same set with
Kontakt in Live's own hands quit cleanly.

## 6. The soak
`SOAK=60 tools/do-test host <plug-in> <folder> <states>` changes to any of the programs at any moment for that many seconds, with notes and the window opening
and closing, then restarts at 44.1, 96 and 48 kHz and plays each program once. `SOAK_FAST=1` changes every 60 ms or so, `SOAK_CLOSED=1` leaves the window shut.
2026-12-25: Kontakt 8, 123 changes, 1705 MB after 20 and 1707 at the end, longest block 5.1 ms of 10.7, 550 MB once taken down; TiAlike, 740 changes, 29 MB and
29 (39 and 40 with the window), 3.1 ms. The loop needs its own autorelease pool: without one the window's drawing seemed to leak 0.8 MB each time.

## 7. What a plug-in keeps
`build/shSweep <plug-in> <states> keeps` changes between its two states 80 times and prints how much memory each change added, over the third twenty and the fourth. The
first forty are left out, as many plug-ins fill a cache. Several MB in both is a leak.

2026-12-25, 258 plug-ins: Gearmulator MD 5 MB, OB-1 2.5, Padshop, BFDPlayer and Splice INSTRUMENT about 1, OB-EZ 0.5, the rest under 0.3. In SwapHost OB-1 went from 190 to
810 MB over 587 changes and the window said so; Kontakt 8, Serum 2 and TiAlike raised no warning. After it is removed, Kontakt keeps 550 MB, or in about one run in three
1.4 GB, with every one of our references given back.

OB-1 also crashed in one of three runs here, on its audio thread as its state was replaced. This test changes it in the middle of notes with no fade; 2300 changes
in SwapHost, behind the fade, went without. Pause While Switching keeps the two apart altogether.

## 8. One that has moved, or is not there
The project holds the plug-in's full path. If it is not there, one of the same file name is looked for in the two plug-in folders and those inside them, so a project opens on
another Mac. If there is none, an instrument is silent and an effect lets the sound by, the window says so, and the programs are saved again as they came. Choosing the
same plug-in from another folder keeps the programs; a different one empties them. `MISSING=1 tools/do-test host <plug-in> <folder> <state>` tests all three.

## 9. Edits still on their way (2026-12-25)
A plug-in announces its own edits (a dial turned in its window, all of a preset it has just opened) and the host gives them back with the next blocks, 64 to a block. A sound put
in meanwhile must not get them: they belong to the last one, and turned the new sound's dials to the old one's places. So the queue is forgotten first. The audio side alone moves
its reading place, so forgetting only marks where to go on from. `LEFTOVER=1 tools/do-test host <plug-in> <folder> <state>` tests it.

## 10. A run loop for the plug-in inside, on Linux (2026-12-25)
A Linux plug-in has no loop to wait on its window's connection or to keep a timer: it asks its host for both, through `IRunLoop`. Ours comes from the view's frame,
where the interface says to look, and from the host context as well, where some plug-ins do. The files and timers go to our own thread
(shPlatform notes §6) and are dropped with the view or the plug-in.
