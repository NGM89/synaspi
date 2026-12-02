/* Sonda: carica il driver Windows UMDF 1 del sensore e registra cosa chiede al sistema. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tudor/log.h>
#include "loader.h"
#include "winapi/api.h"
#include "umdf/iface.h"
#include "umdf/umdf.h"

#define DLL_PROCESS_ATTACH 1
typedef __winfnc BOOL (*api_DllMain)(HANDLE, int, void *);
typedef __winfnc uint32_t (*api_DllGetClassObject)(const umdf_guid *, const umdf_guid *, void **);
typedef __winfnc uint32_t (*cf_CreateInstance)(void *self, void *outer, const umdf_guid *riid, void **out);
typedef __winfnc uint32_t (*de_OnInitialize)(void *self, void *driver);
typedef __winfnc uint32_t (*de_OnDeviceAdd)(void *self, void *driver, void *devinit);
typedef __winfnc uint32_t (*hw2_OnPrepareHardware)(void *self, void *dev3, void *raw, void *translated);
typedef __winfnc uint32_t (*hw_OnPrepareHardware)(void *self, void *dev);
typedef __winfnc uint32_t (*pnp_OnD0Entry)(void *self, void *dev, int prev);
typedef __winfnc uint32_t (*smio_fn)(void *self, void *dev);

/* --- bus SPI finto: registra e risponde con zeri, nessun accesso all'hardware --- */
static uint32_t fake_open(const char *path) { log_info("[SPI finto] apertura %s", path); return S_OK; }
static uint32_t fake_ioctl(ULONG code, const void *in, size_t in_size, void *out, size_t out_size, size_t *info) {
    log_info("[SPI finto] IOCTL 0x%08x, in %zu byte, out %zu byte", code, in_size, out_size);
    if(in) hexdump("[SPI finto]   in", in, in_size < 256 ? in_size : 256);
    if(out) memset(out, 0, out_size);
    *info = out_size;
    return S_OK;
}
static const struct umdf_target_backend fake_spi = {"finto", fake_open, fake_ioctl};

static const umdf_guid CLSID_SynaDriver = {0x96710705, 0xB080, 0x4B29, {0xA3, 0xEC, 0xB1, 0x69, 0x35, 0xAE, 0x66, 0x3A}};
static const umdf_guid IID_IClassFactory_ = {0x00000001, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if(!f) abort_perror(path);
    fseek(f, 0, SEEK_END); *size = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(*size);
    if(fread(buf, 1, *size, f) != *size) abort_perror("fread");
    fclose(f);
    return buf;
}

static struct winmodule ntdll_module = {.name = "ntdll.dll", .cmdline = "ntdll.dll", .environ = (const char *[]) {NULL}};
static struct winmodule drv_module = {.name = "synaWudfBioSPI.dll", .cmdline = "synaWudfBioSPI.dll", .environ = (const char *[]) {NULL}};

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "driver/synaWudfBioSPI.dll";
    LOG_LEVEL = getenv("SYNASPI_VERBOSE") ? LOG_VERBOSE : LOG_DEBUG;

    size_t size;
    uint8_t *data = read_file(path, &size);
    struct dll_image img;
    if(!load_dll(&img, drv_module.name, data, size)) return 1;
    winmodule_register(&ntdll_module);
    winmodule_register(&drv_module);
    winmodule_set_cur(&drv_module);
    log_info("Driver caricato: %zu byte", size);

    if(img.entry_point) {
        log_info("Chiamo DllMain(PROCESS_ATTACH)...");
        BOOL ok = ((api_DllMain) img.entry_point)(drv_module.handle, DLL_PROCESS_ATTACH, NULL);
        log_info("DllMain -> %d", ok);
        if(!ok) return 1;
    }

    void *cf = NULL;
    uint32_t hr = ((api_DllGetClassObject) find_dll_export(&img, "DllGetClassObject"))(&CLSID_SynaDriver, &IID_IClassFactory_, &cf);
    log_info("DllGetClassObject -> 0x%08x (%p)", hr, cf);
    if(hr) return 1;

    const struct umdf_iface_info *ide = umdf_iface_by_name("IDriverEntry");
    void *entry = NULL;
    hr = ((cf_CreateInstance) COM_VTBL(cf)[3])(cf, NULL, &ide->iid, &entry);
    log_info("IClassFactory::CreateInstance(IDriverEntry) -> 0x%08x (%p)", hr, entry);
    if(hr) return 1;

    umdf_target_backend = &fake_spi;
    struct com_view *drv_v = umdf_create_driver();
    hr = ((de_OnInitialize) COM_VTBL(entry)[3])(entry, drv_v);
    log_info("IDriverEntry::OnInitialize -> 0x%08x", hr);
    if(hr) return 1;

    struct com_view *init_v = umdf_create_device_init();
    hr = ((de_OnDeviceAdd) COM_VTBL(entry)[4])(entry, drv_v, init_v);
    log_info("IDriverEntry::OnDeviceAdd -> 0x%08x", hr);
    if(hr) return 1;

    /* Risorse come da _CRS ACPI: SPI su SPI0, GPIO di reset in uscita, interrupt GPIO. */
    static CM_PARTIAL_RESOURCE_DESCRIPTOR res[3];
    res[0].Type = CmResourceTypeConnection;
    res[0].u.Connection.Class = CM_RESOURCE_CONNECTION_CLASS_SERIAL;
    res[0].u.Connection.Type = CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI;
    res[0].u.Connection.IdLowPart = 1;
    res[1].Type = CmResourceTypeConnection;
    res[1].u.Connection.Class = CM_RESOURCE_CONNECTION_CLASS_GPIO;
    res[1].u.Connection.Type = CM_RESOURCE_CONNECTION_TYPE_GPIO_IO;
    res[1].u.Connection.IdLowPart = 2;
    res[2].Type = CmResourceTypeInterrupt;
    res[2].Flags = 0; /* level sensitive */
    res[2].u.Interrupt.Vector = 0x5a;
    res[2].u.Interrupt.Affinity = 1;
    struct com_view *raw = umdf_create_resource_list("ResourcesRaw", res, 3);
    struct com_view *trans = umdf_create_resource_list("ResourcesTranslated", res, 3);

    if(umdf_dev.pnp_hw2) {
        hr = ((hw2_OnPrepareHardware) COM_VTBL(umdf_dev.pnp_hw2)[3])(umdf_dev.pnp_hw2, umdf_dev.view3, raw, trans);
        log_info("IPnpCallbackHardware2::OnPrepareHardware -> 0x%08x", hr);
    } else if(umdf_dev.pnp_hw) {
        hr = ((hw_OnPrepareHardware) COM_VTBL(umdf_dev.pnp_hw)[3])(umdf_dev.pnp_hw, umdf_dev.view);
        log_info("IPnpCallbackHardware::OnPrepareHardware -> 0x%08x", hr);
    }
    if(hr) return 1;

    if(umdf_dev.pnp) {
        hr = ((pnp_OnD0Entry) COM_VTBL(umdf_dev.pnp)[3])(umdf_dev.pnp, umdf_dev.view, 5 /* D3Final */);
        log_info("IPnpCallback::OnD0Entry -> 0x%08x", hr);
        if(hr) return 1;
    }
    if(umdf_dev.irq_cfg.OnInterruptEnable) {
        hr = umdf_dev.irq_cfg.OnInterruptEnable(umdf_dev.irq_view, umdf_dev.view);
        log_info("OnInterruptEnable -> 0x%08x", hr);
    }
    if(umdf_dev.pnp_smio) {
        hr = ((smio_fn) COM_VTBL(umdf_dev.pnp_smio)[5])(umdf_dev.pnp_smio, umdf_dev.view);
        log_info("IPnpCallbackSelfManagedIo::OnSelfManagedIoInit -> 0x%08x", hr);
    }
    log_info("Sequenza di avvio completata");

    /* Prima richiesta del servizio biometrico: IOCTL_BIOMETRIC_GET_ATTRIBUTES. */
    uint8_t attrs[4096] = {0};
    size_t info = 0;
    hr = umdf_send_ioctl(0x00440004, NULL, 0, attrs, sizeof(attrs), &info, 15000);
    if(hr == 0) hexdump("[WinBio] attributi", attrs, info < 64 ? info : 64);

    /* IOCTL_BIOMETRIC_RESET e IOCTL_BIOMETRIC_GET_SENSOR_STATUS */
    uint8_t buf[256];
    hr = umdf_send_ioctl(0x00440008, NULL, 0, buf, sizeof(buf), &info, 15000);
    if(hr == 0) hexdump("[WinBio] reset", buf, info);
    hr = umdf_send_ioctl(0x00440010, NULL, 0, buf, sizeof(buf), &info, 15000);
    if(hr == 0) hexdump("[WinBio] stato", buf, info);
    return 0;
}
