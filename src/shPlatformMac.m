/*
 * SwapHost - what macOS does its own way.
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

#import <Cocoa/Cocoa.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include "shPlatform.h"

#define TICK_NS    (5 * NSEC_PER_MSEC)

// ---- Time, memory, the main thread ------------------------------------------------------------------------------

struct tShTicker {
    dispatch_source_t timer;
};

double sh_now(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;
}

void sh_sleep(double seconds) {
    usleep((useconds_t)(seconds * 1e6));
}

double sh_megabytes(void) {
    task_vm_info_data_t    info;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;

    return (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) ? (double)info.phys_footprint / 1048576.0 : 0.0;
}

void sh_app_name(char * out, size_t len) {
    @autoreleasepool {
        NSBundle * app     = [NSBundle mainBundle];
        NSString * name    = [app objectForInfoDictionaryKey:@"CFBundleName"] ? : [[NSProcessInfo processInfo] processName];
        NSString * version = [app objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ? : @"";

        snprintf(out, len, "%s %s", name.UTF8String, [version componentsSeparatedByString:@" "].firstObject.UTF8String);
    }
}

bool sh_on_main_thread(void) {
    return pthread_main_np() != 0;
}

void sh_later(void (*work)(void * user, int number), void * user, int number) {
    dispatch_async(dispatch_get_main_queue(), ^{
        work(user, number);
    });
}

tShTicker * sh_ticker_start(void (*tick)(void * user), void * user) {
    tShTicker * t = (tShTicker *)calloc(1, sizeof(tShTicker));

    if (t == NULL) {
        return NULL;
    }
    t->timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(t->timer, DISPATCH_TIME_NOW, TICK_NS, NSEC_PER_MSEC);
    dispatch_source_set_event_handler(t->timer, ^{
        tick(user);
    });
    dispatch_resume(t->timer);
    return t;
}

void sh_ticker_stop(tShTicker * t) {
    if (t != NULL) {
        dispatch_source_cancel(t->timer);
        t->timer = nil;
        free(t);
    }
}

const char * sh_font_path(void) {
    return "/System/Library/Fonts/Supplemental/Arial.ttf";
}

// ---- Plug-in files ----------------------------------------------------------------------------------------------

bool sh_file_exists(const char * path) {
    return [[NSFileManager defaultManager] fileExistsAtPath:@(path)];
}

bool sh_find_plugin(const char * name, char * out, size_t len) {
    NSFileManager * files = [NSFileManager defaultManager];
    NSString *      want  = @(name);

    for (NSString * folder in @[[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Audio/Plug-Ins/VST3"], @"/Library/Audio/Plug-Ins/VST3"]) {
        NSDirectoryEnumerator * all = [files enumeratorAtPath:folder];

        for (NSString * at in all) {
            if (![at.pathExtension.lowercaseString isEqualToString:@"vst3"]) {
                continue;
            }
            [all skipDescendants];

            if ([at.lastPathComponent isEqualToString:want]) {
                snprintf(out, len, "%s", [folder stringByAppendingPathComponent:at].fileSystemRepresentation);
                return true;
            }
        }
    }

    return false;
}

void sh_choose_plugin(void (*chosen)(void * user, const char * path), void * user) {
    NSOpenPanel * open = [NSOpenPanel openPanel];

    open.title         = @"Choose a VST3 plug-in";
    open.message       = @"Choose the VST3 plug-in to host. Another one empties the programs.";
    open.prompt        = @"Host";
    open.directoryURL  = [NSURL fileURLWithPath:@"/Library/Audio/Plug-Ins/VST3" isDirectory:YES];
    open.treatsFilePackagesAsDirectories = NO;

    if (([open runModal] == NSModalResponseOK) && [open.URL.pathExtension.lowercaseString isEqualToString:@"vst3"]) {
        chosen(user, open.URL.fileSystemRepresentation);
    }
}

void * sh_image_load(const char * bundle) {
    NSString * binary = [[NSBundle bundleWithPath:@(bundle)] executablePath];

    return (binary != nil) ? dlopen(binary.UTF8String, RTLD_NOW | RTLD_LOCAL) : NULL;
}

void * sh_image_symbol(void * image, const char * name) {
    return dlsym(image, name);
}

bool sh_image_enter(void * image, const char * bundle) {
    bool (*entry)(CFBundleRef) = (bool (*)(CFBundleRef))dlsym(image, "bundleEntry");

    if (entry != NULL) {
        entry(CFBundleCreate(NULL, (__bridge CFURLRef)[NSURL fileURLWithPath:@(bundle) isDirectory:YES]));
    }
    return true;
}

void sh_image_leave(void * image) {
    bool (*leave)(void) = (bool (*)(void))dlsym(image, "bundleExit");

    if (leave != NULL) {
        leave();
    }
}

// ---- The window -------------------------------------------------------------------------------------------------

struct tShWindow {
    NSPanel *     panel;
    id            onSize, onClose;
    tShWindowTell tell;
};

tShWindow * sh_window_create(int width, int height, bool resizable, const char * title, const tShWindowTell * tell) {
    tShWindow *       w     = (tShWindow *)calloc(1, sizeof(tShWindow));

    if (w == NULL) {
        return NULL;
    }
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | (resizable ? NSWindowStyleMaskResizable : 0);
    NSPanel *         panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, width, height) styleMask:style
                               backing:NSBackingStoreBuffered defer:NO];

    panel.releasedWhenClosed = NO;
    panel.floatingPanel      = YES;
    panel.hidesOnDeactivate  = YES;
    panel.title              = @(title);
    panel.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary;
    w->panel                 = panel;
    w->tell                  = *tell;
    w->onSize                = [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowDidResizeNotification object:panel queue:nil
                                usingBlock:^(NSNotification * note) {
                                    (void)note;
                                    NSSize now = w->panel.contentView.frame.size;

                                    w->tell.resized(w->tell.user, (int)now.width, (int)now.height);
                                }];
    w->onClose               = [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowWillCloseNotification object:panel queue:nil
                                usingBlock:^(NSNotification * note) {
                                    (void)note;
                                    w->tell.closed(w->tell.user);
                                }];
    return w;
}

void * sh_window_parent(tShWindow * w) {
    return (__bridge void *)w->panel.contentView;
}

float sh_window_scale(tShWindow * w) {
    (void)w;
    return 0.0f;
}

void sh_window_fit(tShWindow * w, int width, int height) {    // the top left corner stays
    NSRect was = w->panel.frame, now = [w->panel frameRectForContentRect:NSMakeRect(0, 0, width, height)];

    now.origin = NSMakePoint(NSMinX(was), NSMaxY(was) - now.size.height);
    [w->panel setFrame:now display:YES];
}

void sh_window_title(tShWindow * w, const char * title) {
    w->panel.title = @(title);
}

void sh_window_show(tShWindow * w, bool first) {
    if (first) {
        [w->panel center];
    }
    [w->panel makeKeyAndOrderFront:nil];
}

void sh_window_hide(tShWindow * w) {
    [[NSNotificationCenter defaultCenter] removeObserver:w->onSize];
    [[NSNotificationCenter defaultCenter] removeObserver:w->onClose];
    w->onSize = w->onClose = nil;
    [w->panel orderOut:nil];
}

void sh_window_destroy(tShWindow * w) {
    if (w->onSize != nil) {
        sh_window_hide(w);
    }
    [w->panel close];
    w->panel = nil;
    free(w);
}
