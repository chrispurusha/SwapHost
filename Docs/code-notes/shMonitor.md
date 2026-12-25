# shMonitor

## 1. What it costs
The engine reads the clock at the start and the end of every block in any case, for the log's late blocks. The monitor reads it no
more than that: a block's part is a division and a few plain stores, a few nanoseconds (`tools/do-test` prints it). Nothing is
added up elsewhere. The host's name is asked for once, and its memory once a second while the page is on screen.

## 2. What the numbers are
CPU is the part of a block's own time that SwapHost and the plug-in inside it take together, over about a second: at 100% the sound
breaks up, however many cores the computer has. A block is late when it took longer than it lasts. Off line neither is counted.

The wait is from the fade's end until the state begins to go in: what the host's main thread, and other copies ahead of this one,
cost. The state itself and Settle are not in it.

The last program change is only what came from the host. A click in the window is not one: "none yet" with clips playing means that
the host does not send them.
