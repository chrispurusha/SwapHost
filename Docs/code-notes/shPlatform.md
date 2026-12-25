# shPlatform

## 1. What it is
What each system does its own way, behind one header: `shPlatformMac.m`, `shPlatformWin.c` and, since 2026-12-25,
`platform/linux/shPlatformLinux.c`. The engine, the host and the panel hold no system's calls beyond
`shHost.cpp`'s choice of view type. `shLock.h` is apart because the audio thread's lock is inline.

## 2. The main thread on Windows
There is no main queue, so the first copy of SwapHost makes a window for messages only, and the thread it is made on counts as the main one: hosts make plug-ins on the
thread that draws. A host that did not, and never ran messages there, would never see a program change done.

A multimedia timer posts one message every 5 ms, never two waiting; `WM_TIMER` is no faster than about 15 ms and gives way to everything else. The tickers are held under a lock
that is also held through a tick, so stopping one from another thread waits for the tick to end. Our DLL is pinned in the process: messages may still be on their way when
the host lets go of it.

## 3. Plug-in files on Windows
A path is kept in UTF-8 with `/`, as on the Mac, so a project's plug-in name reads the same on both; it is turned round for Windows' own calls. A `.vst3` there is either one file or a
folder with `Contents/x86_64-win` or `Contents/arm64-win` in it. The file window would go into the folder, so it is watched, and going into a bundle chooses it.
`InitDll` and `ExitDll` stand for `bundleEntry` and `bundleExit`.

## 4. The window on Windows
It belongs to the host's main window, not to SwapHost's own, so it stays above the host and is not destroyed when SwapHost's editor closes. Its scale goes to the view through
`IPlugViewContentScaleSupport` before the size is asked, and again when it moves to another display. Closing it by hand only tells the engine, which takes the view out on its next tick.

## 5. Tried on Windows
`tools/do-windows-plugin test` also builds `shHostTest.exe`, which takes the arguments `tools/do-test host` gives it on the Mac. With `CLICKS` set it opens the panel, clicks and types as told, and
takes pictures of the screen.

## 6. The main thread on Linux
A host gives a plug-in no main thread to call for, only its run loop while a window is open. So SwapHost has a thread of its own, one for all its copies, and
to the hosted plug-in that is the main one: it is loaded, given its sounds, shown and closed there.

- `sh_later()` queues a job for it; `sh_at_once()` runs one there and waits. On the Mac and Windows the second is a plain call.
- `sh_aside()` is for calls into the host, on a thread of their own: the host may be waiting for us in `sh_at_once()`, so ours never waits for the host.
- `sh_main_hold()` is a lock the thread holds through everything it does. The panel, drawn on the host's thread, holds it while it reads the engine.
- `sh_watch()` gives the hosted plug-in its files and timers (shHost notes §10).
- `sh_forget()` drops the jobs of a copy that is going.

It wakes by an eventfd or every 5 ms while anything ticks, and ends when nothing is left. Our `.so` is pinned (`RTLD_NODELETE`), as on Windows.
The latency is read from the audio side, so it is kept in an atomic and the host told only when it changes.

## 7. Plug-in files on Linux
A bundle's file is `Contents/<arch>-linux/<name>.so`; `ModuleEntry` and `ModuleExit` stand for `bundleEntry` and `bundleExit`. The file window is
`zenity`, or `kdialog`, run as a process of its own and read from a pipe. It chooses folders, as a `.vst3` is one, and a path inside a bundle
climbs to the bundle. With neither there the panel says which to install.

## 8. The window on Linux
A top-level X11 window on a connection of its own; the hosted view goes in a child of it, with the XEMBED messages. The scale is the desktop's `Xft.dpi`.
At the edge of the screen the desktop may give another size than the one asked for. Asking again made the two correct each other for ever, so the same size given
twice is accepted.

## 9. Tried on Linux
`tools/do-test-linux` makes `build/linux-test/shHostTest-<arch>`, which takes the arguments `tools/do-test host` gives it on the Mac; `WINDOW=<seconds>` opens the panel. On Ubuntu
26.04, aarch64: program changes, saving, exports, a missing plug-in, the windows, and 730 changes with memory level at about 93 MB. In REAPER: two sounds stored, the project
saved and opened again, and rendered with program changes and with Program Select automated. x86_64: the same test without its window, through Rosetta.
