/* Sonda: carica il driver Windows UMDF 1 del sensore e registra cosa chiede al sistema. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tudor/log.h>
#include "loader.h"
#include "winapi/api.h"
#include "umdf/iface.h"

#define DLL_PROCESS_ATTACH 1
typedef __winfnc BOOL (*api_DllMain)(HANDLE, int, void *);
typedef __winfnc uint32_t (*api_DllGetClassObject)(const umdf_guid *, const umdf_guid *, void **);
typedef __winfnc uint32_t (*cf_CreateInstance)(void *self, void *outer, const umdf_guid *riid, void **out);
typedef __winfnc uint32_t (*de_OnInitialize)(void *self, void *driver);
typedef __winfnc uint32_t (*de_OnDeviceAdd)(void *self, void *driver, void *devinit);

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

    struct com_obj *drv = com_obj_new("WdfDriver", NULL);
    struct com_view *drv_v = com_obj_add(drv, "IWDFDriver", NULL);
    hr = ((de_OnInitialize) COM_VTBL(entry)[3])(entry, drv_v);
    log_info("IDriverEntry::OnInitialize -> 0x%08x", hr);
    if(hr) return 1;

    struct com_obj *init = com_obj_new("WdfDeviceInit", NULL);
    struct com_view *init_v = com_obj_add(init, "IWDFDeviceInitialize", NULL);
    hr = ((de_OnDeviceAdd) COM_VTBL(entry)[4])(entry, drv_v, init_v);
    log_info("IDriverEntry::OnDeviceAdd -> 0x%08x", hr);
    return 0;
}
