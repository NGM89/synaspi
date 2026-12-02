/* Oggetti UMDF 1 lato "framework": driver, inizializzazione del dispositivo, dispositivo,
 * code di I/O, interrupt, work item e target remoti. Per ora un solo dispositivo. */
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <tudor/log.h>
#include "winapi/api.h"
#include "umdf/iface.h"
#include "umdf/umdf.h"

struct umdf_device umdf_dev;

/* --- IWDFObject: metodi comuni ----------------------------------------------- */
static pthread_mutex_t *obj_lock(struct com_obj *o);
pthread_mutex_t *umdf_obj_lock(struct com_obj *o) { return obj_lock(o); }
static pthread_mutex_t *obj_lock(struct com_obj *o) {
    if(!o->wdf_lock) {
        pthread_mutexattr_t a;
        pthread_mutexattr_init(&a);
        pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
        o->wdf_lock = malloc(sizeof(pthread_mutex_t));
        pthread_mutex_init(o->wdf_lock, &a);
    }
    return o->wdf_lock;
}
static __winfnc uint32_t obj_delete(struct com_view *v) { log_debug("[UMDF] DeleteWdfObject(%s)", v->obj->name); return S_OK; }
static __winfnc uint32_t obj_assign_ctx(struct com_view *v, void *cleanup, void *ctx) {
    v->obj->wdf_cleanup = cleanup;
    v->obj->wdf_context = ctx;
    return S_OK;
}
static __winfnc uint32_t obj_retrieve_ctx(struct com_view *v, void **ctx) {
    *ctx = v->obj->wdf_context;
    return v->obj->wdf_context ? S_OK : E_FAIL;
}
static __winfnc void obj_acquire(struct com_view *v) { pthread_mutex_lock(obj_lock(v->obj)); }
static __winfnc void obj_release(struct com_view *v) { pthread_mutex_unlock(obj_lock(v->obj)); }

static const struct com_method_impl wdfobj_impls[] = {
    {"DeleteWdfObject", obj_delete},
    {"AssignContext", obj_assign_ctx},
    {"RetrieveContext", obj_retrieve_ctx},
    {"AcquireLock", obj_acquire},
    {"ReleaseLock", obj_release},
    {NULL, NULL}
};

/* --- IWDFDeviceInitialize ------------------------------------------------------ */
static __winfnc void di_set_filter(struct com_view *v) { log_debug("[UMDF] DeviceInit: SetFilter"); }
static __winfnc void di_set_locking(struct com_view *v, int type) { log_debug("[UMDF] DeviceInit: SetLockingConstraint(%d)", type); }
static __winfnc void di_set_ppo(struct com_view *v, BOOL yes) { log_debug("[UMDF] DeviceInit: SetPowerPolicyOwnership(%d)", yes); }
static __winfnc void di_autofwd(struct com_view *v, int st) { log_debug("[UMDF] DeviceInit: AutoForwardCreateCleanupClose(%d)", st); }
static __winfnc void di_set_pnpcap(struct com_view *v, int cap, int val) { log_debug("[UMDF] DeviceInit: SetPnpCapability(%d, %d)", cap, val); }
static __winfnc int di_get_pnpcap(struct com_view *v, int cap) { return 2; /* WdfUseDefault */ }

static uint32_t copy_wstr(char16_t *buf, DWORD *size, const char *s) {
    char16_t *w = winstr_from_str(s);
    DWORD need = winstr_len(w) + 1;
    uint32_t hr = S_OK;
    if(!buf) hr = S_OK; /* richiesta della sola lunghezza */
    else if(*size < need) hr = 0x8007007Au; /* ERROR_INSUFFICIENT_BUFFER */
    else memcpy(buf, w, need * sizeof(char16_t));
    *size = need;
    free(w);
    return hr;
}
#define DEVICE_INSTANCE_ID "ACPI\\SYNA8007\\1"
static __winfnc uint32_t di_instance_id(struct com_view *v, char16_t *buf, DWORD *size) { return copy_wstr(buf, size, DEVICE_INSTANCE_ID); }

static __winfnc uint32_t di_prop_store(struct com_view *v, const char16_t *svc, int flags, void **out, int *disp) {
    return umdf_retrieve_property_store(svc, flags, out, disp);
}

static const struct com_method_impl devinit_impls[] = {
    {"RetrieveDevicePropertyStore", di_prop_store},
    {"SetFilter", di_set_filter},
    {"SetLockingConstraint", di_set_locking},
    {"SetPowerPolicyOwnership", di_set_ppo},
    {"AutoForwardCreateCleanupClose", di_autofwd},
    {"SetPnpCapability", di_set_pnpcap},
    {"GetPnpCapability", di_get_pnpcap},
    {"RetrieveDeviceInstanceId", di_instance_id},
    {NULL, NULL}
};

struct com_view *umdf_create_device_init(void) {
    struct com_obj *o = com_obj_new("WdfDeviceInit", NULL);
    return com_obj_add(o, "IWDFDeviceInitialize", devinit_impls);
}

/* --- code di I/O ------------------------------------------------------------------ */
static __winfnc void q_get_device(struct com_view *v, void **out) { *out = umdf_dev.view; }
static __winfnc uint32_t q_cfg_dispatch(struct com_view *v, int type, BOOL fwd) { log_debug("[UMDF] %s: ConfigureRequestDispatching(%d, %d)", v->obj->name, type, fwd); return S_OK; }
static __winfnc void q_start(struct com_view *v) { log_debug("[UMDF] %s: Start", v->obj->name); }
static __winfnc void q_stop_sync(struct com_view *v) { log_debug("[UMDF] %s: StopSynchronously", v->obj->name); }
static __winfnc void q_purge_sync(struct com_view *v) { log_debug("[UMDF] %s: PurgeSynchronously", v->obj->name); }

static const struct com_method_impl queue_impls[] = {
    {"GetDevice", q_get_device},
    {"ConfigureRequestDispatching", q_cfg_dispatch},
    {"Start", q_start},
    {"StopSynchronously", q_stop_sync},
    {"PurgeSynchronously", q_purge_sync},
    {NULL, NULL}
};

/* --- interrupt --------------------------------------------------------------------- */
static __winfnc void irq_enable(struct com_view *v) { log_debug("[UMDF] Interrupt: Enable"); }
static __winfnc void irq_disable(struct com_view *v) { log_debug("[UMDF] Interrupt: Disable"); }
static __winfnc void irq_get_info(struct com_view *v, void *info) { memset((char *) info + 4, 0, 28); }
static __winfnc void irq_lock(struct com_view *v) { pthread_mutex_lock(obj_lock(v->obj)); }
static __winfnc void irq_unlock(struct com_view *v) { pthread_mutex_unlock(obj_lock(v->obj)); }
static __winfnc BOOLEAN irq_queue_wi(struct com_view *v) { umdf_irq_queue_workitem(); return TRUE; }

static const struct com_method_impl irq_impls[] = {
    {"Enable", irq_enable},
    {"Disable", irq_disable},
    {"GetInfo", irq_get_info},
    {"AcquireInterruptLock", irq_lock},
    {"ReleaseInterruptLock", irq_unlock},
    {"QueueWorkItemForIsr", irq_queue_wi},
    {NULL, NULL}
};

static void *irq_workitem_thread(void *arg) {
    pthread_mutex_lock(obj_lock(umdf_dev.irq_view->obj));
    umdf_dev.irq_cfg.OnInterruptWorkItem(umdf_dev.irq_view, umdf_dev.view);
    pthread_mutex_unlock(obj_lock(umdf_dev.irq_view->obj));
    return NULL;
}
void umdf_irq_queue_workitem(void) {
    pthread_t t;
    if(!umdf_dev.irq_cfg.OnInterruptWorkItem) return;
    pthread_create(&t, NULL, irq_workitem_thread, NULL);
    pthread_detach(t);
}

/* --- work item ---------------------------------------------------------------------- */
struct workitem { PFN_WUDF_WORKITEM fn; struct com_view *view; };
static void *workitem_thread(void *arg) {
    struct workitem *w = arg;
    w->fn(w->view);
    return NULL;
}
static __winfnc void wi_enqueue(struct com_view *v) {
    pthread_t t;
    pthread_create(&t, NULL, workitem_thread, v->obj->data);
    pthread_detach(t);
}
static __winfnc void wi_flush(struct com_view *v) { }
static const struct com_method_impl workitem_impls[] = {{"Enqueue", wi_enqueue}, {"Flush", wi_flush}, {NULL, NULL}};

/* --- IWDFDevice / IWDFDevice2 / IWDFDevice3 ----------------------------------------- */
static __winfnc void dev_get_driver(struct com_view *v, void **out) { *out = umdf_dev.driver_view; }
static __winfnc uint32_t dev_instance_id(struct com_view *v, char16_t *buf, DWORD *size) { return copy_wstr(buf, size, DEVICE_INSTANCE_ID); }

static __winfnc uint32_t dev_device_name(struct com_view *v, char16_t *buf, DWORD *size) {
    DWORD req = *size;
    uint32_t hr = copy_wstr(buf, size, "\\Device\\00000042");
    log_debug("[UMDF] RetrieveDeviceName(buf=%p, size=%u) -> 0x%08x, size=%u", buf, req, hr, *size);
    return hr;
}

static __winfnc uint32_t dev_prop_store(struct com_view *v, const char16_t *svc, int flags, void **out, int *disp) {
    return umdf_retrieve_property_store(svc, flags, out, disp);
}

static __winfnc uint32_t dev_create_queue(struct com_view *v, void *cb, BOOL is_default, int dispatch, BOOL power_managed, BOOL zero_len, void **out) {
    static const char *names[] = {"IoQueue0", "IoQueue1", "IoQueue2", "IoQueue3", "IoQueue4", "IoQueue5", "IoQueue6", "IoQueue7"};
    if(umdf_dev.num_queues >= 8) return E_OUTOFMEMORY;
    int idx = umdf_dev.num_queues++;
    struct com_obj *o = com_obj_new(names[idx], NULL);
    struct com_view *qv = com_obj_add(o, "IWDFIoQueue", queue_impls);
    umdf_dev.queues[idx].view = qv;
    umdf_dev.queues[idx].callback = cb;
    umdf_dev.queues[idx].is_default = is_default;
    umdf_dev.queues[idx].ioctl_cb = com_driver_query(cb, "IQueueCallbackDeviceIoControl");
    umdf_dev.queues[idx].read_cb = com_driver_query(cb, "IQueueCallbackRead");
    umdf_dev.queues[idx].write_cb = com_driver_query(cb, "IQueueCallbackWrite");
    umdf_dev.queues[idx].create_cb = com_driver_query(cb, "IQueueCallbackCreate");
    umdf_dev.queues[idx].default_cb = com_driver_query(cb, "IQueueCallbackDefaultIoHandler");
    com_driver_query(cb, "IQueueCallbackIoStop");
    com_driver_query(cb, "IQueueCallbackIoResume");
    com_driver_query(cb, "IFileCallbackCleanup");
    com_driver_query(cb, "IFileCallbackClose");
    log_info("[UMDF] CreateIoQueue -> %s (predefinita=%d, dispatch=%d, ioctl=%s)", o->name, is_default, dispatch,
             umdf_dev.queues[idx].ioctl_cb ? "sì" : "no");
    *out = qv;
    return S_OK;
}

static __winfnc void dev_get_default_queue(struct com_view *v, void **out) {
    *out = NULL;
    for(int i = 0; i < umdf_dev.num_queues; i++) if(umdf_dev.queues[i].is_default) *out = umdf_dev.queues[i].view;
}
static __winfnc uint32_t dev_cfg_dispatch(struct com_view *v, void *queue, int type, BOOL fwd) { log_debug("[UMDF] Device: ConfigureRequestDispatching(type=%d)", type); return S_OK; }
static __winfnc uint32_t dev_create_iface(struct com_view *v, const void *guid, const char16_t *ref) {
    log_info("[UMDF] CreateDeviceInterface %s", umdf_guid_str(guid));
    return S_OK;
}
static __winfnc uint32_t dev_iface_state(struct com_view *v, const void *guid, const char16_t *ref, BOOL en) {
    log_debug("[UMDF] AssignDeviceInterfaceState %s -> %d", umdf_guid_str(guid), en);
    return S_OK;
}
static __winfnc uint32_t dev_symlink(struct com_view *v, const char16_t *name) { return S_OK; }
static __winfnc void dev_set_pnp_state(struct com_view *v, int st, int val) { }
static __winfnc void dev_commit_pnp(struct com_view *v) { }
static __winfnc uint32_t dev_s0idle(struct com_view *v, int caps, int dx, ULONG timeout, int user, int en) {
    log_debug("[UMDF] AssignS0IdleSettings(caps=%d, D%d, %u ms, enabled=%d)", caps, dx, timeout, en);
    return S_OK;
}
static __winfnc uint32_t dev_s0idle_ex(struct com_view *v, void *settings) { log_debug("[UMDF] AssignS0IdleSettingsEx"); return S_OK; }
static __winfnc uint32_t dev_sxwake(struct com_view *v, int dx, int user, int en) { return S_OK; }
static __winfnc uint32_t dev_stop_idle(struct com_view *v, BOOL wait) { return S_OK; }
static __winfnc void dev_resume_idle(struct com_view *v) { }

static __winfnc uint32_t dev_create_interrupt(struct com_view *v, WUDF_INTERRUPT_CONFIG *cfg, void **out) {
    umdf_dev.irq_cfg = *cfg;
    struct com_obj *o = com_obj_new("WdfInterrupt", NULL);
    umdf_dev.irq_view = com_obj_add(o, "IWDFInterrupt", irq_impls);
    log_info("[UMDF] CreateInterrupt (isr=%p, workitem=%p, enable=%p, disable=%p)", cfg->OnInterruptIsr,
             cfg->OnInterruptWorkItem, cfg->OnInterruptEnable, cfg->OnInterruptDisable);
    *out = umdf_dev.irq_view;
    return S_OK;
}

static __winfnc uint32_t dev_create_workitem(struct com_view *v, WUDF_WORKITEM_CONFIG *cfg, void *parent, void **out) {
    struct workitem *w = calloc(1, sizeof(*w));
    struct com_obj *o = com_obj_new("WdfWorkItem", w);
    w->fn = cfg->OnWorkItemFunc;
    w->view = com_obj_add(o, "IWDFWorkItem", workitem_impls);
    *out = w->view;
    return S_OK;
}

static __winfnc uint32_t dev_create_remote_target(struct com_view *v, void *cb, void *parent, void **out) {
    *out = umdf_create_remote_target(cb);
    return S_OK;
}

static __winfnc uint32_t dev_create_request(struct com_view *v, void *cb, void *parent, void **out) {
    *out = umdf_create_request(cb);
    return S_OK;
}

static const struct com_method_impl device_impls[] = {
    {"GetDriver", dev_get_driver},
    {"RetrieveDeviceInstanceId", dev_instance_id},
    {"RetrieveDeviceName", dev_device_name},
    {"RetrieveDevicePropertyStore", dev_prop_store},
    {"CreateIoQueue", dev_create_queue},
    {"GetDefaultIoQueue", dev_get_default_queue},
    {"ConfigureRequestDispatching", dev_cfg_dispatch},
    {"CreateDeviceInterface", dev_create_iface},
    {"AssignDeviceInterfaceState", dev_iface_state},
    {"CreateSymbolicLink", dev_symlink},
    {"SetPnpState", dev_set_pnp_state},
    {"CommitPnpState", dev_commit_pnp},
    {"CreateRequest", dev_create_request},
    {NULL, NULL}
};
static const struct com_method_impl device2_impls[] = {
    {"GetDriver", dev_get_driver},
    {"RetrieveDeviceInstanceId", dev_instance_id},
    {"RetrieveDeviceName", dev_device_name},
    {"RetrieveDevicePropertyStore", dev_prop_store},
    {"CreateIoQueue", dev_create_queue},
    {"GetDefaultIoQueue", dev_get_default_queue},
    {"ConfigureRequestDispatching", dev_cfg_dispatch},
    {"CreateDeviceInterface", dev_create_iface},
    {"AssignDeviceInterfaceState", dev_iface_state},
    {"CreateSymbolicLink", dev_symlink},
    {"SetPnpState", dev_set_pnp_state},
    {"CommitPnpState", dev_commit_pnp},
    {"CreateRequest", dev_create_request},
    {"AssignS0IdleSettings", dev_s0idle},
    {"AssignSxWakeSettings", dev_sxwake},
    {"StopIdle", dev_stop_idle},
    {"ResumeIdle", dev_resume_idle},
    {"CreateRemoteTarget", dev_create_remote_target},
    {NULL, NULL}
};
static const struct com_method_impl device3_impls[] = {
    {"GetDriver", dev_get_driver},
    {"RetrieveDeviceInstanceId", dev_instance_id},
    {"RetrieveDeviceName", dev_device_name},
    {"RetrieveDevicePropertyStore", dev_prop_store},
    {"CreateIoQueue", dev_create_queue},
    {"GetDefaultIoQueue", dev_get_default_queue},
    {"ConfigureRequestDispatching", dev_cfg_dispatch},
    {"CreateDeviceInterface", dev_create_iface},
    {"AssignDeviceInterfaceState", dev_iface_state},
    {"CreateSymbolicLink", dev_symlink},
    {"SetPnpState", dev_set_pnp_state},
    {"CommitPnpState", dev_commit_pnp},
    {"CreateRequest", dev_create_request},
    {"AssignS0IdleSettings", dev_s0idle},
    {"AssignSxWakeSettings", dev_sxwake},
    {"StopIdle", dev_stop_idle},
    {"ResumeIdle", dev_resume_idle},
    {"CreateRemoteTarget", dev_create_remote_target},
    {"CreateInterrupt", dev_create_interrupt},
    {"CreateWorkItem", dev_create_workitem},
    {"AssignS0IdleSettingsEx", dev_s0idle_ex},
    {NULL, NULL}
};

/* --- IWDFDriver ------------------------------------------------------------------------ */
static __winfnc uint32_t drv_create_device(struct com_view *v, void *init, void *cb, void **out) {
    struct com_obj *o = com_obj_new("WdfDevice", NULL);
    umdf_dev.view = com_obj_add(o, "IWDFDevice", device_impls);
    umdf_dev.view2 = com_obj_add(o, "IWDFDevice2", device2_impls);
    umdf_dev.view3 = com_obj_add(o, "IWDFDevice3", device3_impls);
    umdf_dev.callback = cb;
    umdf_dev.pnp_hw2 = com_driver_query(cb, "IPnpCallbackHardware2");
    umdf_dev.pnp_hw = com_driver_query(cb, "IPnpCallbackHardware");
    umdf_dev.pnp = com_driver_query(cb, "IPnpCallback");
    umdf_dev.pnp_smio = com_driver_query(cb, "IPnpCallbackSelfManagedIo");
    umdf_dev.file_cleanup = com_driver_query(cb, "IFileCallbackCleanup");
    umdf_dev.file_close = com_driver_query(cb, "IFileCallbackClose");
    com_driver_query(cb, "IPowerPolicyCallbackWakeFromS0");
    com_driver_query(cb, "IPowerPolicyCallbackWakeFromSx");
    com_driver_query(cb, "IQueueCallbackCreate");
    log_info("[UMDF] CreateDevice riuscita");
    *out = umdf_dev.view;
    return S_OK;
}

static __winfnc uint32_t drv_create_memory(struct com_view *v, SIZE_T size, void *cb, void *parent, void **out) {
    *out = umdf_create_memory(NULL, size);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static __winfnc uint32_t drv_create_prealloc_memory(struct com_view *v, uint8_t *buf, SIZE_T size, void *cb, void *parent, void **out) {
    *out = umdf_create_memory(buf, size);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static __winfnc BOOL drv_version_avail(struct com_view *v, void *ver) { return TRUE; }

static const struct com_method_impl driver_impls[] = {
    {"CreateDevice", drv_create_device},
    {"CreateWdfMemory", drv_create_memory},
    {"CreatePreallocatedWdfMemory", drv_create_prealloc_memory},
    {"IsVersionAvailable", drv_version_avail},
    {NULL, NULL}
};

struct com_view *umdf_create_driver(void) {
    com_set_default_impls(wdfobj_impls);
    struct com_obj *o = com_obj_new("WdfDriver", NULL);
    umdf_dev.driver_view = com_obj_add(o, "IWDFDriver", driver_impls);
    return umdf_dev.driver_view;
}
