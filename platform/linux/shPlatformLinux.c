/*
 * SwapHost - what Linux does its own way.
 *
 * Copyright (C) 2026 Chris Turner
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

#if defined (__linux__)

#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "shPlatform.h"
#include "synthlibFontLinux.h"

#define TICK_SECONDS    (0.005)
#define PATH_MAX_       (1024)
#define WATCHES         (64)

#if defined (__aarch64__)
#define IMAGE_FOLDER    "aarch64-linux"
#else
#define IMAGE_FOLDER    "x86_64-linux"
#endif

extern char ** environ;

// ---- Our own main thread. notes §6 ------------------------------------------------------------------------------

typedef struct tJob {
    void          (*work)(void * user, int number);
    void *        user;
    int           number;
    bool *        done;      // somebody waits for it
    struct tJob * next;
} tJob;

struct tShTicker {
    void        (*tick)(void * user);
    void *      user;
    unsigned    round;
    tShTicker * next;
};

typedef struct {
    void   (*heard)(void * user, int fd);
    void * user;
    int    fd;              // -1: a timer
    double every, due;
} tWatch;

typedef struct {
    pid_t  pid;             // 0: none open
    int    out;
    void   (*chosen)(void * user, const char * path);
    void * user;
    char   path[PATH_MAX_];
    size_t length;
} tChooser;

struct tShWindow {
    Window        window;
    int           width, height;
    int           lastWidth, lastHeight;    // what the desktop gave last: notes §8
    bool          resizable;
    bool          shut;     // closed() has been told
    tShWindowTell tell;
    tShWindow *   next;
};

static pthread_mutex_t gQueueLock = PTHREAD_MUTEX_INITIALIZER;    // the jobs, and whether the thread is there: held for a moment only
static pthread_cond_t  gJobDone   = PTHREAD_COND_INITIALIZER;
static tJob *          gFirst, * gLast;
static bool            gRunning;
static bool            gWanted;                                   // a ticker, a window or a question is there: the thread stays
static int             gWake = -1;
static __thread bool   tMain;

static pthread_mutex_t gHold;                                     // held through everything the thread does. notes §6
static pthread_once_t  gOnce = PTHREAD_ONCE_INIT;
static tShTicker *     gTicker;
static unsigned        gRound;
static tWatch          gWatch[WATCHES];
static int             gWatches;
static tChooser        gChooser;
static tShWindow *     gWindow;
static Display *       gDisplay;
static Atom            gProtocols, gDelete, gEmbed, gEmbedInfo;

double sh_now(void) {
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + ((double)t.tv_nsec * 1e-9);
}

void sh_sleep(double seconds) {
    struct timespec t = {(time_t)seconds, (long)((seconds - (double)(time_t)seconds) * 1e9)};

    nanosleep(&t, NULL);
}

double sh_megabytes(void) {    // its own, not what it shares with other programs
    FILE * f     = fopen("/proc/self/status", "r");
    char   line[256];
    long   total = 0, kb;

    while ((f != NULL) && (fgets(line, sizeof(line), f) != NULL)) {
        if ((sscanf(line, "RssAnon: %ld", &kb) == 1) || (sscanf(line, "VmSwap: %ld", &kb) == 1)) {
            total += kb;
        }
    }

    if (f != NULL) {
        fclose(f);
    }
    return (double)total / 1024.0;
}

void sh_app_name(char * out, size_t len) {
    char         path[PATH_MAX_];
    ssize_t      n    = readlink("/proc/self/exe", path, sizeof(path) - 1u);

    path[(n > 0) ? n : 0] = '\0';
    const char * name = strrchr(path, '/');

    snprintf(out, len, "%s", (name != NULL) ? (name + 1) : path);
}

static void begin(void) {
    pthread_mutexattr_t kind;
    Dl_info             us;

    pthread_mutexattr_init(&kind);
    pthread_mutexattr_settype(&kind, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&gHold, &kind);
    pthread_mutexattr_destroy(&kind);
    gWake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);

    if (dladdr((void *)begin, &us) != 0) {    // pinned: the thread may outlive the host's interest in us
        (void)dlopen(us.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    }
    XInitThreads();
}

void sh_main_hold(void) {
    pthread_once(&gOnce, begin);
    pthread_mutex_lock(&gHold);
}

void sh_main_release(void) {
    pthread_mutex_unlock(&gHold);
}

static void tick_all(void) {
    unsigned    round = ++gRound;
    tShTicker * t     = gTicker;

    while (t != NULL) {
        if (t->round >= round) {
            t = t->next;
            continue;
        }
        t->round = round;
        t->tick(t->user);
        t        = gTicker;     // from the start: a tick may have ended any of them
    }
}

static bool still_watched(const tWatch * w) {
    for (int i = 0; i < gWatches; i++) {
        if ((gWatch[i].user == w->user) && (gWatch[i].heard == w->heard) && (gWatch[i].fd == w->fd)) {
            return true;
        }
    }

    return false;
}

static void run_timers(void) {
    tWatch all[WATCHES];
    int    count = gWatches;
    double now   = sh_now();

    memcpy(all, gWatch, sizeof(tWatch) * (size_t)count);

    for (int i = 0; i < count; i++) {
        if ((all[i].fd >= 0) || (all[i].due > now) || !still_watched(&all[i])) {
            continue;
        }

        for (int k = 0; k < gWatches; k++) {    // none owed after a long wait
            if ((gWatch[k].fd < 0) && (gWatch[k].user == all[i].user)) {
                gWatch[k].due = now + gWatch[k].every;
            }
        }

        all[i].heard(all[i].user, -1);
    }
}

static void window_events(void);
static void read_choice(void);

static tJob * next_job(void) {
    pthread_mutex_lock(&gQueueLock);
    tJob * job = gFirst;

    if (job != NULL) {
        gFirst = job->next;
        gLast  = (gFirst != NULL) ? gLast : NULL;
    }
    pthread_mutex_unlock(&gQueueLock);
    return job;
}

static void run_jobs(void) {
    for (tJob * job = next_job(); job != NULL; job = next_job()) {
        job->work(job->user, job->number);

        if (job->done != NULL) {
            pthread_mutex_lock(&gQueueLock);
            *job->done = true;
            pthread_cond_broadcast(&gJobDone);
            pthread_mutex_unlock(&gQueueLock);
        }
        free(job);
    }
}

static bool nothing_left(void) {    // and if so the thread is gone, as far as the next one to ask is concerned
    pthread_mutex_lock(&gQueueLock);
    gWanted = (gTicker != NULL) || (gWindow != NULL) || (gChooser.pid != 0) || (gWatches > 0);
    bool left = (gFirst != NULL) || gWanted;

    if (!left) {
        gRunning = false;

        if (gDisplay != NULL) {
            XCloseDisplay(gDisplay);
            gDisplay = NULL;
        }
    }
    pthread_mutex_unlock(&gQueueLock);
    return !left;
}

static void * main_thread(void * unused) {
    double due = sh_now();

    (void)unused;
    tMain = true;
    pthread_setname_np(pthread_self(), "SwapHost");

    for ( ; ; ) {
        struct pollfd on[WATCHES + 3] = {{.fd = gWake, .events = POLLIN}};
        tWatch        who[WATCHES];
        int           count           = 1, watched = 0;

        sh_main_hold();

        if (nothing_left()) {
            sh_main_release();
            return NULL;
        }

        for (int i = 0; i < gWatches; i++) {
            if (gWatch[i].fd >= 0) {
                who[watched++] = gWatch[i];
                on[count++]    = (struct pollfd){
                    .fd = gWatch[i].fd, .events = POLLIN
                };
            }
        }

        if (gDisplay != NULL) {
            on[count++] = (struct pollfd){
                .fd = ConnectionNumber(gDisplay), .events = POLLIN
            };
        }

        if (gChooser.pid != 0) {
            on[count++] = (struct pollfd){
                .fd = gChooser.out, .events = POLLIN
            };
        }
        sh_main_release();
        double        left            = due - sh_now();
        struct timespec wait          = {0, (left > 0.0) ? (long)(left * 1e9) : 0};

        (void)ppoll(on, (nfds_t)count, &wait, NULL);
        sh_main_hold();

        if (on[0].revents != 0) {
            uint64_t many;
            (void)!read(gWake, &many, sizeof(many));
        }
        run_jobs();
        window_events();

        for (int i = 0; i < watched; i++) {
            if ((on[1 + i].revents != 0) && still_watched(&who[i])) {
                who[i].heard(who[i].user, who[i].fd);
            }
        }

        if (gChooser.pid != 0) {
            read_choice();
        }

        if (sh_now() >= due) {
            due = sh_now() + TICK_SECONDS;
            run_timers();
            tick_all();
        }
        sh_main_release();
    }
}

static void be_running(void) {    // with gQueueLock
    if (!gRunning) {
        pthread_t      thread;
        pthread_attr_t how;
        sigset_t       all, was;

        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &was);    // the host's signals are not for it
        pthread_attr_init(&how);
        pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&how, 8u * 1024u * 1024u);
        gRunning = pthread_create(&thread, &how, main_thread, NULL) == 0;
        pthread_attr_destroy(&how);
        pthread_sigmask(SIG_SETMASK, &was, NULL);
    }
}

static bool post(void ( *work )(void * user, int number), void * user, int number, bool * done) {
    tJob *   job = (tJob *)malloc(sizeof(tJob));
    uint64_t one = 1u;

    pthread_once(&gOnce, begin);

    if (job == NULL) {
        return false;
    }
    *job   = (tJob){
        work, user, number, done, NULL
    };
    pthread_mutex_lock(&gQueueLock);

    if (gLast != NULL) {
        gLast->next = job;
    } else {
        gFirst = job;
    }
    gLast  = job;
    be_running();
    pthread_mutex_unlock(&gQueueLock);
    (void)!write(gWake, &one, sizeof(one));
    return true;
}

bool sh_on_main_thread(void) {
    return tMain;
}

void sh_later(void ( *work )(void * user, int number), void * user, int number) {
    (void)post(work, user, number, NULL);
}

void sh_at_once(void ( *work )(void * user, int number), void * user, int number) {
    bool done = false;

    if (tMain) {
        work(user, number);
        return;
    }

    if (!post(work, user, number, &done)) {
        return;
    }
    pthread_mutex_lock(&gQueueLock);

    while (!done) {
        pthread_cond_wait(&gJobDone, &gQueueLock);
    }
    pthread_mutex_unlock(&gQueueLock);
}

static void * aside(void * job) {
    ((tJob *)job)->work(((tJob *)job)->user, ((tJob *)job)->number);
    free(job);
    return NULL;
}

void sh_aside(void ( *work )(void * user, int number), void * user, int number) {
    tJob *         job = (tJob *)malloc(sizeof(tJob));
    pthread_t      thread;
    pthread_attr_t how;

    if (job == NULL) {
        return;
    }
    *job = (tJob){
        work, user, number, NULL, NULL
    };
    pthread_attr_init(&how);
    pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);

    if (pthread_create(&thread, &how, aside, job) != 0) {
        free(job);
    }
    pthread_attr_destroy(&how);
}

void sh_forget(void * user) {
    sh_main_hold();

    if ((gChooser.pid != 0) && (gChooser.user == user)) {
        gChooser.chosen = NULL;
        kill(gChooser.pid, SIGTERM);    // ours; read_choice() sees it end
    }
    pthread_mutex_lock(&gQueueLock);
    tJob ** at = &gFirst;

    gLast = NULL;

    while (*at != NULL) {
        tJob * job = *at;

        if ((job->user == user) && (job->done == NULL)) {
            *at = job->next;
            free(job);
        } else {
            gLast = job;
            at    = &job->next;
        }
    }
    pthread_mutex_unlock(&gQueueLock);
    sh_main_release();
}

tShTicker * sh_ticker_start(void ( *tick )(void * user), void * user) {
    tShTicker * t = (tShTicker *)calloc(1, sizeof(tShTicker));

    if (t == NULL) {
        return NULL;
    }
    sh_main_hold();
    t->tick  = tick;
    t->user  = user;
    t->round = gRound;
    t->next  = gTicker;
    gTicker  = t;
    pthread_mutex_lock(&gQueueLock);
    be_running();
    pthread_mutex_unlock(&gQueueLock);
    sh_main_release();
    return t;
}

void sh_ticker_stop(tShTicker * t) {
    if (t == NULL) {
        return;
    }
    sh_main_hold();

    for (tShTicker ** at = &gTicker; *at != NULL; at = &(*at)->next) {
        if (*at == t) {
            *at = t->next;
            break;
        }
    }

    sh_main_release();
    free(t);
}

bool sh_watch(int fd, double every, void ( *heard )(void * user, int fd), void * user) {
    sh_main_hold();
    bool room = gWatches < WATCHES;

    if (room) {
        gWatch[gWatches++] = (tWatch){
            heard, user, fd, every, sh_now() + every
        };
    }
    sh_main_release();
    return room;
}

bool sh_unwatch(void ( *heard )(void * user, int fd), void * user) {
    int kept = 0;

    sh_main_hold();
    int was  = gWatches;

    for (int i = 0; i < was; i++) {
        if ((gWatch[i].user != user) || (gWatch[i].heard != heard)) {
            gWatch[kept++] = gWatch[i];
        }
    }

    gWatches = kept;
    sh_main_release();
    return kept < was;
}

const char * sh_font_path(void) {
    return synthlib_linux_font_path();
}

// ---- Plug-in files. notes §7 ------------------------------------------------------------------------------------

static bool is_folder(const char * path) {
    struct stat is;

    return (stat(path, &is) == 0) && S_ISDIR(is.st_mode);
}

static bool is_vst3(const char * name) {
    size_t n = strlen(name);

    return (n > 5u) && (strcasecmp(name + n - 5u, ".vst3") == 0);
}

bool sh_file_exists(const char * path) {
    return access(path, F_OK) == 0;
}

static bool find_in(const char * folder, const char * name, char * out, size_t len, int depth) {
    DIR *           all   = opendir(folder);
    struct dirent * entry;
    char            path[PATH_MAX_];
    bool            found = false;

    while (!found && (all != NULL) && ((entry = readdir(all)) != NULL)) {
        if (entry->d_name[0] == '.') {
            continue;
        }

        if ((size_t)snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= sizeof(path)) {
            continue;
        }

        if (is_vst3(entry->d_name)) {
            found = strcasecmp(entry->d_name, name) == 0;

            if (found) {
                snprintf(out, len, "%s", path);
            }
        } else if ((depth > 0) && is_folder(path)) {
            found = find_in(path, name, out, len, depth - 1);
        }
    }

    if (all != NULL) {
        closedir(all);
    }
    return found;
}

static void plugin_folder(int which, char * out, size_t len) {    // the user's own, then everybody's
    const char * home = getenv("HOME");

    if (which == 0) {
        snprintf(out, len, "%s/.vst3", (home != NULL) ? home : "");
    } else {
        snprintf(out, len, "%s", (which == 1) ? "/usr/local/lib/vst3" : "/usr/lib/vst3");
    }
}

bool sh_find_plugin(const char * name, char * out, size_t len) {
    char folder[PATH_MAX_];

    for (int i = 0; i < 3; i++) {
        plugin_folder(i, folder, sizeof(folder));

        if (find_in(folder, name, out, len, 4)) {
            return true;
        }
    }

    return false;
}

static bool on_path(const char * program, char * out, size_t len) {
    const char * path = getenv("PATH");

    for (const char * at = (path != NULL) ? path : "/usr/bin:/bin"; *at != '\0';) {
        size_t n = strcspn(at, ":");

        snprintf(out, len, "%.*s/%s", (int)n, at, program);

        if (access(out, X_OK) == 0) {
            return true;
        }
        at += n + ((at[n] == ':') ? 1u : 0u);
    }

    return false;
}

bool sh_can_choose(void) {
    char program[PATH_MAX_];

    return on_path("zenity", program, sizeof(program)) || on_path("kdialog", program, sizeof(program));
}

// Another program's window, so nothing here waits for it: read_choice() hears its answer
void sh_choose_plugin(void ( *chosen )(void * user, const char * path), void * user) {
    static char                title[] = "Choose the .vst3 folder of the plug-in to host. Another one empties the programs.";
    char                       program[PATH_MAX_], folder[PATH_MAX_], from[PATH_MAX_ + 16];
    int                        ends[2];
    posix_spawn_file_actions_t files;
    posix_spawnattr_t          how;
    sigset_t                   none;

    if (gChooser.pid != 0) {
        return;
    }

    for (int i = 0; i < 3; i++) {
        plugin_folder(i, folder, sizeof(folder));

        if (is_folder(folder)) {
            break;
        }
    }

    bool                       zenity  = on_path("zenity", program, sizeof(program));

    if ((!zenity && !on_path("kdialog", program, sizeof(program))) || (pipe2(ends, O_CLOEXEC) != 0)) {
        return;
    }
    snprintf(from, sizeof(from), zenity ? "--filename=%s/" : "%s", folder);
    char * asZenity[]  = {program, "--file-selection", "--directory", "--title", title, from, NULL};
    char * asKdialog[] = {program, "--title", title, "--getexistingdirectory", from, NULL};

    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, ends[1], 1);
    posix_spawnattr_init(&how);
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&how, &none);    // or it could not be ended
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSIGMASK);

    if (posix_spawn(&gChooser.pid, program, &files, &how, zenity ? asZenity : asKdialog, environ) == 0) {
        gChooser.out    = ends[0];
        gChooser.chosen = chosen;
        gChooser.user   = user;
        gChooser.length = 0u;
        fcntl(ends[0], F_SETFL, O_NONBLOCK);
    } else {
        gChooser.pid = 0;
        close(ends[0]);
    }
    close(ends[1]);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&how);
}

static bool to_bundle(char * path) {    // from anywhere inside one
    for ( ; ; ) {
        char * last = strrchr(path, '/');

        if (is_vst3(path)) {
            return true;
        }

        if ((last == NULL) || (last == path)) {
            return false;
        }
        *last = '\0';
    }
}

static void read_choice(void) {
    ssize_t n;

    while ((n = read(gChooser.out, gChooser.path + gChooser.length, sizeof(gChooser.path) - 1u - gChooser.length)) > 0) {
        gChooser.length += (size_t)n;
    }

    if (n < 0) {    // nothing yet
        return;
    }
    tChooser was = gChooser;

    close(was.out);
    (void)waitpid(was.pid, NULL, 0);
    memset(&gChooser, 0, sizeof(gChooser));
    was.path[was.length]              = '\0';
    was.path[strcspn(was.path, "\n")] = '\0';

    if ((was.chosen != NULL) && to_bundle(was.path)) {
        was.chosen(was.user, was.path);
    }
}

void * sh_image_load(const char * bundle) {
    const char * name = strrchr(bundle, '/');
    char         file[PATH_MAX_ * 2];

    name = (name != NULL) ? (name + 1) : bundle;

    if (is_folder(bundle)) {
        snprintf(file, sizeof(file), "%s/Contents/" IMAGE_FOLDER "/%.*s.so", bundle, is_vst3(name) ? (int)(strlen(name) - 5u) : (int)strlen(name), name);
    } else {
        snprintf(file, sizeof(file), "%s", bundle);
    }
    return dlopen(file, RTLD_LAZY | RTLD_LOCAL);
}

void * sh_image_symbol(void * image, const char * name) {
    return dlsym(image, name);
}

bool sh_image_enter(void * image, const char * bundle) {
    bool(*entry)(void *) = (bool(*)(void *))sh_image_symbol(image, "ModuleEntry");

    (void)bundle;
    return (entry == NULL) || entry(image);
}

void sh_image_leave(void * image) {
    bool(*leave)(void) = (bool(*)(void))sh_image_symbol(image, "ModuleExit");

    if (leave != NULL) {
        leave();
    }
}

// ---- The window. notes §8 ---------------------------------------------------------------------------------------

#define EMBED_ACTIVATE      (1)
#define EMBED_DEACTIVATE    (2)
#define EMBED_NOTIFY        (0)
#define EMBED_FOCUS_IN      (4)
#define EMBED_FOCUS_OUT     (5)

static int (*gErrorWas)(Display *, XErrorEvent *);

static int quiet(Display * display, XErrorEvent * error) {
    return (display == gDisplay) ? 0 : gErrorWas(display, error);
}

static void errors_off(void) {    // the view's window is the plug-in's, and may go at any moment: Xlib would end the host
    XSync(gDisplay, False);
    gErrorWas = XSetErrorHandler(quiet);
}

static void errors_on(void) {
    XSync(gDisplay, False);
    XSetErrorHandler(gErrorWas);
}

static Window view_in(const tShWindow * w) {
    Window       root, parent, * all = NULL, first = 0;
    unsigned int count = 0;

    if ((XQueryTree(gDisplay, w->window, &root, &parent, &all, &count) != 0) && (count > 0u)) {
        first = all[count - 1u];
    }

    if (all != NULL) {
        XFree(all);
    }
    return first;
}

static void tell_view(Window view, long what, long detail, long data) {
    XEvent e = {0};

    e.xclient.type         = ClientMessage;
    e.xclient.window       = view;
    e.xclient.message_type = gEmbed;
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = CurrentTime;
    e.xclient.data.l[1]    = what;
    e.xclient.data.l[2]    = detail;
    e.xclient.data.l[3]    = data;
    XSendEvent(gDisplay, view, False, NoEventMask, &e);
}

static void window_events(void) {
    while ((gDisplay != NULL) && (XPending(gDisplay) > 0)) {
        XEvent      e;

        XNextEvent(gDisplay, &e);
        tShWindow * w = gWindow;

        while ((w != NULL) && (w->window != e.xany.window)) {
            w = w->next;
        }

        if (w == NULL) {
            continue;
        }

        if (e.type == ConfigureNotify) {
            while (XCheckTypedWindowEvent(gDisplay, w->window, ConfigureNotify, &e)) {    // the last says where it is
            }

            bool again = (e.xconfigure.width == w->lastWidth) && (e.xconfigure.height == w->lastHeight);

            w->lastWidth  = e.xconfigure.width;
            w->lastHeight = e.xconfigure.height;

            if (!again && ((e.xconfigure.width != w->width) || (e.xconfigure.height != w->height))) {
                w->width  = e.xconfigure.width;
                w->height = e.xconfigure.height;
                w->tell.resized(w->tell.user, w->width, w->height);
            }
        } else if ((e.type == ClientMessage) && (e.xclient.message_type == gProtocols) && ((Atom)e.xclient.data.l[0] == gDelete)) {
            if (!w->shut) {    // it goes with sh_window_destroy(), once the view has let go of it
                w->shut = true;
                w->tell.closed(w->tell.user);
            }
        } else if (((e.type == FocusIn) || (e.type == FocusOut)) && (e.xfocus.mode != NotifyGrab) && (e.xfocus.mode != NotifyUngrab)) {
            errors_off();
            Window view = view_in(w);

            if ((view != 0) && (e.type == FocusIn)) {
                tell_view(view, EMBED_ACTIVATE, 0, 0);
                tell_view(view, EMBED_FOCUS_IN, 0, 0);
            } else if (view != 0) {
                tell_view(view, EMBED_FOCUS_OUT, 0, 0);
                tell_view(view, EMBED_DEACTIVATE, 0, 0);
            }
            errors_on();
        }
    }
}

static bool open_display(void) {
    if (gDisplay != NULL) {
        return true;
    }
    gDisplay = XOpenDisplay(NULL);

    if (gDisplay == NULL) {
        return false;
    }
    fcntl(ConnectionNumber(gDisplay), F_SETFD, FD_CLOEXEC);
    gProtocols = XInternAtom(gDisplay, "WM_PROTOCOLS", False);
    gDelete    = XInternAtom(gDisplay, "WM_DELETE_WINDOW", False);
    gEmbed     = XInternAtom(gDisplay, "_XEMBED", False);
    gEmbedInfo = XInternAtom(gDisplay, "_XEMBED_INFO", False);
    return true;
}

tShWindow * sh_window_create(int width, int height, bool resizable, const char * title, const tShWindowTell * tell) {
    tShWindow * w = open_display() ? (tShWindow *)calloc(1, sizeof(tShWindow)) : NULL;
    XClassHint  name = {"swaphost", "SwapHost"};

    if (w == NULL) {
        return NULL;
    }
    w->window    = XCreateSimpleWindow(gDisplay, DefaultRootWindow(gDisplay), 0, 0, (unsigned)width, (unsigned)height, 0, 0, BlackPixel(gDisplay, DefaultScreen(gDisplay)));
    w->resizable = resizable;
    w->tell      = *tell;
    w->next      = gWindow;
    gWindow      = w;
    XSelectInput(gDisplay, w->window, StructureNotifyMask | FocusChangeMask);
    XSetWMProtocols(gDisplay, w->window, &gDelete, 1);
    XSetClassHint(gDisplay, w->window, &name);
    sh_window_title(w, title);
    sh_window_fit(w, width, height);
    return w;
}

void * sh_window_parent(tShWindow * w) {
    XSync(gDisplay, False);    // the view has its own connection, and must find the window there
    return (void *)(uintptr_t)w->window;
}

float sh_window_scale(tShWindow * w) {    // what the desktop scales everything by
    const char * text = XResourceManagerString(gDisplay);
    float        dpi  = 96.0f;
    char *       kind = NULL;
    XrmValue     value = {0};

    (void)w;
    XrmInitialize();
    XrmDatabase  all  = (text != NULL) ? XrmGetStringDatabase(text) : NULL;

    if ((all != NULL) && XrmGetResource(all, "Xft.dpi", "Xft.Dpi", &kind, &value) && (value.addr != NULL)) {
        dpi = (float)atof(value.addr);
    }

    if (all != NULL) {
        XrmDestroyDatabase(all);
    }
    return ((dpi >= 96.0f) && (dpi <= 384.0f)) ? (dpi / 96.0f) : 1.0f;
}

void sh_window_fit(tShWindow * w, int width, int height) {
    XSizeHints size = {.flags = w->resizable ? PMinSize : (PMinSize | PMaxSize)};

    size.min_width  = w->resizable ? 100 : width;
    size.min_height = w->resizable ? 60 : height;
    size.max_width  = width;
    size.max_height = height;
    w->width        = width;
    w->height       = height;
    XSetWMNormalHints(gDisplay, w->window, &size);
    XResizeWindow(gDisplay, w->window, (unsigned)width, (unsigned)height);
    XSync(gDisplay, False);
}

void sh_window_title(tShWindow * w, const char * title) {
    XStoreName(gDisplay, w->window, title);
    XChangeProperty(gDisplay, w->window, XInternAtom(gDisplay, "_NET_WM_NAME", False), XInternAtom(gDisplay, "UTF8_STRING", False), 8, PropModeReplace,
                    (const unsigned char *)title, (int)strlen(title));
    XFlush(gDisplay);
}

static void embed(tShWindow * w) {    // the view in it is told where it is, and shown if it waits for that
    errors_off();
    Window          view = view_in(w);
    Atom            type;
    int             format;
    unsigned long   count = 0, rest;
    unsigned char * info  = NULL;

    if (view != 0) {
        if ((XGetWindowProperty(gDisplay, view, gEmbedInfo, 0, 2, False, gEmbedInfo, &type, &format, &count, &rest, &info) == Success) && (info != NULL)) {
            tell_view(view, EMBED_NOTIFY, 0, (long)w->window);
        }
        XMapWindow(gDisplay, view);
    }

    if (info != NULL) {
        XFree(info);
    }
    errors_on();
}

void sh_window_show(tShWindow * w, bool first) {
    XEvent e = {0};

    if (first) {
        embed(w);
    }
    XMapRaised(gDisplay, w->window);
    e.xclient.type         = ClientMessage;
    e.xclient.window       = w->window;
    e.xclient.message_type = XInternAtom(gDisplay, "_NET_ACTIVE_WINDOW", False);
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = 2;
    XSendEvent(gDisplay, DefaultRootWindow(gDisplay), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    XFlush(gDisplay);
}

void sh_window_hide(tShWindow * w) {
    w->shut = true;
    XUnmapWindow(gDisplay, w->window);
    XSync(gDisplay, False);
}

void sh_window_destroy(tShWindow * w) {
    for (tShWindow ** at = &gWindow; *at != NULL; at = &(*at)->next) {
        if (*at == w) {
            *at = w->next;
            break;
        }
    }

    errors_off();
    XDestroyWindow(gDisplay, w->window);
    errors_on();
    free(w);
}

#endif
