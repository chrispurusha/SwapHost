/*
 * SwapHost - the POSIX calls MinGW lacks, for SynthLib: force-included into every Windows compile by do-windows-plugin.
 *
 * Copyright (C) 2026 Chris Turner <chris_purusha@icloud.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef SH_COMPAT_H
#define SH_COMPAT_H

#include <direct.h>
#include <io.h>
#include <signal.h>
#include <string.h>

#ifndef SIGBUS
#define SIGBUS    SIGSEGV
#endif
#define mkdir(path, mode)    mkdir(path)    // no permission bits to give

#ifndef __cplusplus
#include <ctype.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/types.h>
#include <unistd.h>

#define pthread_setname_np(name)    pthread_setname_np(pthread_self(), (name))    // macOS names only the calling thread

static inline ssize_t pwrite(int fd, const void * buf, size_t count, off_t offset) {
    return (lseek(fd, offset, SEEK_SET) == offset) ? (ssize_t)write(fd, buf, (unsigned int)count) : -1;
}

static inline char * strcasestr(const char * in, const char * what) {
    size_t n = strlen(what);

    for ( ; *in != '\0'; in++) {
        if (strncasecmp(in, what, n) == 0) {
            return (char *)in;
        }
    }

    return (n == 0) ? (char *)in : NULL;
}

static inline int getuid(void) {    // as stat() reports every file's owner
    return 0;
}
#endif

#ifndef GL_MULTISAMPLE
#define GL_MULTISAMPLE      0x809D
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE    0x812F
#endif

#endif
