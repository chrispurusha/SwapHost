/*
 * SwapHost - what each system does its own way: shPlatformMac.m, shPlatformWin.c.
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
// Notes: Docs/code-notes/shPlatform.md - "// notes §k" refers there.

#ifndef SH_PLATFORM_H
#define SH_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- Time, memory, the main thread. notes §2 --------------------------------------------------------------------

typedef struct tShTicker tShTicker;

double sh_now(void);                                                             // seconds, always forward
void sh_sleep(double seconds);
double sh_megabytes(void);                                                       // the whole host's memory
void sh_app_name(char * out, size_t len);                                        // the host's, with its version where it has one
bool sh_on_main_thread(void);
void sh_later(void ( *work )(void * user, int number), void * user, int number); // on the main thread, once this press or call has ended
tShTicker * sh_ticker_start(void ( *tick )(void * user), void * user);           // every 5 ms, on the main thread
void sh_ticker_stop(tShTicker * ticker);                                         // from any thread: no tick begins after it

#if defined (__linux__)
// The main thread is one of our own there, and the host's is another. notes §6
void sh_at_once(void ( *work )(void * user, int number), void * user, int number);    // on the main thread, and waits for it
void sh_aside(void ( *work )(void * user, int number), void * user, int number);      // on neither: a call into the host, which may wait for its own
void sh_main_hold(void);                                                              // the main thread does nothing until it is let go
void sh_main_release(void);
void sh_forget(void * user);                                                          // nothing asked for with it is done any more
bool sh_watch(int fd, double every, void (*heard)(void * user, int fd), void * user); // a file to read, or with -1 a timer in seconds
bool sh_unwatch(void ( *heard )(void * user, int fd), void * user);
bool sh_can_choose(void);                                                             // whether there is a program to choose a file with
#else

static inline void sh_at_once(void ( *work )(void * user, int number), void * user, int number) {
    work(user, number);
}

static inline void sh_main_hold(void) {
}

static inline void sh_main_release(void) {
}

static inline void sh_forget(void * user) {
    (void)user;
}

static inline bool sh_can_choose(void) {
    return true;
}
#endif

const char * sh_font_path(void);                                                 // the panel's: Arial

// ---- Plug-in files, paths in UTF-8 with '/'. notes §3 -----------------------------------------------------------

bool sh_file_exists(const char * path);
bool sh_find_plugin(const char * name, char * out, size_t len);                  // by its file's name, in the system's plug-in folders
void sh_choose_plugin(void ( *chosen )(void * user, const char * path), void * user);

void * sh_image_load(const char * bundle);
void * sh_image_symbol(void * image, const char * name);
bool sh_image_enter(void * image, const char * bundle);
void sh_image_leave(void * image);

// ---- The window a hosted plug-in's own view goes in. notes §4 ---------------------------------------------------

typedef struct tShWindow tShWindow;

typedef struct {
    void (*resized)(void * user, int width, int height);    // by hand
    void (*closed)(void * user);                            // by hand: sh_window_destroy is to follow, later
    void (*scaled)(void * user, float scale);               // moved to a display of another scale
    void * user;
} tShWindowTell;

tShWindow * sh_window_create(int width, int height, bool resizable, const char * title, const tShWindowTell * tell); // hidden
void * sh_window_parent(tShWindow * w);                                                                              // an NSView, an HWND, an X11 window's number
float sh_window_scale(tShWindow * w);                                                                                // what the view is to be told, 0 where the system does it
void sh_window_fit(tShWindow * w, int width, int height);
void sh_window_title(tShWindow * w, const char * title);
void sh_window_show(tShWindow * w, bool first);  // first: in the middle of the screen
void sh_window_hide(tShWindow * w);
void sh_window_destroy(tShWindow * w);

#ifdef __cplusplus
}
#endif

#endif
