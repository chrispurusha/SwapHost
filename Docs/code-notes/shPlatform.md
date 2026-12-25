# shPlatform

## 1. What it is
What each system does its own way, behind one header: `shPlatformMac.m` and `shPlatformWin.c`. The engine, the host and the panel hold no system's calls beyond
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
