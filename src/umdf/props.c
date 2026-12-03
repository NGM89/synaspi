/* IWDFNamedPropertyStore: proprietà del dispositivo (in Windows, chiavi di registro sotto
 * il nodo del dispositivo). Salvate in winroot/registry/<nome>.props, una per riga:
 * nome <TAB> tipo VT <TAB> dati esadecimali. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <tudor/log.h>
#include "winapi/api.h"
#include "umdf/umdf.h"

#define VT_EMPTY 0
#define VT_I4 3
#define VT_BOOL 11
#define VT_UI1 17
#define VT_UI4 19
#define VT_LPWSTR 31
#define VT_BLOB 65
#define VT_VECTOR 0x1000

typedef struct {
    uint16_t vt, r1, r2, r3;
    union {
        uint32_t ulVal;
        char16_t *pwszVal;
        struct { uint32_t cb; uint8_t *p; } blob; /* VT_BLOB e VT_VECTOR|VT_UI1 (cElems, pElems) */
        uint8_t raw[16];
    } u;
} PROPVARIANT_;

struct prop { char *name; uint16_t vt; uint8_t *data; size_t size; struct prop *next; };
struct propstore { char path[512]; struct prop *head; };

static void store_save(struct propstore *s) {
    FILE *f = fopen(s->path, "w");
    if(!f) return;
    for(struct prop *p = s->head; p; p = p->next) {
        fprintf(f, "%s\t%u\t", p->name, p->vt);
        for(size_t i = 0; i < p->size; i++) fprintf(f, "%02x", p->data[i]);
        fputc('\n', f);
    }
    fclose(f);
}

static void store_load(struct propstore *s) {
    FILE *f = fopen(s->path, "r");
    if(!f) return;
    char *line = NULL;
    size_t cap = 0;
    /* getline: le righe possono essere lunghe (CalibrationData ~18 KB = ~37 KB di esadecimale) */
    while(getline(&line, &cap, f) > 0) {
        char *name = strtok(line, "\t"), *vt = strtok(NULL, "\t"), *hex = strtok(NULL, "\n");
        if(!name || !vt) continue;
        struct prop *p = calloc(1, sizeof(*p));
        p->name = strdup(name);
        p->vt = atoi(vt);
        p->size = hex ? strlen(hex) / 2 : 0;
        p->data = malloc(p->size + 2);
        for(size_t i = 0; i < p->size; i++) sscanf(hex + 2 * i, "%2hhx", &p->data[i]);
        p->next = s->head;
        s->head = p;
    }
    free(line);
    fclose(f);
}

static struct prop *find(struct propstore *s, const char *name) {
    for(struct prop *p = s->head; p; p = p->next) if(strcasecmp(p->name, name) == 0) return p;
    return NULL;
}

static __winfnc uint32_t ps_get(struct com_view *v, const char16_t *wname, PROPVARIANT_ *out) {
    struct propstore *s = v->obj->data;
    char *name = winstr_to_str(wname);
    struct prop *p = find(s, name);
    memset(out, 0, sizeof(*out));
    if(!p) {
        log_debug("[props] GetNamedValue(%s) -> non presente", name);
        free(name);
        return 0x80070002u; /* HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) */
    }
    log_debug("[props] GetNamedValue(%s) -> tipo %u, %zu byte", name, p->vt, p->size);
    free(name);
    out->vt = p->vt;
    if(p->vt == VT_LPWSTR) {
        out->u.pwszVal = malloc(p->size + 2);
        memcpy(out->u.pwszVal, p->data, p->size);
        out->u.pwszVal[p->size / 2] = 0;
    } else if(p->vt == VT_BLOB || p->vt == (VT_VECTOR | VT_UI1)) {
        out->u.blob.cb = p->size;
        out->u.blob.p = malloc(p->size ? p->size : 1);
        memcpy(out->u.blob.p, p->data, p->size);
    } else memcpy(out->u.raw, p->data, p->size < 16 ? p->size : 16);
    return S_OK;
}

static __winfnc uint32_t ps_set(struct com_view *v, const char16_t *wname, const PROPVARIANT_ *val) {
    struct propstore *s = v->obj->data;
    char *name = winstr_to_str(wname);
    struct prop *p = find(s, name);
    if(!p) {
        p = calloc(1, sizeof(*p));
        p->name = strdup(name);
        p->next = s->head;
        s->head = p;
    } else free(p->data);
    p->vt = val->vt;
    if(val->vt == VT_LPWSTR) {
        p->size = (winstr_len(val->u.pwszVal) + 1) * 2;
        p->data = malloc(p->size);
        memcpy(p->data, val->u.pwszVal, p->size);
    } else if(val->vt == VT_BLOB || val->vt == (VT_VECTOR | VT_UI1)) {
        p->size = val->u.blob.cb;
        p->data = malloc(p->size ? p->size : 1);
        memcpy(p->data, val->u.blob.p, p->size);
    } else {
        p->size = 8;
        p->data = malloc(8);
        memcpy(p->data, val->u.raw, 8);
    }
    log_info("[props] SetNamedValue(%s, tipo %u, %zu byte)", name, p->vt, p->size);
    free(name);
    store_save(s);
    return S_OK;
}

static __winfnc uint32_t ps_count(struct com_view *v, DWORD *n) {
    struct propstore *s = v->obj->data;
    *n = 0;
    for(struct prop *p = s->head; p; p = p->next) (*n)++;
    return S_OK;
}

static __winfnc uint32_t ps_delete(struct com_view *v, const char16_t *wname) {
    struct propstore *s = v->obj->data;
    char *name = winstr_to_str(wname);
    for(struct prop **pp = &s->head; *pp; pp = &(*pp)->next) {
        if(strcasecmp((*pp)->name, name) == 0) { *pp = (*pp)->next; break; }
    }
    log_info("[props] DeleteNamedValue(%s)", name);
    free(name);
    store_save(s);
    return S_OK;
}

static const struct com_method_impl ps_impls[] = {
    {"GetNamedValue", ps_get}, {"SetNamedValue", ps_set}, {"GetNameCount", ps_count}, {NULL, NULL}
};
static const struct com_method_impl ps2_impls[] = {
    {"GetNamedValue", ps_get}, {"SetNamedValue", ps_set}, {"GetNameCount", ps_count}, {"DeleteNamedValue", ps_delete}, {NULL, NULL}
};

uint32_t umdf_retrieve_property_store(const char16_t *service, int flags, void **out, int *disposition) {
    static struct propstore *stores[8];
    static int count;
    char *svc = service ? winstr_to_str(service) : strdup("device");
    const char *root = getenv("SYNASPI_WINROOT");
    char dir[400], path[512];
    snprintf(dir, sizeof(dir), "%s/registry", root ? root : "winroot");
    mkdir(dir, 0755);
    snprintf(path, sizeof(path), "%s/%s.props", dir, svc);

    struct propstore *s = NULL;
    for(int i = 0; i < count; i++) if(strcmp(stores[i]->path, path) == 0) s = stores[i];
    bool created = false;
    if(!s) {
        s = calloc(1, sizeof(*s));
        snprintf(s->path, sizeof(s->path), "%s", path);
        store_load(s);
        if(count < 8) stores[count++] = s;
        created = true;
    }
    log_debug("[props] RetrieveDevicePropertyStore(%s, flags=%d)", svc, flags);
    free(svc);
    struct com_obj *o = com_obj_new("WdfPropertyStore", s);
    struct com_view *v = com_obj_add(o, "IWDFNamedPropertyStore", ps_impls);
    com_obj_add(o, "IWDFNamedPropertyStore2", ps2_impls);
    *out = v;
    if(disposition) *disposition = created ? 0 /* CreatedNewStore */ : 1 /* OpenedExistingStore */;
    return S_OK;
}
