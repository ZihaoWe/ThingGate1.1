#ifndef IOT_PLATFORM_H
#define IOT_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SRWLOCK platform_mutex;
typedef CONDITION_VARIABLE platform_cond;
typedef volatile LONG platform_atomic;
#define PLATFORM_MUTEX_INITIALIZER SRWLOCK_INIT
static inline void platform_mutex_init(platform_mutex *m) { InitializeSRWLock(m); }
static inline void platform_mutex_lock(platform_mutex *m) { AcquireSRWLockExclusive(m); }
static inline void platform_mutex_unlock(platform_mutex *m) { ReleaseSRWLockExclusive(m); }
static inline void platform_cond_init(platform_cond *c) { InitializeConditionVariable(c); }
static inline void platform_cond_wait(platform_cond *c, platform_mutex *m) {
    SleepConditionVariableSRW(c, m, INFINITE, 0);
}
static inline void platform_cond_signal(platform_cond *c) { WakeConditionVariable(c); }
static inline long platform_atomic_add(platform_atomic *v, long n) { return InterlockedExchangeAdd(v, n); }
static inline long platform_atomic_load(platform_atomic *v) { return InterlockedCompareExchange(v, 0, 0); }
static inline void platform_atomic_store(platform_atomic *v, long n) { InterlockedExchange(v, n); }
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <pthread.h>
#include <stdatomic.h>
/* Keep the existing public socket signatures shared with the Winsock backend. */
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
typedef pthread_mutex_t platform_mutex;
typedef pthread_cond_t platform_cond;
typedef _Atomic long platform_atomic;
#define PLATFORM_MUTEX_INITIALIZER PTHREAD_MUTEX_INITIALIZER
static inline void platform_mutex_init(platform_mutex *m) { pthread_mutex_init(m, NULL); }
static inline void platform_mutex_lock(platform_mutex *m) { pthread_mutex_lock(m); }
static inline void platform_mutex_unlock(platform_mutex *m) { pthread_mutex_unlock(m); }
static inline void platform_cond_init(platform_cond *c) { pthread_cond_init(c, NULL); }
static inline void platform_cond_wait(platform_cond *c, platform_mutex *m) { pthread_cond_wait(c, m); }
static inline void platform_cond_signal(platform_cond *c) { pthread_cond_signal(c); }
static inline long platform_atomic_add(platform_atomic *v, long n) { return atomic_fetch_add(v, n); }
static inline long platform_atomic_load(platform_atomic *v) { return atomic_load(v); }
static inline void platform_atomic_store(platform_atomic *v, long n) { atomic_store(v, n); }
#endif

int platform_is_directory(const char *path);
void platform_sleep_ms(unsigned int ms);
uint64_t platform_tick_ms(void);
void platform_time_text(char *out, size_t size);
int platform_cpu_count(void);
void platform_read_timeout(SOCKET fd, unsigned int ms);
void platform_str_copy(char *dst, size_t size, const char *src);
int platform_str_append(char *dst, size_t size, const char *src);
void platform_str_lower(char *text);

typedef struct platform_dir platform_dir;
platform_dir *platform_dir_open(const char *path);
/* Returns JSON file names, without the directory prefix, or NULL at end. */
const char *platform_dir_next_json(platform_dir *dir);
void platform_dir_close(platform_dir *dir);

#endif
