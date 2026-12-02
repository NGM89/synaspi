#ifndef SYNASPI_UMDF_IFACE_H
#define SYNASPI_UMDF_IFACE_H

#include <stdint.h>
#include <stdbool.h>
#include "attr.h"

/* GUID con la stessa disposizione in memoria di quello Windows (16 byte). */
typedef struct {
    uint32_t a;
    uint16_t b, c;
    uint8_t d[8];
} umdf_guid;

struct umdf_iface_info {
    const char *name;
    umdf_guid iid;
    int num_methods;
    const char *const *methods;
};

extern const struct umdf_iface_info umdf_ifaces[];
extern const int umdf_num_ifaces;

const struct umdf_iface_info *umdf_iface_by_name(const char *name);
const struct umdf_iface_info *umdf_iface_by_iid(const void *iid);
const char *umdf_guid_str(const void *guid); /* buffer statico per thread */

#define S_OK          0x00000000u
#define S_FALSE       0x00000001u
#define E_NOTIMPL     0x80004001u
#define E_NOINTERFACE 0x80004002u
#define E_POINTER     0x80004003u
#define E_FAIL        0x80004005u
#define E_OUTOFMEMORY 0x8007000Eu
#define E_INVALIDARG  0x80070057u

/* ---------------------------------------------------------------------------
 * Oggetti COM finti, lato "Windows".
 *
 * Un oggetto espone una o più interfacce (viste). Ogni vista ha una vtable
 * costruita a run-time: i metodi implementati puntano alle funzioni C date,
 * gli altri a piccoli trampolini che registrano nome di oggetto, interfaccia e
 * metodo e restituiscono E_NOTIMPL. QueryInterface, AddRef e Release sono
 * gestiti in modo generico.
 * ------------------------------------------------------------------------- */
#define COM_MAX_VIEWS 12

struct com_obj;

struct com_view {
    void **vtbl;                       /* deve restare il primo campo */
    struct com_obj *obj;
    const struct umdf_iface_info *info;
};

struct com_obj {
    const char *name;
    int refs;
    int num_views;
    struct com_view views[COM_MAX_VIEWS];
    void *data;                        /* stato specifico dell'oggetto */

    /* stato comune degli oggetti WDF (IWDFObject) */
    void *wdf_context;
    void *wdf_cleanup;                 /* IObjectCleanup* del driver */
    void *wdf_lock;                    /* pthread_mutex_t* ricorsivo */
    struct com_obj *wdf_parent;
};

struct com_method_impl {
    const char *name;
    void *fn;                          /* funzione __winfnc, primo argomento = vista */
};

struct com_obj *com_obj_new(const char *name, void *data);
/* Aggiunge un'interfaccia; impls termina con {NULL, NULL}. Restituisce la vista. */
struct com_view *com_obj_add(struct com_obj *obj, const char *iface, const struct com_method_impl *impls);
struct com_view *com_obj_view(struct com_obj *obj, const char *iface);

/* Implementazioni usate quando un'interfaccia ha un metodo con quel nome e l'oggetto
 * non lo implementa (es. i metodi di IWDFObject comuni a tutti gli oggetti WDF). */
void com_set_default_impls(const struct com_method_impl *impls);

/* Chiede all'oggetto COM del driver l'interfaccia indicata (NULL se non c'è). */
void *com_driver_query(void *unk, const char *iface);

#define COM_THIS_OBJ(view) (((struct com_view *) (view))->obj)
#define COM_THIS_DATA(view, type) ((type *) ((struct com_view *) (view))->obj->data)

/* Chiamata di un metodo su un oggetto COM del driver, per indice di vtable. */
#define COM_VTBL(p) (*(void ***) (p))

#endif
