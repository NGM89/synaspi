/* Mutex e semafori Windows (anche con nome), compatibili con WaitForSingleObject. */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include "internal.h"

#define ERROR_ALREADY_EXISTS 183
#define ERROR_TOO_MANY_POSTS 298

struct win_sem {
    struct win_sync_object sync_obj;
    struct win_sem *next;
    HANDLE handle;
    char *name;
    bool is_mutex;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    long count, max;               /* semaforo */
    pthread_t owner;               /* mutex */
    int recursion;
};

static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;
static struct win_sem *list_head;

static DWORD sem_wait(struct win_sem *s, DWORD timeout) {
    DWORD res = 0;
    log_debug("[sync] attesa su %s %s (timeout %d)", s->is_mutex ? "mutex" : "semaforo", s->name ? s->name : "-", (int) timeout);
    struct timespec ts;
    if(timeout != INFINITE) win_abs_timeout(&ts, timeout);
    pthread_mutex_lock(&s->lock);
    for(;;) {
        if(s->is_mutex) {
            if(s->recursion == 0 || pthread_equal(s->owner, pthread_self())) {
                s->owner = pthread_self();
                s->recursion++;
                break;
            }
        } else if(s->count > 0) {
            s->count--;
            break;
        }
        int err = timeout == INFINITE ? pthread_cond_wait(&s->cond, &s->lock) : pthread_cond_timedwait(&s->cond, &s->lock, &ts);
        if(err == ETIMEDOUT) { res = WAIT_TIMEOUT; break; }
    }
    pthread_mutex_unlock(&s->lock);
    return res;
}

static void sem_destr(struct win_sem *s) {
    pthread_mutex_lock(&list_lock);
    for(struct win_sem **p = &list_head; *p; p = &(*p)->next)
        if(*p == s) { *p = s->next; break; }
    pthread_mutex_unlock(&list_lock);
    free(s->name);
    free(s);
}

static struct win_sem *find_named(const char *name, bool is_mutex) {
    if(!name) return NULL;
    for(struct win_sem *s = list_head; s; s = s->next)
        if(s->name && s->is_mutex == is_mutex && strcmp(s->name, name) == 0) return s;
    return NULL;
}

static HANDLE create(const char *name, bool is_mutex, long initial, long max, bool owned) {
    log_debug("[sync] Create%s(%s, iniziale=%ld, max=%ld, owned=%d)", is_mutex ? "Mutex" : "Semaphore", name ? name : "-", initial, max, owned);
    pthread_mutex_lock(&list_lock);
    struct win_sem *s = find_named(name, is_mutex);
    if(s) {
        pthread_mutex_unlock(&list_lock);
        winerr_set_code(ERROR_ALREADY_EXISTS);
        return s->handle;
    }
    s = calloc(1, sizeof(*s));
    s->sync_obj.wait_fnc = (win_sync_obj_wait_fnc *) sem_wait;
    s->name = name ? strdup(name) : NULL;
    s->is_mutex = is_mutex;
    s->count = initial;
    s->max = max;
    if(owned) { s->owner = pthread_self(); s->recursion = 1; }
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);
    s->handle = winhandle_create(s, (winhandle_destr_fnc *) sem_destr);
    s->next = list_head;
    list_head = s;
    pthread_mutex_unlock(&list_lock);
    winerr_set_code(0);
    return s->handle;
}

__winfnc HANDLE CreateMutexA(void *attrs, BOOL owned, const char *name) { return create(name, true, 0, 0, owned); }
WINAPI(CreateMutexA)

__winfnc BOOL ReleaseMutex(HANDLE h) {
    struct win_sem *s = h->data;
    pthread_mutex_lock(&s->lock);
    if(s->recursion > 0) s->recursion--;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return TRUE;
}
WINAPI(ReleaseMutex)

__winfnc HANDLE CreateSemaphoreA(void *attrs, LONG initial, LONG max, const char *name) { return create(name, false, initial, max, false); }
WINAPI(CreateSemaphoreA)

__winfnc HANDLE OpenSemaphoreA(DWORD access, BOOL inherit, const char *name) {
    log_debug("[sync] OpenSemaphore(%s)", name);
    pthread_mutex_lock(&list_lock);
    struct win_sem *s = find_named(name, false);
    pthread_mutex_unlock(&list_lock);
    if(!s) { winerr_set_code(2); return NULL; }
    return s->handle;
}
WINAPI(OpenSemaphoreA)

__winfnc BOOL ReleaseSemaphore(HANDLE h, LONG count, LONG *prev) {
    struct win_sem *s = h->data;
    pthread_mutex_lock(&s->lock);
    if(prev) *prev = s->count;
    if(s->count + count > s->max) {
        pthread_mutex_unlock(&s->lock);
        winerr_set_code(ERROR_TOO_MANY_POSTS);
        return FALSE;
    }
    s->count += count;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return TRUE;
}
WINAPI(ReleaseSemaphore)
