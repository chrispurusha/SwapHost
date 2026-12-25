# shKnown

## 1. What it is
Plug-ins known to need care, by their bundle's file name, whatever folder it is in. Found by `build/shSweep` (shHost notes §4, §5, §7) on one machine's plug-ins,
2026-12-25. One that is not listed has nothing known against it, which is not the same as having been checked.

- **No**: it cannot be switched. LegacyCell answers that it will not take the state it has just given. The editors of hardware instruments would send every change to the
  instrument; they were not tried, for that reason. The converter leaves their tracks alone.
- **Slow**: right in the end, but not when it says it is done. The amount is the shortest of 0.5, 1, 1.5 and 2 s at which its level was right. The converter sets Settle to it.
- **Keeps**: its memory grows at every change, by about the amount in MB. A fault of its own that nothing here can mend.
- **Untried**: silent in the test, so not judged, or left out of it. Said in the log and the converter's report, not in the window.

## 2. One list for both
`tools/convertset.py` reads the rows out of `shKnown.c`, one to a line, with the `#define`s above them. It stops if any row does not read.

## 3. What the window says
Under the plug-in's name, in orange, the first of these that holds: it is not there; it is known not to work; it would not take a program's state; it is slow and
Settle is shorter than it needs; the host's memory keeps growing (shGrow notes §1); it is known to keep memory. The second needs no list: `setState` answers, and of 258 plug-ins only LegacyCell ever refused, so a refusal is worth
believing. Exceptions inside a plug-in are not caught.
