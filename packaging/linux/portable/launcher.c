// SPDX-License-Identifier: GPL-3.0-or-later
// Portable launcher: a real program (ELF) with the archive containing the program and Qt appended
// to it. File managers such as Nautilus >= 43 no longer run scripts on double-click, but they do
// run programs. On first start the archive is extracted to ~/.cache/<exe>/portable/<version>-<checksum>,
// after that the program starts directly from there.
//
// File layout: [this launcher][tar.xz archive][trailer]
// Trailer (48 bytes): "ZENPORT1" | archive offset (u64, LE) | archive length (u64, LE) | checksum (24 bytes, \0-terminated)
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef ZEN_EXE
#error "ZEN_EXE (program name) must be set at build time"
#endif
#ifndef ZEN_VERSION
#error "ZEN_VERSION must be set at build time"
#endif

enum { kTrailerSize = 48 };
static const char kMagic[8] = {'Z', 'E', 'N', 'P', 'O', 'R', 'T', '1'};

static void fail(const char* what) {
    char text[PATH_MAX + 256];
    snprintf(text, sizeof text, "%s %s could not be started: %s (%s)", ZEN_EXE, ZEN_VERSION, what,
             errno ? strerror(errno) : "unknown error");
    fprintf(stderr, "%s\n", text);
    // Without a terminal (double-click) nobody sees stderr – so at least show a notification.
    if (!isatty(STDERR_FILENO) && fork() == 0) {
        execlp("notify-send", "notify-send", "-i", "dialog-error", ZEN_EXE, text, (char*)NULL);
        _exit(127);
    }
    exit(1);
}

/// snprintf that aborts instead of silently truncating paths that are too long.
static void format(char* buffer, size_t size, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(buffer, size, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= size) {
        errno = ENAMETOOLONG;
        fail("path too long");
    }
}

static uint64_t readU64(const unsigned char* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

static int isExecutable(const char* path) { return access(path, X_OK) == 0; }

static void makeDirs(const char* path) {
    char buf[PATH_MAX];
    format(buf, sizeof buf, "%s", path);
    for (char* p = buf + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
        fail("create cache directory");
    }
}

/// Pass the archive to `tar -xJ` and extract it into the directory `dir`.
static void extract(int fd, uint64_t offset, uint64_t length, const char* dir) {
    int pipeFds[2];
    if (pipe(pipeFds) != 0) {
        fail("create pipe");
    }
    const pid_t child = fork();
    if (child < 0) {
        fail("start extraction");
    }
    if (child == 0) {
        dup2(pipeFds[0], STDIN_FILENO);
        close(pipeFds[0]);
        close(pipeFds[1]);
        execlp("tar", "tar", "-xJ", "-C", dir, (char*)NULL);
        _exit(127);
    }
    close(pipeFds[0]);
    if (lseek(fd, (off_t)offset, SEEK_SET) < 0) {
        fail("read archive");
    }
    static char buffer[1 << 16];
    uint64_t left = length;
    while (left > 0) {
        const ssize_t n = read(fd, buffer, left < sizeof buffer ? (size_t)left : sizeof buffer);
        if (n <= 0) {
            fail("read archive");
        }
        for (ssize_t done = 0; done < n;) {
            const ssize_t w = write(pipeFds[1], buffer + done, (size_t)(n - done));
            if (w <= 0) {
                fail("extract archive (tar/xz)");
            }
            done += w;
        }
        left -= (uint64_t)n;
    }
    close(pipeFds[1]);
    int status = 0;
    if (waitpid(child, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        errno = 0;
        fail("extract archive (tar/xz)");
    }
}

int main(int argc, char** argv) {
    (void)argc;
    const int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        fail("open own file");
    }
    const off_t size = lseek(fd, 0, SEEK_END);
    unsigned char trailer[kTrailerSize];
    if (size < kTrailerSize || pread(fd, trailer, kTrailerSize, size - kTrailerSize) != kTrailerSize ||
        memcmp(trailer, kMagic, sizeof kMagic) != 0) {
        errno = 0;
        fail("file is incomplete (archive missing)");
    }
    const uint64_t offset = readU64(trailer + 8);
    const uint64_t length = readU64(trailer + 16);
    char sum[25];
    memcpy(sum, trailer + 24, 24);
    sum[24] = '\0';

    const char* cacheBase = getenv("XDG_CACHE_HOME");
    const char* home = getenv("HOME");
    char cache[PATH_MAX];
    if (cacheBase && *cacheBase) {
        format(cache, sizeof cache, "%s/%s/portable", cacheBase, ZEN_EXE);
    } else if (home && *home) {
        format(cache, sizeof cache, "%s/.cache/%s/portable", home, ZEN_EXE);
    } else {
        errno = 0;
        fail("neither XDG_CACHE_HOME nor HOME is set");
    }
    char dir[PATH_MAX];
    char exe[PATH_MAX];
    format(dir, sizeof dir, "%s/%s-%s", cache, ZEN_VERSION, sum);
    format(exe, sizeof exe, "%s/bin/%s", dir, ZEN_EXE);

    if (!isExecutable(exe)) {
        makeDirs(cache);
        char tmp[PATH_MAX];
        format(tmp, sizeof tmp, "%s/.extract.XXXXXX", cache);
        if (!mkdtemp(tmp)) {
            fail("create temporary directory");
        }
        extract(fd, offset, length, tmp);
        // A second process started at the same time may already have finished.
        if (rename(tmp, dir) != 0) {
            char cmd[PATH_MAX + 16];
            format(cmd, sizeof cmd, "rm -rf '%s'", tmp);
            if (system(cmd) != 0) {
                // cleanup is not critical
            }
        }
        if (!isExecutable(exe)) {
            fail("extracted program is missing");
        }
    }
    close(fd);

    // Use the bundled Qt libraries and plugins before those of the system.
    char libs[PATH_MAX * 2];
    const char* oldLibs = getenv("LD_LIBRARY_PATH");
    if (oldLibs && *oldLibs) {
        format(libs, sizeof libs, "%s/lib:%s", dir, oldLibs);
    } else {
        format(libs, sizeof libs, "%s/lib", dir);
    }
    char plugins[PATH_MAX];
    format(plugins, sizeof plugins, "%s/plugins", dir);
    setenv("LD_LIBRARY_PATH", libs, 1);
    setenv("QT_PLUGIN_PATH", plugins, 1);
    // Path of this file: for "Register with system" (start menu, file associations) and diagnostics.
    char self[PATH_MAX];
    if (realpath("/proc/self/exe", self)) {
        setenv("ZEN_PORTABLE_FILE", self, 1);
    }

    argv[0] = exe;
    execv(exe, argv);
    fail("run program");
    return 1;
}
