#ifndef SYNASPI_UMDF_UMDF_H
#define SYNASPI_UMDF_UMDF_H

#include <stdint.h>
#include <stddef.h>
#include "winapi/windows.h"
#include "umdf/iface.h"

typedef __winfnc BOOLEAN (*PFN_WUDF_INTERRUPT_ISR)(void *irq, ULONG msg_id, ULONG reserved);
typedef __winfnc uint32_t (*PFN_WUDF_INTERRUPT_ENABLE)(void *irq, void *device);
typedef __winfnc uint32_t (*PFN_WUDF_INTERRUPT_DISABLE)(void *irq, void *device);
typedef __winfnc void (*PFN_WUDF_INTERRUPT_WORKITEM)(void *irq, void *assoc);
typedef __winfnc void (*PFN_WUDF_WORKITEM)(void *workitem);

typedef struct {
    ULONG Size;
    int ShareVector;
    BOOLEAN AutomaticSerialization;
    PFN_WUDF_INTERRUPT_ISR OnInterruptIsr;
    PFN_WUDF_INTERRUPT_ENABLE OnInterruptEnable;
    PFN_WUDF_INTERRUPT_DISABLE OnInterruptDisable;
    PFN_WUDF_INTERRUPT_WORKITEM OnInterruptWorkItem;
    void *InterruptRaw;
    void *InterruptTranslated;
} WUDF_INTERRUPT_CONFIG;

typedef struct {
    ULONG Size;
    PFN_WUDF_WORKITEM OnWorkItemFunc;
    BOOL AutomaticSerialization;
} WUDF_WORKITEM_CONFIG;

typedef struct {
    SIZE_T BufferOffset;
    SIZE_T BufferLength;
} WDFMEMORY_OFFSET;

/* CM_PARTIAL_RESOURCE_DESCRIPTOR (pack 4, 20 byte su x64) */
#pragma pack(push, 4)
typedef struct {
    uint8_t Type;
    uint8_t ShareDisposition;
    uint16_t Flags;
    union {
        struct { uint16_t Level, Group; uint32_t Vector; uint64_t Affinity; } Interrupt;
        struct { uint8_t Class, Type, Reserved1, Reserved2; uint32_t IdLowPart, IdHighPart; } Connection;
        uint8_t raw[16];
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR;
#pragma pack(pop)

#define CmResourceTypeInterrupt 2
#define CmResourceTypeConnection 0x84
#define CM_RESOURCE_CONNECTION_CLASS_GPIO 1
#define CM_RESOURCE_CONNECTION_CLASS_SERIAL 2
#define CM_RESOURCE_CONNECTION_TYPE_GPIO_IO 2
#define CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI 2

struct umdf_queue {
    struct com_view *view;
    void *callback, *ioctl_cb, *read_cb, *write_cb, *create_cb, *default_cb;
    BOOL is_default;
};

struct umdf_device {
    struct com_view *driver_view;
    struct com_view *view, *view2, *view3;
    void *callback, *pnp_hw2, *pnp_hw, *pnp, *pnp_smio, *file_cleanup, *file_close;
    int num_queues;
    struct umdf_queue queues[8];
    WUDF_INTERRUPT_CONFIG irq_cfg;
    struct com_view *irq_view;
};
extern struct umdf_device umdf_dev;

struct com_view *umdf_create_driver(void);
struct com_view *umdf_create_device_init(void);
struct com_view *umdf_create_resource_list(const char *name, CM_PARTIAL_RESOURCE_DESCRIPTOR *descs, int count);
void umdf_irq_queue_workitem(void);
pthread_mutex_t *umdf_obj_lock(struct com_obj *o);
extern const struct umdf_target_backend realhw_backend;
void realhw_start_irq(void);
uint32_t umdf_retrieve_property_store(const char16_t *service, int flags, void **out, int *disposition);

/* io.c */
struct com_view *umdf_create_memory(void *buf, size_t size); /* buf NULL = alloca */
struct com_view *umdf_create_request(void *cb);
struct com_view *umdf_create_remote_target(void *cb);
uint32_t umdf_send_ioctl(ULONG code, const void *in, size_t in_size, void *out, size_t out_size, size_t *info, int timeout_ms);

/* Backend dei target remoti (il bus SPI): riceve gli IOCTL che il driver invia.
 * Restituisce un HRESULT e il numero di byte prodotti in *info. */
/* codici fittizi con cui le richieste di lettura/scrittura arrivano al backend */
#define UMDF_PSEUDO_WRITE 0xFFFF0004u
#define UMDF_PSEUDO_READ 0xFFFF0003u
struct umdf_target_backend {
    const char *name;
    uint32_t (*open)(const char *path);
    uint32_t (*ioctl)(ULONG code, const void *in, size_t in_size, void *out, size_t out_size, size_t *info);
};
extern const struct umdf_target_backend *umdf_target_backend;

void hexdump(const char *prefix, const void *buf, size_t size);

int umdf_cancel_pending(void);
#endif
