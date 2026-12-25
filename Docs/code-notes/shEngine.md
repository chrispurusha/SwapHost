# shEngine

## 1. The lock
Held by the audio thread for each block, by trying only: a block that cannot have it is silent. The main thread takes it to
exchange the plug-in, to restart it for another rate and, with Pause on, while a state goes in. Loading and the ordinary
`setState` happen without it, which is why sound goes on during them.

## 2. Going to a program
`target` is the newest program asked for. The same one again does nothing, even in the middle of the switch. A host hands a
parameter it was told of back to the plug-in: with the change reported to the host, that came back during Settle and began the
switch again, for ever (2026-12-25). So the host is not told either.

A 5 ms timer on the main queue does the main thread's part. If the host has run no block for a quarter of a second, the change is
made there and then.

## 3. Keep Edits
`touched` is set while the plug-in's window is open; plug-ins do not reliably say that something has changed. The current program
is stored when the window shuts, and before a switch with it open.

## 4. The host's save and restore
A host asks how long the state is, then for the bytes. A plug-in's own state may be another length each time, so the plug-in
shell keeps the first answer. With the hosted plug-in missing, what was loaded is written back as it came. A restore with the same
plug-in already here (the host's undo) only puts the state in.

## 5. Program Select
The same as the program change, as a parameter a host can automate: Program is marked as the VST3 program change, which a host
does not offer for automation. A clip's envelope on it reaches the plug-in even where the host keeps program changes to itself.

## 6. Whose turn it is
States go in on the main thread, so with many instances switching on the same beat they go in one after another. In a set of 19
groups, with seventeen instances switching at once, a synth that needs 15 ms waited behind samplers that need 450 ms each, and the last lane was back after 2.25 s
(2026-12-25). So the quickest goes first, by what that program took last time, or that plug-in's last one. A slow one first
leaves the others 20 ms to ask, since their fades end at different times. The slowest still waits for all the rest: that total
is what the main thread has to do. Off line an instance waits for nobody, as no other may be running.

## 7. How long a change took
`whole` is the last time each program took from being asked for to sounding again: its turn, the fade down, the state, and Settle. The window shows it beside the program, and
for the current one also how long the state itself took. It is not saved with the project.

## 8. Calls from inside a call
A hosted plug-in may run the system's messages while it takes a state or opens its window; on Windows many do, and our tick is a message there. `gInside` counts the calls under way in
any copy, and a tick that comes inside one does nothing: the next is 5 ms away.

## 9. A render whose main thread is held
Off line a block waits for the switch, so that none of the sound is lost. The state goes in on the main thread, and Cubase holds
that thread for the length of an export while the blocks are made on another: each waited for the other, and every program change
took the full 20 seconds (2026-12-25). Between blocks it does let go for a moment. So the wait watches the ticks: with none for a
quarter of a second, and no copy of ours busy on the main thread, the block goes back silent, the switch is made as soon as the
host lets go, and the wait for the plug-in to settle comes at the start of the next block. A host whose main thread is free, as
Ableton Live's is, never comes to this. `EXPORT=1 tools/do-test host <plug-in> <folder> <state> <state>` tests both.
