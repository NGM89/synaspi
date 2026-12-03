/* Memorie WDF, richieste di I/O, liste di risorse e target remoti. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <tudor/log.h>
#include "winapi/api.h"
#include "umdf/umdf.h"

void hexdump(const char *prefix, const void *buf, size_t size) {
    const uint8_t *b = buf;
    char line[3 * 32 + 1];
    for(size_t off = 0; off < size; off += 32) {
        int n = 0;
        for(size_t i = off; i < size && i < off + 32; i++) n += sprintf(line + n, "%02x ", b[i]);
        log_info("%s %04zx: %s", prefix, off, line);
    }
    if(!size) log_info("%s (vuoto)", prefix);
}

/* --- IWDFMemory --------------------------------------------------------------- */
struct wdfmem { uint8_t *buf; size_t size; };

static __winfnc uint32_t mem_copy_to(struct com_view *v, ULONG_PTR off, void *dst, SIZE_T n) {
    struct wdfmem *m = v->obj->data;
    if(off + n > m->size) return E_INVALIDARG;
    memcpy(dst, m->buf + off, n);
    return S_OK;
}
static __winfnc uint32_t mem_copy_from(struct com_view *v, ULONG_PTR off, const void *src, SIZE_T n) {
    struct wdfmem *m = v->obj->data;
    if(off + n > m->size) return E_INVALIDARG;
    memcpy(m->buf + off, src, n);
    return S_OK;
}
static __winfnc uint32_t mem_copy_from_mem(struct com_view *v, struct com_view *src, WDFMEMORY_OFFSET *o) {
    struct wdfmem *m = v->obj->data, *s = src->obj->data;
    size_t off = o ? o->BufferOffset : 0, len = o ? o->BufferLength : s->size;
    if(off + len > s->size || len > m->size) return E_INVALIDARG;
    memcpy(m->buf, s->buf + off, len);
    return S_OK;
}
static __winfnc SIZE_T mem_get_size(struct com_view *v) { return ((struct wdfmem *) v->obj->data)->size; }
static __winfnc void mem_set_buffer(struct com_view *v, void *buf, SIZE_T size) {
    struct wdfmem *m = v->obj->data;
    m->buf = buf;
    m->size = size;
}
static __winfnc void *mem_get_data(struct com_view *v, SIZE_T *size) {
    struct wdfmem *m = v->obj->data;
    if(size) *size = m->size;
    return m->buf;
}

static const struct com_method_impl mem_impls[] = {
    {"CopyToBuffer", mem_copy_to},
    {"CopyFromBuffer", mem_copy_from},
    {"CopyFromMemory", mem_copy_from_mem},
    {"GetSize", mem_get_size},
    {"SetBuffer", mem_set_buffer},
    {"GetDataBuffer", mem_get_data},
    {NULL, NULL}
};

struct com_view *umdf_create_memory(void *buf, size_t size) {
    struct wdfmem *m = calloc(1, sizeof(*m));
    m->buf = buf ? buf : calloc(1, size ? size : 1);
    m->size = size;
    struct com_obj *o = com_obj_new("WdfMemory", m);
    return com_obj_add(o, "IWDFMemory", mem_impls);
}

static void *mem_ptr(struct com_view *v, WDFMEMORY_OFFSET *off, size_t *len) {
    if(!v) { *len = 0; return NULL; }
    struct wdfmem *m = v->obj->data;
    size_t o = off ? off->BufferOffset : 0;
    *len = off && off->BufferLength ? off->BufferLength : m->size - o;
    return m->buf + o;
}

/* --- liste di risorse ------------------------------------------------------------- */
struct reslist { CM_PARTIAL_RESOURCE_DESCRIPTOR *descs; int count; };
static __winfnc ULONG rl_count(struct com_view *v) { log_debug("[UMDF] %s::GetCount", v->obj->name); return ((struct reslist *) v->obj->data)->count; }
static __winfnc CM_PARTIAL_RESOURCE_DESCRIPTOR *rl_get(struct com_view *v, ULONG i) {
    struct reslist *r = v->obj->data;
    log_debug("[UMDF] %s::GetDescriptor(%u)", v->obj->name, i);
    return i < (ULONG) r->count ? &r->descs[i] : NULL;
}
static const struct com_method_impl reslist_impls[] = {{"GetCount", rl_count}, {"GetDescriptor", rl_get}, {NULL, NULL}};

struct com_view *umdf_create_resource_list(const char *name, CM_PARTIAL_RESOURCE_DESCRIPTOR *descs, int count) {
    struct reslist *r = calloc(1, sizeof(*r));
    r->descs = descs;
    r->count = count;
    struct com_obj *o = com_obj_new(name, r);
    return com_obj_add(o, "IWDFCmResourceList", reslist_impls);
}

/* --- IWDFIoRequest ----------------------------------------------------------------- */
enum { REQ_NONE, REQ_READ, REQ_WRITE, REQ_IOCTL };
struct wdfreq {
    int type;
    ULONG ioctl;
    struct com_view *in_mem, *out_mem;
    WDFMEMORY_OFFSET in_off, out_off;
    bool has_in_off, has_out_off;
    void *completion_cb, *completion_ctx;
    uint32_t status;
    size_t info;
    struct com_view *view, *params;
    struct com_view *target;
    /* richieste in arrivo (dal "servizio biometrico" verso il driver) */
    bool completed;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    /* annullamento (IWDFIoRequest::MarkCancelable / IRequestCallbackCancel::OnCancel) */
    void *cancel_cb;
    bool canceled, cancel_called;
};

/* richieste in arrivo ancora in attesa (per poterle annullare) */
#define MAX_PENDING 16
static struct wdfreq *pending[MAX_PENDING];
static pthread_mutex_t pending_lock = PTHREAD_MUTEX_INITIALIZER;
typedef __winfnc void (*on_cancel_fn)(void *self, void *req);

static __winfnc uint32_t cp_status(struct com_view *v) { return ((struct wdfreq *) v->obj->data)->status; }
static __winfnc ULONG_PTR cp_info(struct com_view *v) { return ((struct wdfreq *) v->obj->data)->info; }
static __winfnc int cp_type(struct com_view *v) {
    int t = ((struct wdfreq *) v->obj->data)->type;
    return t == REQ_READ ? 3 : t == REQ_WRITE ? 4 : 9; /* WdfRequestRead / Write / DeviceIoControl */
}
static __winfnc void cp_ioctl_params(struct com_view *v, ULONG *code, void **in, SIZE_T *in_off, void **out, SIZE_T *out_off, SIZE_T *out_bytes) {
    struct wdfreq *r = v->obj->data;
    if(code) *code = r->ioctl;
    if(in) *in = r->in_mem;
    if(in_off) *in_off = r->in_off.BufferOffset;
    if(out) *out = r->out_mem;
    if(out_off) *out_off = r->out_off.BufferOffset;
    if(out_bytes) *out_bytes = r->info;
}
static const struct com_method_impl params_impls[] = {
    {"GetCompletionStatus", cp_status},
    {"GetInformation", cp_info},
    {"GetCompletedRequestType", cp_type},
    {NULL, NULL}
};
static const struct com_method_impl ioparams_impls[] = {
    {"GetCompletionStatus", cp_status},
    {"GetInformation", cp_info},
    {"GetCompletedRequestType", cp_type},
    {"GetIoctlParameters", cp_ioctl_params},
    {NULL, NULL}
};

static __winfnc void req_set_completion(struct com_view *v, void *cb, void *ctx) {
    struct wdfreq *r = v->obj->data;
    r->completion_cb = cb;
    r->completion_ctx = ctx;
}
static __winfnc void req_get_params(struct com_view *v, void **out) { *out = ((struct wdfreq *) v->obj->data)->params; }
static __winfnc void req_reuse(struct com_view *v, uint32_t hr) {
    struct wdfreq *r = v->obj->data;
    r->status = hr;
    r->info = 0;
    r->type = REQ_NONE;
}
static __winfnc uint32_t req_get_status(struct com_view *v) { return ((struct wdfreq *) v->obj->data)->status; }
static void req_mark_completed(struct wdfreq *r) {
    pthread_mutex_lock(&r->lock);
    r->completed = true;
    pthread_cond_broadcast(&r->cond);
    pthread_mutex_unlock(&r->lock);
}
static __winfnc void req_complete(struct com_view *v, uint32_t hr) {
    struct wdfreq *r = v->obj->data;
    r->status = hr;
    req_mark_completed(r);
}
static __winfnc void req_complete_info(struct com_view *v, uint32_t hr, SIZE_T info) {
    struct wdfreq *r = v->obj->data;
    r->status = hr;
    r->info = info;
    req_mark_completed(r);
}
static __winfnc int req_get_type(struct com_view *v) { return ((struct wdfreq *) v->obj->data)->type == REQ_IOCTL ? 5 : 0; }
static __winfnc void req_ioctl_params(struct com_view *v, ULONG *code, SIZE_T *in_size, SIZE_T *out_size) {
    struct wdfreq *r = v->obj->data;
    size_t a = 0, b = 0;
    mem_ptr(r->in_mem, NULL, &a);
    mem_ptr(r->out_mem, NULL, &b);
    if(code) *code = r->ioctl;
    if(in_size) *in_size = a;
    if(out_size) *out_size = b;
}
static __winfnc void req_get_in_mem(struct com_view *v, void **out) { *out = ((struct wdfreq *) v->obj->data)->in_mem; }
static __winfnc void req_get_out_mem(struct com_view *v, void **out) { *out = ((struct wdfreq *) v->obj->data)->out_mem; }
static __winfnc uint32_t req_retrieve_in_mem(struct com_view *v, void **out) { *out = ((struct wdfreq *) v->obj->data)->in_mem; return *out ? S_OK : E_FAIL; }
static __winfnc uint32_t req_retrieve_out_mem(struct com_view *v, void **out) { *out = ((struct wdfreq *) v->obj->data)->out_mem; return *out ? S_OK : E_FAIL; }
static __winfnc uint32_t req_retrieve_buf(struct com_view *mv, SIZE_T min, void **buf, SIZE_T *size) {
    size_t len = 0;
    void *p = mem_ptr(mv, NULL, &len);
    if(!p || len < min) return 0x80070057u;
    *buf = p;
    if(size) *size = len;
    return S_OK;
}
static __winfnc uint32_t req_retrieve_in_buf(struct com_view *v, SIZE_T min, void **buf, SIZE_T *size) { return req_retrieve_buf(((struct wdfreq *) v->obj->data)->in_mem, min, buf, size); }
static __winfnc uint32_t req_retrieve_out_buf(struct com_view *v, SIZE_T min, void **buf, SIZE_T *size) { return req_retrieve_buf(((struct wdfreq *) v->obj->data)->out_mem, min, buf, size); }
static __winfnc void req_mark_cancelable(struct com_view *v, void *cb) {
    struct wdfreq *r = v->obj->data;
    pthread_mutex_lock(&r->lock);
    bool now = r->canceled && !r->cancel_called;
    if(now) r->cancel_called = true; else r->cancel_cb = cb;
    pthread_mutex_unlock(&r->lock);
    log_debug("[UMDF] MarkCancelable%s", now ? " (già annullata: OnCancel subito)" : "");
    if(now && cb) ((on_cancel_fn) COM_VTBL(cb)[3])(cb, v);
}
static __winfnc uint32_t req_unmark_cancelable(struct com_view *v) {
    struct wdfreq *r = v->obj->data;
    pthread_mutex_lock(&r->lock);
    bool called = r->cancel_called;
    r->cancel_cb = NULL;
    pthread_mutex_unlock(&r->lock);
    return called ? 0x800703E3u /* HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED) */ : S_OK;
}
static __winfnc BOOL req_is_canceled(struct com_view *v) { return ((struct wdfreq *) v->obj->data)->canceled; }

/* annulla tutte le richieste in arrivo ancora pendenti: chiama l'OnCancel del driver */
int umdf_cancel_pending(void) {
    struct wdfreq *list[MAX_PENDING];
    int n = 0;
    log_debug("[UMDF] umdf_cancel_pending");
    pthread_mutex_lock(&pending_lock);
    for(int i = 0; i < MAX_PENDING; i++) if(pending[i]) list[n++] = pending[i];
    pthread_mutex_unlock(&pending_lock);
    int called = 0;
    for(int i = 0; i < n; i++) {
        struct wdfreq *r = list[i];
        pthread_mutex_lock(&r->lock);
        void *cb = NULL;
        if(!r->completed && !r->canceled) {
            r->canceled = true;
            if(r->cancel_cb && !r->cancel_called) { cb = r->cancel_cb; r->cancel_called = true; r->cancel_cb = NULL; }
        }
        pthread_mutex_unlock(&r->lock);
        log_info("[UMDF] annullo la richiesta IOCTL 0x%08x%s", r->ioctl, cb ? " (OnCancel del driver)" : " (non annullabile ora)");
        if(cb) { ((on_cancel_fn) COM_VTBL(cb)[3])(cb, r->view); called++; }
    }
    return called;
}
static __winfnc ULONG req_pid(struct com_view *v) { return 4242; }
static __winfnc uint32_t req_forward(struct com_view *v, struct com_view *queue) { log_debug("[UMDF] ForwardToIoQueue(%s)", queue->obj->name); return S_OK; }
static __winfnc void req_get_file(struct com_view *v, void **out) { *out = NULL; }
static __winfnc void req_set_info(struct com_view *v, ULONG_PTR info) { ((struct wdfreq *) v->obj->data)->info = info; }

typedef __winfnc void (*completion_fn)(void *self, void *req, void *target, void *params, void *ctx);
static void *completion_thread(void *arg) {
    struct wdfreq *r = arg;
    void *iotarget = com_obj_view(r->target->obj, "IWDFIoTarget");
    ((completion_fn) COM_VTBL(r->completion_cb)[3])(r->completion_cb, r->view, iotarget, r->params, r->completion_ctx);
    return NULL;
}

#define WDF_REQUEST_SEND_OPTION_SYNCHRONOUS 0x2
static __winfnc uint32_t req_send(struct com_view *v, struct com_view *target, ULONG flags, int64_t timeout) {
    struct wdfreq *r = v->obj->data;
    r->target = target;
    size_t in_len = 0, out_len = 0;
    void *in = mem_ptr(r->in_mem, r->has_in_off ? &r->in_off : NULL, &in_len);
    void *out = mem_ptr(r->out_mem, r->has_out_off ? &r->out_off : NULL, &out_len);

    ULONG code = r->type == REQ_IOCTL ? r->ioctl : r->type == REQ_WRITE ? UMDF_PSEUDO_WRITE : r->type == REQ_READ ? UMDF_PSEUDO_READ : 0;
    if(!code) {
        log_warn("[UMDF] Send di una richiesta di tipo %d non gestita", r->type);
        r->status = E_NOTIMPL;
    } else if(!umdf_target_backend) {
        r->status = E_FAIL;
    } else {
        r->info = 0;
        r->status = umdf_target_backend->ioctl(code, in, in_len, out, out_len, &r->info);
    }

    if(flags & WDF_REQUEST_SEND_OPTION_SYNCHRONOUS) return r->status;
    if(r->completion_cb) {
        pthread_t t;
        pthread_create(&t, NULL, completion_thread, r);
        pthread_detach(t);
    }
    return S_OK;
}

static const struct com_method_impl req_impls[] = {
    {"SetCompletionCallback", req_set_completion},
    {"GetCompletionParams", req_get_params},
    {"Send", req_send},
    {"Complete", req_complete},
    {"CompleteWithInformation", req_complete_info},
    {"SetInformation", req_set_info},
    {"GetType", req_get_type},
    {"GetDeviceIoControlParameters", req_ioctl_params},
    {"GetInputMemory", req_get_in_mem},
    {"GetOutputMemory", req_get_out_mem},
    {"MarkCancelable", req_mark_cancelable},
    {"UnmarkCancelable", req_unmark_cancelable},
    {"GetRequestorProcessId", req_pid},
    {"ForwardToIoQueue", req_forward},
    {"GetFileObject", req_get_file},
    {NULL, NULL}
};
static const struct com_method_impl req2_impls[] = {
    {"SetCompletionCallback", req_set_completion},
    {"GetCompletionParams", req_get_params},
    {"Send", req_send},
    {"Complete", req_complete},
    {"CompleteWithInformation", req_complete_info},
    {"SetInformation", req_set_info},
    {"Reuse", req_reuse},
    {"GetStatus", req_get_status},
    {"GetType", req_get_type},
    {"GetDeviceIoControlParameters", req_ioctl_params},
    {"GetInputMemory", req_get_in_mem},
    {"GetOutputMemory", req_get_out_mem},
    {"MarkCancelable", req_mark_cancelable},
    {"UnmarkCancelable", req_unmark_cancelable},
    {"GetRequestorProcessId", req_pid},
    {"ForwardToIoQueue", req_forward},
    {"GetFileObject", req_get_file},
    {"RetrieveInputMemory", req_retrieve_in_mem},
    {"RetrieveOutputMemory", req_retrieve_out_mem},
    {"RetrieveInputBuffer", req_retrieve_in_buf},
    {"RetrieveOutputBuffer", req_retrieve_out_buf},
    {"IsCanceled", req_is_canceled},
    {NULL, NULL}
};

struct com_view *umdf_create_request(void *cb) {
    struct wdfreq *r = calloc(1, sizeof(*r));
    struct com_obj *o = com_obj_new("WdfIoRequest", r);
    r->view = com_obj_add(o, "IWDFIoRequest", req_impls);
    com_obj_add(o, "IWDFIoRequest2", req2_impls);
    pthread_mutex_init(&r->lock, NULL);
    pthread_cond_init(&r->cond, NULL);
    struct com_obj *p = com_obj_new("WdfRequestCompletionParams", r);
    r->params = com_obj_add(p, "IWDFRequestCompletionParams", params_impls);
    com_obj_add(p, "IWDFIoRequestCompletionParams", ioparams_impls);
    return r->view;
}

/* --- IWDFRemoteTarget / IWDFIoTarget -------------------------------------------------- */
const struct umdf_target_backend *umdf_target_backend;

static __winfnc uint32_t rt_open_by_name(struct com_view *v, const char16_t *name, DWORD access, void *params) {
    char *n = winstr_to_str(name);
    log_info("[UMDF] RemoteTarget::OpenFileByName(%s, accesso=0x%x)", n, access);
    uint32_t hr = umdf_target_backend && umdf_target_backend->open ? umdf_target_backend->open(n) : E_FAIL;
    free(n);
    return hr;
}
static __winfnc uint32_t rt_close(struct com_view *v) { log_info("[UMDF] RemoteTarget::Close"); return S_OK; }
static __winfnc uint32_t rt_start(struct com_view *v) { return S_OK; }
static __winfnc uint32_t rt_stop(struct com_view *v, int action) { return S_OK; }
static __winfnc int rt_state(struct com_view *v) { return 1; /* WdfIoTargetStarted */ }

static __winfnc uint32_t rt_format_ioctl(struct com_view *v, struct com_view *req, ULONG code, void *file,
                                         struct com_view *in, WDFMEMORY_OFFSET *in_off, struct com_view *out, WDFMEMORY_OFFSET *out_off) {
    struct wdfreq *r = req->obj->data;
    r->type = REQ_IOCTL;
    r->ioctl = code;
    r->in_mem = in;
    r->out_mem = out;
    r->has_in_off = in_off != NULL;
    r->has_out_off = out_off != NULL;
    if(in_off) r->in_off = *in_off;
    if(out_off) r->out_off = *out_off;
    return S_OK;
}

static __winfnc uint32_t rt_format_rw(struct com_view *req, int type, struct com_view *mem, WDFMEMORY_OFFSET *off) {
    struct wdfreq *r = req->obj->data;
    r->type = type;
    r->in_mem = type == REQ_WRITE ? mem : NULL;
    r->out_mem = type == REQ_READ ? mem : NULL;
    r->has_in_off = r->has_out_off = false;
    if(off) {
        if(type == REQ_WRITE) { r->in_off = *off; r->has_in_off = true; }
        else { r->out_off = *off; r->has_out_off = true; }
    }
    return S_OK;
}
static __winfnc uint32_t rt_format_read(struct com_view *v, struct com_view *req, void *file, struct com_view *mem, WDFMEMORY_OFFSET *off, int64_t *dev_off) {
    return rt_format_rw(req, REQ_READ, mem, off);
}
static __winfnc uint32_t rt_format_write(struct com_view *v, struct com_view *req, void *file, struct com_view *mem, WDFMEMORY_OFFSET *off, int64_t *dev_off) {
    return rt_format_rw(req, REQ_WRITE, mem, off);
}

static const struct com_method_impl rt_impls[] = {
    {"FormatRequestForRead", rt_format_read},
    {"FormatRequestForWrite", rt_format_write},
    {"OpenFileByName", rt_open_by_name},
    {"Close", rt_close},
    {"Start", rt_start},
    {"Stop", rt_stop},
    {"GetState", rt_state},
    {"FormatRequestForIoctl", rt_format_ioctl},
    {NULL, NULL}
};
static const struct com_method_impl iot_impls[] = {{"FormatRequestForIoctl", rt_format_ioctl}, {NULL, NULL}};

struct com_view *umdf_create_remote_target(void *cb) {
    struct com_obj *o = com_obj_new("WdfRemoteTarget", NULL);
    struct com_view *v = com_obj_add(o, "IWDFRemoteTarget", rt_impls);
    com_obj_add(o, "IWDFIoTarget", iot_impls);
    log_info("[UMDF] CreateRemoteTarget");
    return v;
}

/* --- richieste dal "servizio biometrico" verso la coda del driver --------------------- */
typedef __winfnc void (*on_ioctl_fn)(void *self, void *queue, void *req, ULONG code, SIZE_T in_size, SIZE_T out_size);

uint32_t umdf_send_ioctl(ULONG code, const void *in, size_t in_size, void *out, size_t out_size, size_t *info, int timeout_ms) {
    struct umdf_queue *q = NULL;
    for(int i = 0; i < umdf_dev.num_queues; i++) if(umdf_dev.queues[i].ioctl_cb) q = &umdf_dev.queues[i];
    if(!q) return E_FAIL;

    struct com_view *rv = umdf_create_request(NULL);
    struct wdfreq *r = rv->obj->data;
    r->type = REQ_IOCTL;
    r->ioctl = code;
    r->in_mem = in_size ? umdf_create_memory(NULL, in_size) : NULL;
    if(in_size) memcpy(((struct wdfmem *) r->in_mem->obj->data)->buf, in, in_size);
    r->out_mem = out_size ? umdf_create_memory(NULL, out_size) : NULL;

    pthread_mutex_lock(&pending_lock);
    int slot = -1;
    for(int i = 0; i < MAX_PENDING; i++) if(!pending[i]) { pending[i] = r; slot = i; break; }
    pthread_mutex_unlock(&pending_lock);
    log_info("[WinBio] -> IOCTL 0x%08x (in %zu, out %zu)", code, in_size, out_size);
    ((on_ioctl_fn) COM_VTBL(q->ioctl_cb)[3])(q->ioctl_cb, q->view, rv, code, in_size, out_size);

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    pthread_mutex_lock(&r->lock);
    while(!r->completed) {
        if(timeout_ms < 0) pthread_cond_wait(&r->cond, &r->lock); /* attesa senza limite */
        else if(pthread_cond_timedwait(&r->cond, &r->lock, &ts) != 0) break;
    }
    bool done = r->completed;
    pthread_mutex_unlock(&r->lock);
    if(slot >= 0) { pthread_mutex_lock(&pending_lock); pending[slot] = NULL; pthread_mutex_unlock(&pending_lock); }
    if(!done) { log_warn("[WinBio] IOCTL 0x%08x non completato entro %d ms", code, timeout_ms); return 0x800705B4u; }

    if(out_size) memcpy(out, ((struct wdfmem *) r->out_mem->obj->data)->buf, out_size);
    *info = r->info;
    log_info("[WinBio] <- IOCTL 0x%08x: 0x%08x, %zu byte", code, r->status, r->info);
    return r->status;
}
