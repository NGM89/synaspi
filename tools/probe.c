/* Sonda: carica il driver Windows UMDF 1 del sensore e registra cosa chiede al sistema. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tudor/log.h>
#include "loader.h"
#include <sys/stat.h>
#include <unistd.h>
#include "stub.h"
#include "winapi/api.h"
#include "umdf/iface.h"
#include "umdf/umdf.h"
#include "umdf/winbio.h"
#include <pthread.h>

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
/* SPB_TRANSFER_LIST: {Size, Reserved, TransferCount, Transfers[]}, ogni voce 32 byte:
 * Direction (1 = dal dispositivo, 2 = verso il dispositivo), DelayInUs, Buffer{Format, ..., Address, Length} */
struct spb_entry { uint32_t dir, delay, fmt, pad; uint8_t *addr; uint32_t len, pad2; };
struct spb_list { uint32_t size, reserved, count, pad; struct spb_entry e[]; };

static uint32_t fake_ioctl(ULONG code, const void *in, size_t in_size, void *out, size_t out_size, size_t *info) {
    *info = 0;
    if(code == 0x480004 && in_size >= 1) { log_info("[GPIO finto] pin reset/alimentazione = %u", *(const uint8_t *) in); return S_OK; }
    if((code == 0x41814 || code == 0x41810) && in_size >= 16) {
        const struct spb_list *l = in;
        for(uint32_t i = 0; i < l->count && 16 + 32 * (i + 1) <= in_size; i++) {
            const struct spb_entry *e = &l->e[i];
            if(e->fmt != 1) { log_info("[SPI finto]  voce %u formato %u non decodificato", i, e->fmt); continue; }
            if(e->dir == 2) hexdump("[SPI finto]  -> sensore", e->addr, e->len < 64 ? e->len : 64);
            else { memset(e->addr, 0, e->len); log_info("[SPI finto]  <- sensore %u byte (zeri)", e->len); }
        }
        return S_OK;
    }
    if(code == UMDF_PSEUDO_WRITE) { hexdump("[SPI finto]  W> sensore", in, in_size < 64 ? in_size : 64); *info = in_size; return S_OK; }
    if(code == UMDF_PSEUDO_READ) { memset(out, 0, out_size); log_info("[SPI finto]  R< sensore %zu byte (zeri)", out_size); *info = out_size; return S_OK; }
    log_info("[SPI finto] IOCTL 0x%08x, in %zu byte, out %zu byte", code, in_size, out_size);
    if(in) hexdump("[SPI finto]   in", in, in_size < 256 ? in_size : 256);
    if(out) memset(out, 0, out_size);
    return S_OK;
}

static const struct umdf_target_backend fake_spi = {"finto", fake_open, fake_ioctl};

static uint8_t *read_file(const char *path, size_t *size);
/* --- handle del sensore per l'adattatore: DeviceIoControl -> coda del driver --- */
struct pending_ioctl {
    OVERLAPPED *ovlp; ULONG code;
    void *in, *out; size_t in_size, out_size;
};
static void *ioctl_thread(void *arg) {
    struct pending_ioctl *p = arg;
    size_t info = 0;
    uint32_t hr = umdf_send_ioctl(p->code, p->in, p->in_size, p->out, p->out_size, &info, -1);
    winio_complete_overlapped(p->ovlp, hr == 0 ? STATUS_SUCCESS : 0xC0000001, info);
    free(p->in);
    free(p);
    return NULL;
}
static NTSTATUS sensor_devctrl(void *ctx, OVERLAPPED *ovlp, ULONG code, const void *in, size_t in_size, void *out, size_t out_size, void **op_ctx) {
    struct pending_ioctl *p = calloc(1, sizeof(*p));
    p->ovlp = ovlp; p->code = code; p->in_size = in_size; p->out = out; p->out_size = out_size;
    if(in_size) { p->in = malloc(in_size); memcpy(p->in, in, in_size); }
    if(in_size) hexdump("[adattatore] ioctl in", in, in_size < 128 ? in_size : 128);
    pthread_t t;
    pthread_create(&t, NULL, ioctl_thread, p);
    pthread_detach(t);
    return STATUS_SUCCESS;
}
static NTSTATUS sensor_cancel(void *ctx, OVERLAPPED *ovlp, void *op_ctx) { log_warn("[adattatore] annullamento richiesto"); return STATUS_SUCCESS; }
static void sensor_cleanup(void *ctx, OVERLAPPED *ovlp, void *op_ctx) { }

__winfnc DWORD WaitForSingleObject(HANDLE handle, DWORD timeout);

static struct winmodule adapter_module = {.name = "synaBscAdapter.dll", .cmdline = "synaBscAdapter.dll", .environ = (const char *[]) {NULL}};

static int adapter_stage(void) {
    size_t size;
    uint8_t *data = read_file("driver/synaBscAdapter.dll", &size);
    struct dll_image img;
    if(!load_dll(&img, adapter_module.name, data, size)) return 1;
    winmodule_register(&adapter_module);
    log_info("[adattatore] base %p", img.base_addr);
    winmodule_set_cur(&adapter_module);
    if(img.entry_point) {
        BOOL ok = ((api_DllMain) img.entry_point)(adapter_module.handle, DLL_PROCESS_ATTACH, NULL);
        log_info("[adattatore] DllMain -> %d", ok);
        if(!ok) return 1;
    }
    WINBIO_SENSOR_INTERFACE *sensor = NULL;
    WINBIO_ENGINE_INTERFACE *engine = NULL;
    uint32_t hr = ((api_WbioQuerySensorInterface) find_dll_export(&img, "WbioQuerySensorInterface"))(&sensor);
    log_info("[adattatore] WbioQuerySensorInterface -> 0x%08x", hr);
    if(hr) return 1;
    log_info("[adattatore] interfaccia sensore v%u.%u, tipo %u, %zu byte", sensor->Version.MajorVersion, sensor->Version.MinorVersion, sensor->Type, sensor->Size);
    hr = ((api_WbioQueryEngineInterface) find_dll_export(&img, "WbioQueryEngineInterface"))(&engine);
    log_info("[adattatore] WbioQueryEngineInterface -> 0x%08x", hr);

    WINBIO_PIPELINE *pl = calloc(1, sizeof(*pl));
    pl->SensorInterface = sensor;
    pl->EngineInterface = engine;
    pl->SensorHandle = winio_create_file(NULL, true, NULL, NULL, sensor_devctrl, sensor_cancel, sensor_cleanup, NULL);
    pl->EngineHandle = INVALID_HANDLE_VALUE;
    pl->StorageHandle = INVALID_HANDLE_VALUE;

#define STEP(call) do { log_info("[adattatore] %s...", #call); hr = call; log_info("[adattatore] %s -> 0x%08x", #call, hr); if(hr) return 1; } while(0)
    STEP(sensor->Attach(pl));
    if(sensor->Version.MajorVersion >= 4) STEP(sensor->PipelineInit(pl)); /* assente nella v1.0 */
    STEP(sensor->Reset(pl));
    if(sensor->Version.MajorVersion >= 4) STEP(sensor->Activate(pl));
    ULONG status = 0;
    STEP(sensor->QueryStatus(pl, &status));
    log_info("[adattatore] stato del sensore: %u", status);

    if(engine) {
        log_info("[adattatore] interfaccia motore v%u.%u, %zu byte", engine->Version.MajorVersion, engine->Version.MinorVersion, engine->Size);
        STEP(engine->Attach(pl));
        if(engine->Version.MajorVersion >= 4) STEP(engine->PipelineInit(pl));
        if(engine->Version.MajorVersion >= 4) STEP(engine->Activate(pl));
        STEP(sensor->QueryStatus(pl, &status));
        log_info("[adattatore] stato del sensore dopo il motore: %u", status);
    }

    /* --- acquisizione (SYNASPI_CAPTURE=N: N acquisizioni, attesa del dito senza limite) --- */
    int n_capt = getenv("SYNASPI_CAPTURE") ? atoi(getenv("SYNASPI_CAPTURE")) : 0;
    if(n_capt > 0) {
        mkdir("captures", 0755);
        STEP(sensor->SetMode(pl, 1 /* WINBIO_SENSOR_BASIC_MODE */));
    }
    for(int i = 1; i <= n_capt; i++) {
        OVERLAPPED *ov = NULL;
        STEP(sensor->StartCapture(pl, WINBIO_PURPOSE_VERIFY, &ov));
        fprintf(stderr, "\n>>> [%d/%d] APPOGGIA IL DITO SUL LETTORE (attendo senza limite di tempo) <<<\n\n", i, n_capt);
        log_info("[cattura] %d/%d: in attesa del dito (overlapped %p)", i, n_capt, ov);
        if(ov && ov->hEvent) WaitForSingleObject(ov->hEvent, 0xFFFFFFFF);
        log_info("[cattura] evento ricevuto, stato overlapped 0x%lx, %lu byte", (unsigned long) ov->Internal, (unsigned long) ov->InternalHigh);
        ULONG reject = 0;
        hr = sensor->FinishCapture(pl, &reject);
        log_info("[cattura] FinishCapture -> 0x%08x, reject 0x%x", hr, reject);
        fprintf(stderr, "\n>>> [%d/%d] puoi togliere il dito (esito 0x%08x, reject 0x%x) <<<\n\n", i, n_capt, hr, reject);
        WINBIO_BIR *bir = NULL;
        SIZE_T bsize = 0;
        uint32_t he = sensor->ExportSensorData(pl, &bir, &bsize);
        log_info("[cattura] ExportSensorData -> 0x%08x, %zu byte", he, (size_t) bsize);
        if(he == 0 && bir && bsize) {
            char fn[64];
            snprintf(fn, sizeof(fn), "captures/campione-%02d.bir", i);
            FILE *f = fopen(fn, "wb");
            if(f) { fwrite(bir, 1, bsize, f); fclose(f); log_info("[cattura] salvato %s", fn); }
            hexdump("[cattura] BIR", bir, bsize < 128 ? bsize : 128);
        }
        sleep(1);
    }
    return 0;
}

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
    log_info("Driver caricato: %zu byte, base %p", size, img.base_addr);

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
    bool real_hw = getenv("SYNASPI_BACKEND") && !strcmp(getenv("SYNASPI_BACKEND"), "real");
    if(real_hw) { umdf_target_backend = &realhw_backend; log_warn("*** backend HARDWARE REALE ***"); }
    struct com_view *drv_v = umdf_create_driver();
    hr = ((de_OnInitialize) COM_VTBL(entry)[3])(entry, drv_v);
    log_info("IDriverEntry::OnInitialize -> 0x%08x", hr);
    if(getenv("SYNASPI_TRACE")) trace_dump("DllMain + OnInitialize");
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
        if(real_hw) realhw_start_irq();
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

    if(getenv("SYNASPI_TRY_IOCTL")) {
        ULONG code = strtoul(getenv("SYNASPI_TRY_IOCTL"), NULL, 16);
        static uint8_t tin[4096], tout[65536];
        hr = umdf_send_ioctl(code, tin, 64, tout, sizeof(tout), &info, 10000);
        if(hr == 0) hexdump("[prova] risposta", tout, info < 96 ? info : 96);
        return 0;
    }

    return adapter_stage();
}
