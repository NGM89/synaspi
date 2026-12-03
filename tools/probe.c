/* Sonda: carica il driver Windows UMDF 1 del sensore e registra cosa chiede al sistema. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tudor/log.h>
#include "loader.h"
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#include "stub.h"
#include "winapi/api.h"
#include "umdf/iface.h"
#include "umdf/umdf.h"
#include "umdf/winbio.h"
#include <pthread.h>
#include <stdarg.h>
#include <time.h>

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
    if((p->code & 0xfff000) == 0x442000 && p->out && info) {
        hexdump("[adattatore] ioctl out", p->out, info < 64 ? info : 64);
        if(info >= 0x830) hexdump("[adattatore] ioctl out +0x820", (uint8_t *) p->out + 0x820, 16);
    }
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
static NTSTATUS sensor_cancel(void *ctx, OVERLAPPED *ovlp, void *op_ctx) {
    /* NB: non chiamare umdf_cancel_pending() dentro gli argomenti di log_*: la macro tiene LOG_LOCK */
    int n = umdf_cancel_pending();
    log_info("[adattatore] annullamento richiesto: %d richieste passate all'OnCancel del driver", n);
    return STATUS_SUCCESS;
}
static void sensor_cleanup(void *ctx, OVERLAPPED *ovlp, void *op_ctx) { }

__winfnc DWORD WaitForSingleObject(HANDLE handle, DWORD timeout);

static struct winmodule adapter_module = {.name = "synaBscAdapter.dll", .cmdline = "synaBscAdapter.dll", .environ = (const char *[]) {NULL}};

WINBIO_STORAGE_INTERFACE *probe_storage_interface(void);

/* messaggio per l'utente: nel registro, su stderr e in UNA notifica del desktop che resta a
 * schermo e viene aggiornata (stesso id) invece di accumularne tante. */
static void notify(const char *fmt, ...) {
    static unsigned notif_id;
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    log_info("[utente] %s", msg);
    fprintf(stderr, "\n>>> %s <<<\n\n", msg);
    for(char *c = msg; *c; c++) if(*c == '\'' || *c == '\\') *c = ' '; /* il testo va tra apici nella shell */
    if(getenv("SYNASPI_NO_NOTIFY")) return;
    char cmd[512], idarg[32] = "";
    if(notif_id) snprintf(idarg, sizeof(idarg), "-r %u", notif_id);
    snprintf(cmd, sizeof(cmd), "notify-send -p -a Impronta -u critical %s 'Lettore di impronte' '%s' 2>/dev/null", idarg, msg);
    FILE *f = popen(cmd, "r");
    if(f) {
        unsigned id = 0;
        if(fscanf(f, "%u", &id) == 1 && id) notif_id = id;
        pclose(f);
    }
}

void realhw_test_reset(void);
static void *test_reset_thread(void *arg) {
    usleep(atoi(getenv("SYNASPI_TEST_RESET")) * 1000); /* millisecondi */
    realhw_test_reset();
    return NULL;
}

static void *test_cancel_thread(void *arg) {
    WINBIO_PIPELINE *pl = arg;
    usleep(atoi(getenv("SYNASPI_TEST_CANCEL")) * 1000);
    log_info("[collaudo] chiamo sensor->Cancel");
    uint32_t hr = pl->SensorInterface->Cancel(pl);
    log_info("[collaudo] sensor->Cancel -> 0x%08x", hr);
    return NULL;
}

/* dopo un errore del dispositivo (non un dito letto male) il sensore va reinizializzato:
 * è quello che fa il servizio WinBio con IBIO_SENSOR_RESET */
static void recover(WINBIO_PIPELINE *pl) {
    WINBIO_SENSOR_INTERFACE *sensor = pl->SensorInterface;
    uint32_t hr;
    /* il driver inizializza il sensore (patch, canale TLS) solo all'ingresso in D0: dopo un
     * riavvio spontaneo del sensore serve un ciclo di alimentazione D0 -> D3 -> D0 */
    if(umdf_dev.pnp) {
        hr = ((pnp_OnD0Entry) COM_VTBL(umdf_dev.pnp)[4])(umdf_dev.pnp, umdf_dev.view, 4 /* WdfPowerDeviceD3 */);
        log_info("[ripristino] OnD0Exit -> 0x%08x", hr);
        hr = ((pnp_OnD0Entry) COM_VTBL(umdf_dev.pnp)[3])(umdf_dev.pnp, umdf_dev.view, 4 /* da D3 */);
        log_info("[ripristino] OnD0Entry -> 0x%08x", hr);
    }
    hr = sensor->Reset(pl);
    log_info("[ripristino] sensor->Reset -> 0x%08x", hr);
    ULONG st = 0;
    hr = sensor->QueryStatus(pl, &st);
    log_info("[ripristino] QueryStatus -> 0x%08x, stato %u", hr, st);
    hr = sensor->SetMode(pl, 1);
    log_info("[ripristino] SetMode -> 0x%08x", hr);
}

/* un'acquisizione completa: StartCapture, attesa del dito senza limite, FinishCapture.
 * Il chiamante comunica l'esito e poi chiama lift_pause(). */
static uint32_t capture_once(WINBIO_PIPELINE *pl, UCHAR purpose, const char *what, ULONG *reject) {
    WINBIO_SENSOR_INTERFACE *sensor = pl->SensorInterface;
    OVERLAPPED *ov = NULL;
    *reject = 0;
    uint32_t hr = sensor->StartCapture(pl, purpose, &ov);
    log_info("[cattura] %s: StartCapture -> 0x%08x", what, hr);
    if(hr) return hr;
    notify("👉 APPOGGIA il dito (%s)", what);
    if(getenv("SYNASPI_TEST_CANCEL") && *getenv("SYNASPI_TEST_CANCEL")) {
        pthread_t t;
        pthread_create(&t, NULL, test_cancel_thread, pl);
        pthread_detach(t);
    }
    static int test_done;
    if(getenv("SYNASPI_TEST_RESET") && *getenv("SYNASPI_TEST_RESET") && !test_done++) {
        pthread_t t;
        pthread_create(&t, NULL, test_reset_thread, NULL);
        pthread_detach(t);
    }
    if(ov && ov->hEvent) WaitForSingleObject(ov->hEvent, 0xFFFFFFFF);
    hr = sensor->FinishCapture(pl, reject);
    log_info("[cattura] %s: FinishCapture -> 0x%08x, reject 0x%x", what, hr, *reject);
    return hr;
}
/* il driver non aspetta il sollevamento del dito: pausa per lasciare il tempo */
static void lift_pause(void) { sleep(2); }

/* registro interno del driver (fcn 0x180057820: file sorgente, riga, livello), normalmente
 * spento: con SYNASPI_DRVLOG=1 lo deviamo qui per vedere dove falliscono le funzioni */
static __winfnc void drv_internal_log(const char *file, uint32_t line, uint32_t level) {
    const char *f = file ? strrchr(file, '\\') : NULL;
    log_info("[driver] %s:%u (livello %u)", f ? f + 1 : (file ? file : "?"), line, level & 0xff);
}
static void hook_driver_log(uint8_t *base) {
    uint8_t *fn = base + 0x57820;
    uintptr_t pg = (uintptr_t) fn & ~(uintptr_t) 0xfff;
    if(mprotect((void *) pg, 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC)) { log_warn("[driver] mprotect fallita"); return; }
    uint64_t target = (uint64_t) (uintptr_t) drv_internal_log;
    fn[0] = 0x48; fn[1] = 0xb8; memcpy(fn + 2, &target, 8); /* movabs rax, target */
    fn[10] = 0xff; fn[11] = 0xe0;                            /* jmp rax */
    log_info("[driver] registro interno deviato");
}

/* ===================== modalità servizio =====================
 * SYNASPI_SERVER_FD=N: il programma resta attivo e riceve comandi testuali (una riga ciascuno)
 * dal descrittore N (un socket), usato dal servizio D-Bus compatibile con fprintd.
 *   ENROLL <id32hex> <dito 1-10>   -> STAGE n ... ENROLLED | FAIL motivo | CANCELED
 *   VERIFY <id32hex> <dito|0>      -> RETRY motivo ... MATCH | NOMATCH | FAIL motivo | CANCELED
 *   CANCEL                         -> (l'operazione in corso termina con CANCELED)
 *   LIST <id32hex>                 -> FINGERS d1 d2 ...
 *   DELETE <id32hex> <dito|0>      -> OK | NONE
 *   PING                           -> PONG
 * Eventi spontanei: READY (all'avvio), BUSY (comando rifiutato: operazione già in corso). */
int storage_list(const WINBIO_IDENTITY *id, UCHAR *subs, int max);
int storage_delete(const WINBIO_IDENTITY *id, UCHAR sub);

static int srv_fd = -1;
static pthread_mutex_t srv_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int srv_busy, srv_cancel;

static void srv_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    pthread_mutex_lock(&LOG_LOCK);
    fprintf(stderr, "%02d:%02d:%02d [servizio] ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    pthread_mutex_unlock(&LOG_LOCK);
    va_end(ap);
}

static void ev(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    srv_log("-> %s", buf);
    pthread_mutex_lock(&srv_lock);
    dprintf(srv_fd, "%s\n", buf);
    pthread_mutex_unlock(&srv_lock);
}

static bool parse_id(const char *hex, WINBIO_IDENTITY *id) {
    memset(id, 0, sizeof(*id));
    id->Type = WINBIO_ID_TYPE_GUID;
    uint8_t *g = (uint8_t *) &id->TemplateGuid;
    if(!hex || strlen(hex) != 32) return false;
    for(int i = 0; i < 16; i++) if(sscanf(hex + 2 * i, "%2hhx", &g[i]) != 1) return false;
    return true;
}

struct srv_op { WINBIO_PIPELINE *pl; char cmd[16]; WINBIO_IDENTITY id; UCHAR finger; };

/* acquisizione per il servizio: 0 = dito letto, 1 = annullata, 2 = errore del sensore (già ripristinato),
 * 3 = immagine non valida (dito appoggiato male: si riprova senza ripristinare il sensore) */
static int srv_capture(WINBIO_PIPELINE *pl, UCHAR purpose, const char *what) {
    ULONG reject = 0;
    uint32_t hr = capture_once(pl, purpose, what, &reject);
    if(srv_cancel) return 1;
    if(hr == 0x80098008 /* WINBIO_E_BAD_CAPTURE */) { srv_log("immagine non valida (reject 0x%x)", reject); lift_pause(); return 3; }
    if(hr) { srv_log("acquisizione fallita (0x%08x): ripristino il sensore", hr); recover(pl); return srv_cancel ? 1 : 2; }
    return 0;
}

static void srv_enroll(struct srv_op *op) {
    WINBIO_PIPELINE *pl = op->pl;
    WINBIO_SENSOR_INTERFACE *sensor = pl->SensorInterface;
    WINBIO_ENGINE_INTERFACE *engine = pl->EngineInterface;
    uint32_t hr = engine->CreateEnrollment(pl);
    if(hr) { ev("FAIL create-0x%08x", hr); return; }
    int stages = 0, fails = 0, done = 0;
    for(int i = 1; i <= 40 && !done; i++) {
        char what[48];
        snprintf(what, sizeof(what), "registrazione, appoggio %d", i);
        int c = srv_capture(pl, WINBIO_PURPOSE_ENROLL, what);
        if(c == 1) { engine->DiscardEnrollment(pl); ev("CANCELED"); return; }
        if(c == 3) { ev("RETRY retry-scan"); continue; }
        if(c == 2) { if(++fails >= 4) { engine->DiscardEnrollment(pl); ev("FAIL device"); return; } ev("RETRY remove-and-retry"); continue; }
        fails = 0;
        ULONG reject = 0;
        hr = sensor->PushDataToEngine(pl, WINBIO_PURPOSE_ENROLL, 0x20, &reject);
        if(hr) { ev("RETRY retry-scan"); continue; }
        hr = engine->UpdateEnrollment(pl, &reject);
        srv_log("UpdateEnrollment -> 0x%08x, reject 0x%x", hr, reject);
        if(hr == 0x00090001 /* WINBIO_I_MORE_DATA */) ev("STAGE %d", ++stages);
        else if(hr == 0) done = 1;
        else ev("RETRY retry-scan");
        if(!done) lift_pause();
        if(srv_cancel) { engine->DiscardEnrollment(pl); ev("CANCELED"); return; }
    }
    if(!done) { engine->DiscardEnrollment(pl); ev("FAIL too-many-attempts"); return; }
    BOOLEAN dup = 0;
    UCHAR dsub = 0;
    WINBIO_IDENTITY did = {0};
    hr = engine->CheckForDuplicate(pl, &did, &dsub, &dup);
    srv_log("CheckForDuplicate -> 0x%08x, duplicato %d (dito %u)", hr, dup, dsub);
    if(hr == 0 && dup && !(did.Type == op->id.Type && !memcmp(&did.TemplateGuid, &op->id.TemplateGuid, 16) && dsub == op->finger)) {
        engine->DiscardEnrollment(pl);
        ev("FAIL duplicate");
        return;
    }
    storage_delete(&op->id, op->finger); /* una nuova registrazione dello stesso dito sostituisce la vecchia */
    hr = engine->CommitEnrollment(pl, &op->id, op->finger, NULL, 0);
    if(hr) { ev("FAIL commit-0x%08x", hr); return; }
    ev("ENROLLED");
}

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static double last_result; /* istante dell'ultimo esito di verifica */

static void srv_verify(struct srv_op *op) {
    WINBIO_PIPELINE *pl = op->pl;
    WINBIO_SENSOR_INTERFACE *sensor = pl->SensorInterface;
    WINBIO_ENGINE_INTERFACE *engine = pl->EngineInterface;
    UCHAR subs[16];
    int n = storage_list(&op->id, subs, 16);
    if(n == 0) { ev("FAIL no-enrolled-prints"); return; }
    UCHAR finger = op->finger;
    if(finger == 0 && n == 1) finger = subs[0];
    /* dopo un esito pam_fprintd riparte subito con una nuova verifica, ma il dito è ancora
     * appoggiato: leggere subito dà immagini rovinate e ripristini del sensore. Si aspetta
     * che sia passato almeno 1,5 s dall'esito precedente, il tempo di sollevare il dito. */
    for(double w; (w = last_result + 1.5 - now_s()) > 0 && !srv_cancel; ) usleep(w > 0.1 ? 100000 : (useconds_t) (w * 1e6));
    int fails = 0;
    for(;;) {
        int c = srv_capture(pl, WINBIO_PURPOSE_VERIFY, "verifica");
        if(c == 1) { ev("CANCELED"); return; }
        if(c == 3) { ev("RETRY retry-scan"); continue; }
        if(c == 2) { if(++fails >= 4) { ev("FAIL device"); return; } ev("RETRY remove-and-retry"); continue; }
        ULONG reject = 0;
        uint32_t hr = sensor->PushDataToEngine(pl, WINBIO_PURPOSE_VERIFY, 0x20, &reject);
        if(hr) { ev("RETRY retry-scan"); continue; }
        UCHAR *payload = NULL, *hash = NULL;
        SIZE_T psize = 0, hsize = 0;
        if(finger) {
            BOOLEAN match = 0;
            hr = engine->VerifyFeatureSet(pl, &op->id, finger, &match, &payload, &psize, &hash, &hsize, &reject);
            srv_log("VerifyFeatureSet(dito %u) -> 0x%08x, corrispondenza %d", finger, hr, match);
            if(hr == 0 && match) ev("MATCH %u", finger);
            else if(hr == WINBIO_E_NO_MATCH) ev("NOMATCH");
            else if(hr == 0x80098008 /* WINBIO_E_BAD_CAPTURE */ && ++fails < 4) { ev("RETRY retry-scan"); lift_pause(); continue; }
            else ev("FAIL verify-0x%08x", hr);
        } else {
            /* più dita: confronto con ciascuna (VerifyFeatureSet), la stessa strada collaudata
             * del dito singolo; IdentifyFeatureSet rifiutava troppe letture buone */
            UCHAR hit = 0;
            uint32_t bad = 0;
            for(int i = 0; i < n && !hit; i++) {
                BOOLEAN match = 0;
                payload = hash = NULL; psize = hsize = 0;
                hr = engine->VerifyFeatureSet(pl, &op->id, subs[i], &match, &payload, &psize, &hash, &hsize, &reject);
                srv_log("VerifyFeatureSet(dito %u) -> 0x%08x, corrispondenza %d", subs[i], hr, match);
                if(hr == 0 && match) hit = subs[i];
                else if(hr != WINBIO_E_NO_MATCH && !bad) bad = hr;
            }
            if(hit) ev("MATCH %u", hit);
            else if(bad == 0x80098008 /* WINBIO_E_BAD_CAPTURE */ && ++fails < 4) { ev("RETRY retry-scan"); lift_pause(); continue; }
            else if(!bad) ev("NOMATCH");
            else ev("FAIL verify-0x%08x", bad);
        }
        return;
    }
}

static void *srv_worker(void *arg) {
    struct srv_op *op = arg;
    if(!strcmp(op->cmd, "ENROLL")) srv_enroll(op); else { srv_verify(op); last_result = now_s(); }
    free(op);
    srv_busy = 0;
    return NULL;
}

static int server_loop(WINBIO_PIPELINE *pl, int fd) {
    srv_fd = fd;
    setenv("SYNASPI_NO_NOTIFY", "1", 1);
    FILE *in = fdopen(dup(fd), "r");
    if(!in) return 1;
    uint32_t hr = pl->SensorInterface->SetMode(pl, 1);
    srv_log("pronto (SetMode -> 0x%08x)", hr);
    ev("READY");
    char *line = NULL;
    size_t cap = 0;
    while(getline(&line, &cap, in) > 0) {
        line[strcspn(line, "\r\n")] = 0;
        srv_log("<- %s", line);
        char *cmd = strtok(line, " "), *a1 = strtok(NULL, " "), *a2 = strtok(NULL, " ");
        if(!cmd) continue;
        if(!strcmp(cmd, "PING")) { ev("PONG"); continue; }
        if(!strcmp(cmd, "CANCEL")) {
            if(srv_busy) { srv_cancel = 1; pl->SensorInterface->Cancel(pl); }
            continue;
        }
        if(srv_busy) { ev("BUSY"); continue; }
        WINBIO_IDENTITY id;
        if(!parse_id(a1, &id)) { ev("FAIL bad-request"); continue; }
        if(!strcmp(cmd, "LIST")) {
            UCHAR subs[16];
            int n = storage_list(&id, subs, 16);
            char out[128] = "FINGERS";
            for(int i = 0; i < n; i++) snprintf(out + strlen(out), sizeof(out) - strlen(out), " %u", subs[i]);
            ev("%s", out);
        } else if(!strcmp(cmd, "DELETE")) {
            int f = a2 ? atoi(a2) : 0;
            ev(storage_delete(&id, f ? f : WINBIO_SUBTYPE_ANY) ? "OK" : "NONE");
        } else if(!strcmp(cmd, "ENROLL") || !strcmp(cmd, "VERIFY")) {
            int f = a2 ? atoi(a2) : 0;
            if(!strcmp(cmd, "ENROLL") && (f < 1 || f > 10)) { ev("FAIL bad-finger"); continue; }
            struct srv_op *op = calloc(1, sizeof(*op));
            op->pl = pl;
            snprintf(op->cmd, sizeof(op->cmd), "%s", cmd);
            op->id = id;
            op->finger = f;
            srv_busy = 1;
            srv_cancel = 0;
            pthread_t t;
            pthread_create(&t, NULL, srv_worker, op);
            pthread_detach(t);
        } else ev("FAIL unknown-command");
    }
    srv_log("canale chiuso: termino");
    return 0;
}

/* cartella con le DLL del driver Windows (SYNASPI_DRIVER_DIR, predefinita "driver") */
static const char *driver_path(const char *file) {
    static char buf[2][1024];
    static int k;
    const char *dir = getenv("SYNASPI_DRIVER_DIR");
    char *out = buf[k++ & 1];
    snprintf(out, sizeof(buf[0]), "%s/%s", dir && *dir ? dir : "driver", file);
    return out;
}

static int adapter_stage(void) {
    size_t size;
    uint8_t *data = read_file(driver_path("synaBscAdapter.dll"), &size);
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
    pl->StorageInterface = probe_storage_interface();
    pl->StorageInterface->Attach(pl);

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

    if(getenv("SYNASPI_SERVER_FD")) return server_loop(pl, atoi(getenv("SYNASPI_SERVER_FD")));

    /* --- acquisizione, registrazione, verifica ---
     * SYNASPI_CAPTURE=N: N acquisizioni semplici
     * SYNASPI_ENROLL=1:  registra un dito (SYNASPI_FINGER, predefinito 2 = indice destro)
     * SYNASPI_VERIFY=N:  N verifiche contro i modelli salvati */
    int n_capt = getenv("SYNASPI_CAPTURE") ? atoi(getenv("SYNASPI_CAPTURE")) : 0;
    int do_enroll = getenv("SYNASPI_ENROLL") ? atoi(getenv("SYNASPI_ENROLL")) : 0;
    int n_verify = getenv("SYNASPI_VERIFY") ? atoi(getenv("SYNASPI_VERIFY")) : 0;
    UCHAR finger = getenv("SYNASPI_FINGER") ? atoi(getenv("SYNASPI_FINGER")) : 2;
    if(n_capt > 0 || do_enroll || n_verify > 0) STEP(sensor->SetMode(pl, 1 /* WINBIO_SENSOR_BASIC_MODE */));
    for(int i = 1; i <= n_capt; i++) {
        ULONG reject = 0;
        char what[64];
        snprintf(what, sizeof(what), "acquisizione %d/%d", i, n_capt);
        hr = capture_once(pl, WINBIO_PURPOSE_VERIFY, what, &reject);
        notify("✋ Togli il dito (esito 0x%08x)", hr);
        lift_pause();
    }

    WINBIO_IDENTITY ident = {.Type = WINBIO_ID_TYPE_GUID};
    memcpy(&ident.TemplateGuid, "synaspi-utente-1", 16);

    if(do_enroll) {
        STEP(engine->CreateEnrollment(pl));
        int done = 0, fails = 0;
        for(int i = 1; i <= 40 && !done; i++) {
            if(fails >= 4) { notify("⛔ Il sensore non risponde più: interrompo, non serve appoggiare"); break; }
            ULONG reject = 0;
            char what[64];
            snprintf(what, sizeof(what), "registrazione, appoggio %d", i);
            hr = capture_once(pl, WINBIO_PURPOSE_ENROLL, what, &reject);
            if(hr) { fails++; notify("✋ Togli il dito: il sensore si è riavviato, lo ripristino"); recover(pl); lift_pause(); continue; }
            fails = 0;
            hr = sensor->PushDataToEngine(pl, WINBIO_PURPOSE_ENROLL, 0x20 /* WINBIO_DATA_FLAG_RAW */, &reject);
            log_info("[registrazione] PushDataToEngine -> 0x%08x, reject 0x%x", hr, reject);
            if(hr) { notify("✋ Togli il dito: campione scartato (0x%x), si riprova", reject); lift_pause(); continue; }
            hr = engine->UpdateEnrollment(pl, &reject);
            log_info("[registrazione] UpdateEnrollment -> 0x%08x, reject 0x%x", hr, reject);
            if(hr == 0x00090001 /* WINBIO_I_MORE_DATA */) notify("✋ Togli il dito. Appoggio %d ok: riappoggia con un piccolo spostamento", i);
            else if(hr == 0) { done = 1; notify("✅ Registrazione completata (%d appoggi). Togli il dito", i); }
            else notify("✋ Togli il dito: appoggio %d non usato (0x%08x, 0x%x)", i, hr, reject);
            lift_pause();
        }
        if(!done) { log_error("[registrazione] non completata"); notify("⛔ Registrazione non completata: puoi smettere"); engine->DiscardEnrollment(pl); return 1; }
        BOOLEAN dup = 0;
        UCHAR sub = finger;
        WINBIO_IDENTITY dupid = {0};
        hr = engine->CheckForDuplicate(pl, &dupid, &sub, &dup);
        log_info("[registrazione] CheckForDuplicate -> 0x%08x, duplicato %d", hr, dup);
        STEP(engine->CommitEnrollment(pl, &ident, finger, NULL, 0));
        log_info("[registrazione] modello salvato (dito %u)", finger);
        if(n_verify > 0) { notify("✅ Impronta salvata. Ora %d verifiche con lo stesso dito", n_verify); sleep(3); }
    }

    int vfails = 0;
    for(int i = 1; i <= n_verify; i++) {
        ULONG reject = 0;
        char what[64];
        snprintf(what, sizeof(what), "verifica %d/%d", i, n_verify);
        hr = capture_once(pl, WINBIO_PURPOSE_VERIFY, what, &reject);
        if(hr) { notify("✋ Togli il dito: il sensore si è riavviato, lo ripristino"); recover(pl); lift_pause(); if(++vfails < 4) i--; continue; }
        hr = sensor->PushDataToEngine(pl, WINBIO_PURPOSE_VERIFY, 0x20, &reject);
        log_info("[verifica] PushDataToEngine -> 0x%08x, reject 0x%x", hr, reject);
        if(hr) { notify("✋ Togli il dito: campione scartato (0x%x), si riprova", reject); lift_pause(); i--; continue; }
        BOOLEAN match = 0;
        UCHAR *payload = NULL, *hash = NULL;
        SIZE_T psize = 0, hsize = 0;
        hr = engine->VerifyFeatureSet(pl, &ident, finger, &match, &payload, &psize, &hash, &hsize, &reject);
        log_info("[verifica] VerifyFeatureSet -> 0x%08x, corrispondenza %d, reject 0x%x", hr, match, reject);
        notify("✋ Togli il dito. Verifica %d: %s", i, hr == 0 && match ? "✅ RICONOSCIUTO" : hr == WINBIO_E_NO_MATCH ? "❌ non riconosciuto" : "errore");
        lift_pause();
    }
    return 0;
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
    const char *path = argc > 1 ? argv[1] : driver_path("synaWudfBioSPI.dll");
    LOG_LEVEL = getenv("SYNASPI_VERBOSE") ? LOG_VERBOSE : LOG_DEBUG;
    /* in modalità servizio solo avvisi ed errori (salvo SYNASPI_DEBUG_LOG) */
    if(getenv("SYNASPI_SERVER_FD") && !getenv("SYNASPI_DEBUG_LOG") && !getenv("SYNASPI_VERBOSE")) LOG_LEVEL = LOG_WARN;

    size_t size;
    uint8_t *data = read_file(path, &size);
    struct dll_image img;
    if(!load_dll(&img, drv_module.name, data, size)) return 1;
    winmodule_register(&ntdll_module);
    winmodule_register(&drv_module);
    winmodule_set_cur(&drv_module);
    log_info("Driver caricato: %zu byte, base %p", size, img.base_addr);
    if(getenv("SYNASPI_DRVLOG") && *getenv("SYNASPI_DRVLOG")) hook_driver_log(img.base_addr);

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
