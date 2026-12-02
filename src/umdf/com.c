#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <tudor/log.h>
#include "umdf/iface.h"

static const umdf_guid IID_IUnknown_ = {0x00000000, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};

const struct umdf_iface_info *umdf_iface_by_name(const char *name) {
    for(int i = 0; i < umdf_num_ifaces; i++)
        if(strcmp(umdf_ifaces[i].name, name) == 0) return &umdf_ifaces[i];
    return NULL;
}

const struct umdf_iface_info *umdf_iface_by_iid(const void *iid) {
    for(int i = 0; i < umdf_num_ifaces; i++)
        if(memcmp(&umdf_ifaces[i].iid, iid, sizeof(umdf_guid)) == 0) return &umdf_ifaces[i];
    return NULL;
}

const char *umdf_guid_str(const void *guid) {
    static __thread char buf[40];
    const umdf_guid *g = guid;
    snprintf(buf, sizeof(buf), "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", g->a, g->b, g->c,
             g->d[0], g->d[1], g->d[2], g->d[3], g->d[4], g->d[5], g->d[6], g->d[7]);
    return buf;
}

/* --- metodi generici di IUnknown ----------------------------------------- */
static __winfnc uint32_t com_query_interface(struct com_view *view, const umdf_guid *riid, void **out) {
    struct com_obj *obj = view->obj;
    if(!out) return E_POINTER;
    if(memcmp(riid, &IID_IUnknown_, sizeof(*riid)) == 0) {
        *out = &obj->views[0];
        obj->refs++;
        return S_OK;
    }
    for(int i = 0; i < obj->num_views; i++) {
        if(memcmp(&obj->views[i].info->iid, riid, sizeof(*riid)) == 0) {
            *out = &obj->views[i];
            obj->refs++;
            return S_OK;
        }
    }
    const struct umdf_iface_info *info = umdf_iface_by_iid(riid);
    log_warn("[COM] %s: QueryInterface per %s non supportata", obj->name, info ? info->name : umdf_guid_str(riid));
    *out = NULL;
    return E_NOINTERFACE;
}

static __winfnc uint32_t com_add_ref(struct com_view *view) { return ++view->obj->refs; }
static __winfnc uint32_t com_release(struct com_view *view) { return --view->obj->refs; } /* mai liberati: è una sonda */

/* --- metodi non implementati ---------------------------------------------- */
static __winfnc uint32_t com_unimpl(struct com_view *view, uint64_t index) {
    log_warn("[COM] NON IMPLEMENTATO: %s -> %s::%s (indice %d)", view->obj->name, view->info->name,
             view->info->methods[index], (int) index);
    return E_NOTIMPL;
}

/* Trampolino: mov rdx, <indice>; mov rax, <com_unimpl>; jmp rax.
 * rcx (la vista) resta intatto; rdx è volatile nella convenzione Microsoft. */
#define THUNK_SIZE 24
static void *make_thunk(uint64_t index) {
    static uint8_t *page;
    static int used;
    if(!page || used + THUNK_SIZE > 4096) {
        page = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if(page == MAP_FAILED) abort_perror("mmap thunk");
        used = 0;
    }
    uint8_t *t = page + used;
    used += THUNK_SIZE;
    uint64_t target = (uint64_t) &com_unimpl;
    t[0] = 0x48; t[1] = 0xBA; memcpy(t + 2, &index, 8);   /* mov rdx, imm64 */
    t[10] = 0x48; t[11] = 0xB8; memcpy(t + 12, &target, 8); /* mov rax, imm64 */
    t[20] = 0xFF; t[21] = 0xE0;                            /* jmp rax */
    return t;
}

static const struct com_method_impl *default_impls;
void com_set_default_impls(const struct com_method_impl *impls) { default_impls = impls; }

typedef __winfnc uint32_t (*qi_fn)(void *self, const umdf_guid *riid, void **out);
void *com_driver_query(void *unk, const char *iface) {
    const struct umdf_iface_info *info = umdf_iface_by_name(iface);
    void *out = NULL;
    if(!unk || !info) return NULL;
    uint32_t hr = ((qi_fn) COM_VTBL(unk)[0])(unk, &info->iid, &out);
    log_debug("[COM] il driver %s %s", hr == 0 ? "implementa" : "non implementa", iface);
    return hr == 0 ? out : NULL;
}

static void *unimpl_thunk(int index) {
    static void *cache[64];
    if(!cache[index]) cache[index] = make_thunk(index);
    return cache[index];
}

struct com_obj *com_obj_new(const char *name, void *data) {
    struct com_obj *obj = calloc(1, sizeof(*obj));
    obj->name = name;
    obj->refs = 1;
    obj->data = data;
    return obj;
}

struct com_view *com_obj_add(struct com_obj *obj, const char *iface, const struct com_method_impl *impls) {
    const struct umdf_iface_info *info = umdf_iface_by_name(iface);
    if(!info) { log_error("[COM] interfaccia sconosciuta %s", iface); abort(); }
    if(obj->num_views >= COM_MAX_VIEWS) { log_error("[COM] troppe interfacce su %s", obj->name); abort(); }

    void **vtbl = calloc(info->num_methods, sizeof(void *));
    for(int i = 0; i < info->num_methods; i++) {
        const char *m = info->methods[i];
        if(i == 0) vtbl[i] = &com_query_interface;
        else if(i == 1) vtbl[i] = &com_add_ref;
        else if(i == 2) vtbl[i] = &com_release;
        else vtbl[i] = unimpl_thunk(i);
        for(const struct com_method_impl *im = default_impls; i > 2 && im && im->name; im++)
            if(strcmp(im->name, m) == 0) vtbl[i] = im->fn;
        for(const struct com_method_impl *im = impls; im && im->name; im++)
            if(strcmp(im->name, m) == 0) vtbl[i] = im->fn;
    }
    for(const struct com_method_impl *im = impls; im && im->name; im++) {
        bool found = false;
        for(int i = 0; i < info->num_methods; i++) found |= strcmp(im->name, info->methods[i]) == 0;
        if(!found) { log_error("[COM] %s non ha il metodo %s", iface, im->name); abort(); }
    }

    struct com_view *v = &obj->views[obj->num_views++];
    v->vtbl = vtbl;
    v->obj = obj;
    v->info = info;
    return v;
}

struct com_view *com_obj_view(struct com_obj *obj, const char *iface) {
    for(int i = 0; i < obj->num_views; i++)
        if(strcmp(obj->views[i].info->name, iface) == 0) return &obj->views[i];
    return NULL;
}
