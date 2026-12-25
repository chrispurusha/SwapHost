/*
 * SwapHost - a lock the audio thread may try and never waits for.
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

#ifndef SH_LOCK_H
#define SH_LOCK_H

#include <stdbool.h>

#if defined (_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

typedef SRWLOCK tShLock;
#define SH_LOCK_INIT    SRWLOCK_INIT

static inline void sh_lock(tShLock * lock) {
    AcquireSRWLockExclusive(lock);
}

static inline bool sh_try_lock(tShLock * lock) {
    return TryAcquireSRWLockExclusive(lock) != 0;
}

static inline void sh_unlock(tShLock * lock) {
    ReleaseSRWLockExclusive(lock);
}

#elif defined (__linux__)

#include <pthread.h>

typedef pthread_mutex_t tShLock;
#define SH_LOCK_INIT    PTHREAD_MUTEX_INITIALIZER

static inline void sh_lock(tShLock * lock) {
    pthread_mutex_lock(lock);
}

static inline bool sh_try_lock(tShLock * lock) {
    return pthread_mutex_trylock(lock) == 0;
}

static inline void sh_unlock(tShLock * lock) {
    pthread_mutex_unlock(lock);
}

#else

#include <os/lock.h>

typedef os_unfair_lock tShLock;
#define SH_LOCK_INIT    OS_UNFAIR_LOCK_INIT

static inline void sh_lock(tShLock * lock) {
    os_unfair_lock_lock(lock);
}

static inline bool sh_try_lock(tShLock * lock) {
    return os_unfair_lock_trylock(lock);
}

static inline void sh_unlock(tShLock * lock) {
    os_unfair_lock_unlock(lock);
}

#endif

#endif
