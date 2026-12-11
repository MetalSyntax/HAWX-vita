#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "log.h"

static SceUID log_fd = -1;

void log_open(const char *path) {
    log_fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
}

#define LOG_BUF_SZ 16384
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static char log_buf[LOG_BUF_SZ];
static int log_buf_len = 0;
static unsigned long long last_flush_ms = 0;
static char last_body[1024];
static unsigned long long last_ts;
static int repeats;

static void flush_locked(void) {
    if (log_fd >= 0 && log_buf_len > 0) {
        sceIoWrite(log_fd, log_buf, log_buf_len);
        log_buf_len = 0;
        last_flush_ms = sceKernelGetProcessTimeWide() / 1000;
    }
}

static void append_locked(const char *s, int len, int force_flush) {
    if (len <= 0)
        return;
    if (log_buf_len + len >= LOG_BUF_SZ)
        flush_locked();
    if (len >= LOG_BUF_SZ) {
        if (log_fd >= 0)
            sceIoWrite(log_fd, s, len);
        return;
    }
    memcpy(log_buf + log_buf_len, s, len);
    log_buf_len += len;
    if (force_flush) {
        flush_locked();
    } else {
        unsigned long long now = sceKernelGetProcessTimeWide() / 1000;
        if (now - last_flush_ms >= 1000)
            flush_locked();
    }
}

static void vlog(const char *tag, const char *fmt, va_list ap) {
    char body[1024], line[1100];
    int n = snprintf(body, sizeof(body), "%s ", tag);
    vsnprintf(body + n, sizeof(body) - n, fmt, ap);

    /* Evitar cuellos de botella de 15+ segundos por miles de líneas repetitivas en carga */
    int noisy = (tag[0] == 'I' && strstr(body, "can't find target") != NULL);

    pthread_mutex_lock(&log_lock);
    if (repeats && !strcmp(body, last_body)) {
        repeats++;
    } else {
        if (repeats > 1) {
            int rn = snprintf(line, sizeof(line), "[%llu] %s (x%d)\n", last_ts, last_body, repeats);
            append_locked(line, rn, 0);
        }
        repeats = 1;
        last_ts = sceKernelGetProcessTimeWide() / 1000;
        snprintf(last_body, sizeof(last_body), "%s", body);
        if (!noisy) {
            n = snprintf(line, sizeof(line), "[%llu] %s\n", last_ts, body);
            sceClibPrintf("%s", line);
            append_locked(line, n, tag[0] != 'I');
        }
    }
    pthread_mutex_unlock(&log_lock);
}

void l_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog("I", fmt, ap);
    va_end(ap);
}

void l_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog("E", fmt, ap);
    va_end(ap);
}

void fatal_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog("FATAL", fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&log_lock);
    flush_locked();
    pthread_mutex_unlock(&log_lock);
    sceKernelDelayThread(3 * 1000 * 1000);
    sceKernelExitProcess(0);
    while (1) {}
}
