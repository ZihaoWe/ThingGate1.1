#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <errno.h>
#endif

int platform_is_directory(const char *path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

void platform_sleep_ms(unsigned int ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec delay = {ms / 1000, (long)(ms % 1000) * 1000000L};
    while (nanosleep(&delay, &delay) < 0 && errno == EINTR) {}
#endif
}

uint64_t platform_tick_ms(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

void platform_time_text(char *out, size_t size) {
#ifdef _WIN32
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(out, size, "%04d-%02d-%02d %02d:%02d:%02d.%03d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
#else
    struct timespec ts;
    struct tm tm;
    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);
    char seconds[24];
    strftime(seconds, sizeof(seconds), "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(out, size, "%s.%03ld", seconds, ts.tv_nsec / 1000000L);
#endif
}

int platform_cpu_count(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return (int)info.dwNumberOfProcessors;
#else
    long count = sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? (int)count : 1;
#endif
}

void platform_read_timeout(SOCKET fd, unsigned int ms) {
#ifdef _WIN32
    DWORD timeout = ms;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));
#else
    struct timeval timeout = {ms / 1000, (long)(ms % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
}

void platform_str_copy(char *dst, size_t size, const char *src) {
    if (!size) return;
    size_t len = strlen(src);
    if (len >= size) len = size - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

int platform_str_append(char *dst, size_t size, const char *src) {
    size_t used = strlen(dst), len = strlen(src);
    if (used >= size || len >= size - used) return -1;
    memcpy(dst + used, src, len + 1);
    return 0;
}

void platform_str_lower(char *text) {
    for (; *text; ++text) *text = (char)tolower((unsigned char)*text);
}

struct platform_dir {
#ifdef _WIN32
    HANDLE handle;
    WIN32_FIND_DATAA entry;
    int first;
#else
    DIR *handle;
#endif
};

platform_dir *platform_dir_open(const char *path) {
    platform_dir *dir = calloc(1, sizeof(*dir));
    if (!dir) return NULL;
#ifdef _WIN32
    char pattern[1024];
    if (snprintf(pattern, sizeof(pattern), "%s/*", path) >= (int)sizeof(pattern)) {
        free(dir);
        return NULL;
    }
    dir->handle = FindFirstFileA(pattern, &dir->entry);
    if (dir->handle == INVALID_HANDLE_VALUE) { free(dir); return NULL; }
    dir->first = 1;
#else
    dir->handle = opendir(path);
    if (!dir->handle) { free(dir); return NULL; }
#endif
    return dir;
}

const char *platform_dir_next_json(platform_dir *dir) {
    for (;;) {
#ifdef _WIN32
        if (!dir->first && !FindNextFileA(dir->handle, &dir->entry)) return NULL;
        dir->first = 0;
        if (dir->entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const char *name = dir->entry.cFileName;
#else
        struct dirent *entry = readdir(dir->handle);
        if (!entry) return NULL;
        const char *name = entry->d_name;
#endif
        size_t len = strlen(name);
        if (len > 5 && strcmp(name + len - 5, ".json") == 0) return name;
    }
}

void platform_dir_close(platform_dir *dir) {
#ifdef _WIN32
    FindClose(dir->handle);
#else
    closedir(dir->handle);
#endif
    free(dir);
}
