# shSwitch

## 1. The phases
Playing, Down, Swap, Settle, Up. The audio thread alone moves between them. In Swap it waits for the main thread, which takes
the program with `sh_switch_take()` and answers with `sh_switch_finished()`. The request is made at the end of the block that
released the notes, so the plug-in has had its note offs before its state changes.

What is held and where each controller stands is followed in every phase, but passed on only in Playing, Down and Up. At the
end of Settle both are sent again (§4).

A program asked for during Swap or Settle goes straight on to another Swap, without coming up between.

## 2. Settle
See design.md §2: `setState` returns before the samples are in, and notes sent then play with layers missing for as long as they
are held.

## 3. The warm-up note
Played on channel 1 as Settle begins and released as it ends. The engine fades to silence for it whatever Fade says.

## 4. Coming back
Held notes return at once, at the next beat or bar, or not at all. Until then it stays in Settle, silent. What the block itself
starts at or before that place is taken in first, so a clip's own notes on the bar are not played twice.

At once is right for a plug-in that takes its place from the host's position. Measured with Session Percussionist, whose pattern
comes back in step although its notes return in mid beat. A sampled loop started by a note would be late: Beat does not help it
either, only New does.
