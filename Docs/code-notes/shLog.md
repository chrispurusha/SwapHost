# shLog

Lines are numbers, written from any thread without a lock and turned into words when drawn. A line being written has number 0, and
one overwritten while read is left out. Nothing is recorded while the log is off, and its switch is not saved.
