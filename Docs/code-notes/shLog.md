# shLog

Lines are numbers, written from any thread without a lock and turned into words when drawn. A line being written has number 0, and
one overwritten while read is left out. Nothing is recorded while the log is off, and its switch is not saved.

With `/tmp/swaphost-log` there, every line also goes to `/tmp/swaphost.log`, the panel's switch on or not: each copy says which it is.
