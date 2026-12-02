/* Finestre nascoste e code di messaggi (USER32), quanto basta per i driver che creano una
 * finestra invisibile per ricevere notifiche di alimentazione e di sessione. */
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include "internal.h"

typedef __winfnc intptr_t (*WNDPROC_)(void *hwnd, UINT msg, uintptr_t wp, intptr_t lp);

typedef struct {
    UINT cbSize, style;
    WNDPROC_ lpfnWndProc;
    int cbClsExtra, cbWndExtra;
    HANDLE hInstance, hIcon, hCursor, hbrBackground;
    const char16_t *lpszMenuName, *lpszClassName;
    HANDLE hIconSm;
} WNDCLASSEXW_;

typedef struct { void *hwnd; UINT message; uintptr_t wParam; intptr_t lParam; DWORD time; int32_t ptx, pty; DWORD priv; } MSG_;

struct wclass { char *name; WNDPROC_ proc; struct wclass *next; };
struct msgq;
struct window { WNDPROC_ proc; intptr_t longs[8]; struct msgq *q; char *cls; };

struct qmsg { MSG_ m; struct qmsg *next; };
struct msgq { pthread_mutex_t lock; pthread_cond_t cond; struct qmsg *head, *tail; };

static pthread_mutex_t cls_lock = PTHREAD_MUTEX_INITIALIZER;
static struct wclass *classes;
static __thread struct msgq *my_q;

static struct msgq *thread_queue(void) {
    if(!my_q) {
        my_q = calloc(1, sizeof(*my_q));
        pthread_mutex_init(&my_q->lock, NULL);
        pthread_cond_init(&my_q->cond, NULL);
    }
    return my_q;
}

static void q_post(struct msgq *q, void *hwnd, UINT msg, uintptr_t wp, intptr_t lp) {
    struct qmsg *m = calloc(1, sizeof(*m));
    m->m = (MSG_) {.hwnd = hwnd, .message = msg, .wParam = wp, .lParam = lp};
    pthread_mutex_lock(&q->lock);
    if(q->tail) q->tail->next = m; else q->head = m;
    q->tail = m;
    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->lock);
}

static bool q_take(struct msgq *q, MSG_ *out, bool wait, bool remove) {
    pthread_mutex_lock(&q->lock);
    while(!q->head && wait) pthread_cond_wait(&q->cond, &q->lock);
    struct qmsg *m = q->head;
    if(m) {
        *out = m->m;
        if(remove) {
            q->head = m->next;
            if(!q->head) q->tail = NULL;
            free(m);
        }
    }
    pthread_mutex_unlock(&q->lock);
    return m != NULL;
}

__winfnc uint16_t RegisterClassExW(const WNDCLASSEXW_ *wc) {
    struct wclass *c = calloc(1, sizeof(*c));
    c->name = winstr_to_str(wc->lpszClassName);
    c->proc = wc->lpfnWndProc;
    pthread_mutex_lock(&cls_lock);
    c->next = classes;
    classes = c;
    pthread_mutex_unlock(&cls_lock);
    log_debug("[user32] RegisterClassExW(%s)", c->name);
    return 0xC001;
}
WINAPI(RegisterClassExW)

__winfnc BOOL UnregisterClassW(const char16_t *name, HANDLE inst) { return TRUE; }
WINAPI(UnregisterClassW)

#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_NCCREATE 0x0081
#define WM_QUIT 0x0012

typedef struct {
    void *lpCreateParams;
    HANDLE hInstance, hMenu, hwndParent;
    int cy, cx, y, x;
    LONG style;
    const char16_t *lpszName, *lpszClass;
    DWORD dwExStyle;
} CREATESTRUCTW_;

__winfnc void *CreateWindowExW(DWORD ex_style, const char16_t *cls, const char16_t *title, DWORD style, int x, int y, int w, int h,
                                void *parent, HANDLE menu, HANDLE inst, void *param) {
    char *cname = ((uintptr_t) cls >> 16) ? winstr_to_str(cls) : strdup("#atom");
    struct wclass *c = NULL;
    pthread_mutex_lock(&cls_lock);
    for(struct wclass *k = classes; k; k = k->next) if(strcmp(k->name, cname) == 0 || !strcmp(cname, "#atom")) { c = k; break; }
    pthread_mutex_unlock(&cls_lock);
    if(!c) { log_warn("[user32] CreateWindowExW: classe %s sconosciuta", cname); free(cname); return NULL; }

    struct window *win = calloc(1, sizeof(*win));
    win->proc = c->proc;
    win->q = thread_queue();
    win->cls = cname;
    HANDLE hwnd = winhandle_create(win, NULL);
    log_debug("[user32] CreateWindowExW(%s) -> %p", cname, hwnd);

    CREATESTRUCTW_ cs = {.lpCreateParams = param, .hInstance = inst, .hwndParent = parent, .style = style, .lpszName = title, .lpszClass = cls, .dwExStyle = ex_style};
    if(win->proc) {
        win->proc(hwnd, WM_NCCREATE, 0, (intptr_t) &cs);
        win->proc(hwnd, WM_CREATE, 0, (intptr_t) &cs);
    }
    return hwnd;
}
WINAPI(CreateWindowExW)

__winfnc BOOL DestroyWindow(HANDLE hwnd) {
    struct window *w = hwnd->data;
    if(w->proc) w->proc(hwnd, WM_DESTROY, 0, 0);
    return TRUE;
}
WINAPI(DestroyWindow)

__winfnc intptr_t DefWindowProcW(void *hwnd, UINT msg, uintptr_t wp, intptr_t lp) { return msg == WM_NCCREATE ? 1 : 0; }
WINAPI(DefWindowProcW)

__winfnc intptr_t CallWindowProcW(WNDPROC_ proc, void *hwnd, UINT msg, uintptr_t wp, intptr_t lp) { return proc(hwnd, msg, wp, lp); }
WINAPI(CallWindowProcW)

__winfnc intptr_t SetWindowLongPtrW(HANDLE hwnd, int idx, intptr_t val) {
    struct window *w = hwnd->data;
    int i = idx < 0 ? -idx : idx + 4;
    if(i >= 8) i = 7;
    intptr_t old = w->longs[i];
    w->longs[i] = val;
    if(idx == -4 /* GWLP_WNDPROC */) w->proc = (WNDPROC_) val;
    return old;
}
WINAPI(SetWindowLongPtrW)

__winfnc intptr_t GetWindowLongPtrW(HANDLE hwnd, int idx) {
    struct window *w = hwnd->data;
    int i = idx < 0 ? -idx : idx + 4;
    if(i >= 8) i = 7;
    return w->longs[i];
}
WINAPI(GetWindowLongPtrW)

__winfnc void *FindWindowW(const char16_t *cls, const char16_t *title) { return NULL; }
WINAPI(FindWindowW)

__winfnc BOOL PostMessageW(HANDLE hwnd, UINT msg, uintptr_t wp, intptr_t lp) {
    struct msgq *q = hwnd ? ((struct window *) hwnd->data)->q : thread_queue();
    q_post(q, hwnd, msg, wp, lp);
    return TRUE;
}
WINAPI(PostMessageW)

/* I thread di Windows sono identificati da un id: qui tutti i messaggi di thread finiscono
 * nella coda della prima finestra creata, che è quella del thread dei messaggi del driver. */
static struct msgq *first_window_q(void) {
    return my_q;
}
__winfnc BOOL PostThreadMessageW(DWORD tid, UINT msg, uintptr_t wp, intptr_t lp) {
    log_debug("[user32] PostThreadMessageW(tid=%u, msg=0x%x)", tid, msg);
    struct msgq *q = first_window_q();
    if(!q) return FALSE;
    q_post(q, NULL, msg, wp, lp);
    return TRUE;
}
WINAPI(PostThreadMessageW)

__winfnc void PostQuitMessage(int code) { q_post(thread_queue(), NULL, WM_QUIT, code, 0); }
WINAPI(PostQuitMessage)

__winfnc BOOL GetMessageW(MSG_ *msg, void *hwnd, UINT min, UINT max) {
    q_take(thread_queue(), msg, true, true);
    return msg->message != WM_QUIT;
}
WINAPI(GetMessageW)

#define PM_REMOVE 1
__winfnc BOOL PeekMessageW(MSG_ *msg, void *hwnd, UINT min, UINT max, UINT flags) {
    return q_take(thread_queue(), msg, false, (flags & PM_REMOVE) != 0);
}
WINAPI(PeekMessageW)

__winfnc BOOL TranslateMessage(const MSG_ *msg) { return FALSE; }
WINAPI(TranslateMessage)

__winfnc intptr_t DispatchMessageW(const MSG_ *msg) {
    if(!msg->hwnd) return 0;
    struct window *w = ((HANDLE) msg->hwnd)->data;
    return w->proc ? w->proc(msg->hwnd, msg->message, msg->wParam, msg->lParam) : 0;
}
WINAPI(DispatchMessageW)

__winfnc void *BeginPaint(void *hwnd, void *ps) { return NULL; }
WINAPI(BeginPaint)
__winfnc BOOL EndPaint(void *hwnd, const void *ps) { return TRUE; }
WINAPI(EndPaint)

/* --- notifiche di alimentazione e di sessione --------------------------------------- */
__winfnc HANDLE RegisterPowerSettingNotification(HANDLE recipient, const void *guid, DWORD flags) {
    log_debug("[user32] RegisterPowerSettingNotification");
    return winhandle_create(NULL, NULL);
}
WINAPI(RegisterPowerSettingNotification)
__winfnc BOOL UnregisterPowerSettingNotification(HANDLE h) { return TRUE; }
WINAPI(UnregisterPowerSettingNotification)

__winfnc BOOL WTSRegisterSessionNotification(void *hwnd, DWORD flags) { log_debug("[user32] WTSRegisterSessionNotification"); return TRUE; }
WINAPI(WTSRegisterSessionNotification)
__winfnc BOOL WTSUnRegisterSessionNotification(void *hwnd) { return TRUE; }
WINAPI(WTSUnRegisterSessionNotification)

__winfnc BOOL WTSQuerySessionInformationW(HANDLE server, DWORD session, int cls, char16_t **buf, DWORD *bytes) {
    /* WTSUserName = 5, WTSConnectState = 8 */
    log_debug("[user32] WTSQuerySessionInformationW(session=%u, classe=%d)", session, cls);
    if(cls == 8) {
        int *st = malloc(sizeof(int));
        *st = 0; /* WTSActive */
        *buf = (char16_t *) st;
        *bytes = sizeof(int);
        return TRUE;
    }
    *buf = winstr_from_str(cls == 5 ? "utente" : "");
    *bytes = (winstr_len(*buf) + 1) * 2;
    return TRUE;
}
WINAPI(WTSQuerySessionInformationW)
__winfnc void WTSFreeMemory(void *p) { free(p); }
WINAPI(WTSFreeMemory)
