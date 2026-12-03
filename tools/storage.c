/* Adattatore di archiviazione WinBio minimo (al posto di WinBioStorageAdapter.dll di Windows).
 * Il motore Synaptics salva qui i modelli registrati (blob cifrati prodotti dal sensore) e li
 * rilegge per inviarli al sensore in verifica. File: winroot/winbio/impronte.db
 * Formato: per record, identità (76 byte), sottofattore (1), n. indici (u32) + indici (u32),
 * dimensione modello (u32) + modello, dimensione payload (u32) + payload. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <tudor/log.h>
#include "winapi/api.h"
#include "umdf/iface.h"
#include "umdf/winbio.h"


struct rec {
    WINBIO_IDENTITY id;
    UCHAR sub;
    ULONG *idx; SIZE_T nidx;
    UCHAR *tpl; SIZE_T ntpl;
    UCHAR *pay; SIZE_T npay;
};

static struct rec *recs;
static size_t nrecs;
static size_t *result;      /* indici dei record nell'insieme di risultati corrente */
static size_t nresult, cursor;
static char db_path[512];

static void db_path_init(void) {
    if(db_path[0]) return;
    const char *root = getenv("SYNASPI_WINROOT");
    char dir[400];
    snprintf(dir, sizeof(dir), "%s/winbio", root ? root : "winroot");
    mkdir(dir, 0755);
    snprintf(db_path, sizeof(db_path), "%s/impronte.db", dir);
}

static bool rd(FILE *f, void *p, size_t n) { return n == 0 || fread(p, 1, n, f) == n; }
static void *rdblob(FILE *f, SIZE_T *n, size_t elem) {
    uint32_t c;
    if(!rd(f, &c, 4)) return NULL;
    *n = c;
    void *p = malloc(c * elem + 1);
    if(!rd(f, p, c * elem)) { free(p); return NULL; }
    return p;
}

static void db_load(void) {
    db_path_init();
    FILE *f = fopen(db_path, "rb");
    if(!f) return;
    for(;;) {
        struct rec r = {0};
        if(!rd(f, &r.id, sizeof(r.id)) || !rd(f, &r.sub, 1)) break;
        if(!(r.idx = rdblob(f, &r.nidx, sizeof(ULONG)))) break;
        if(!(r.tpl = rdblob(f, &r.ntpl, 1))) break;
        if(!(r.pay = rdblob(f, &r.npay, 1))) break;
        recs = realloc(recs, (nrecs + 1) * sizeof(*recs));
        recs[nrecs++] = r;
    }
    fclose(f);
    log_info("[archivio] caricati %zu record da %s", nrecs, db_path);
}

static void wrblob(FILE *f, const void *p, SIZE_T n, size_t elem) {
    uint32_t c = n;
    fwrite(&c, 4, 1, f);
    if(n) fwrite(p, elem, n, f);
}

static void db_save(void) {
    db_path_init();
    char tmp[600];
    snprintf(tmp, sizeof(tmp), "%s.tmp", db_path);
    FILE *f = fopen(tmp, "wb");
    if(!f) { log_error("[archivio] impossibile scrivere %s", tmp); return; }
    for(size_t i = 0; i < nrecs; i++) {
        fwrite(&recs[i].id, sizeof(recs[i].id), 1, f);
        fwrite(&recs[i].sub, 1, 1, f);
        wrblob(f, recs[i].idx, recs[i].nidx, sizeof(ULONG));
        wrblob(f, recs[i].tpl, recs[i].ntpl, 1);
        wrblob(f, recs[i].pay, recs[i].npay, 1);
    }
    fclose(f);
    rename(tmp, db_path);
    log_info("[archivio] salvati %zu record in %s", nrecs, db_path);
}

static size_t id_size(const WINBIO_IDENTITY *id) {
    switch(id->Type) {
    case WINBIO_ID_TYPE_GUID: return 4 + sizeof(GUID);
    case WINBIO_ID_TYPE_SID: return 8 + id->AccountSid.Size;
    default: return 4;
    }
}
static bool id_match(const WINBIO_IDENTITY *want, const WINBIO_IDENTITY *have) {
    if(want->Type == WINBIO_ID_TYPE_WILDCARD) return true;
    if(want->Type != have->Type) return false;
    size_t n = id_size(want);
    return n <= sizeof(*want) && memcmp(want, have, n) == 0;
}

static void result_reset(void) { free(result); result = NULL; nresult = cursor = 0; }
static void result_add(size_t i) { result = realloc(result, (nresult + 1) * sizeof(*result)); result[nresult++] = i; }

static __winfnc HRESULT st_ok(WINBIO_PIPELINE *pl) { return S_OK; }
static __winfnc HRESULT st_attach(WINBIO_PIPELINE *pl) {
    log_info("[archivio] Attach");
    if(!recs) db_load();
    return S_OK;
}
static __winfnc HRESULT st_open(WINBIO_PIPELINE *pl, GUID *db, const char16_t *path, const char16_t *cs) { log_info("[archivio] OpenDatabase"); return S_OK; }
static __winfnc HRESULT st_create(WINBIO_PIPELINE *pl, GUID *db, ULONG factor, GUID *fmt, const char16_t *path, const char16_t *cs, SIZE_T nidx, SIZE_T init) { log_info("[archivio] CreateDatabase"); return S_OK; }
static __winfnc HRESULT st_erase(WINBIO_PIPELINE *pl, GUID *db, const char16_t *path, const char16_t *cs) { log_warn("[archivio] EraseDatabase ignorato"); return S_OK; }
static __winfnc HRESULT st_close(WINBIO_PIPELINE *pl) { return S_OK; }
static __winfnc HRESULT st_format(WINBIO_PIPELINE *pl, GUID *fmt, WINBIO_VERSION *ver) {
    log_info("[archivio] GetDataFormat");
    if(fmt) memset(fmt, 0, sizeof(*fmt));
    if(ver) { ver->MajorVersion = 1; ver->MinorVersion = 0; }
    return S_OK;
}
static __winfnc HRESULT st_size(WINBIO_PIPELINE *pl, SIZE_T *avail, SIZE_T *total) {
    if(avail) *avail = 100 - nrecs;
    if(total) *total = 100;
    return S_OK;
}

static __winfnc HRESULT st_add(WINBIO_PIPELINE *pl, WINBIO_STORAGE_RECORD *r) {
    log_info("[archivio] AddRecord: tipo identità %u, sottofattore %u, modello %zu byte, payload %zu byte, %zu indici",
             r->Identity ? r->Identity->Type : 0, r->SubFactor, (size_t) r->TemplateBlobSize, (size_t) r->PayloadBlobSize, (size_t) r->IndexElementCount);
    if(!r->Identity) return E_POINTER;
    for(size_t i = 0; i < nrecs; i++)
        if(recs[i].sub == r->SubFactor && id_match(r->Identity, &recs[i].id)) return WINBIO_E_DUPLICATE_ENROLLMENT;
    struct rec n = {0};
    n.id = *r->Identity;
    n.sub = r->SubFactor;
    n.nidx = r->IndexElementCount; n.idx = malloc(n.nidx * sizeof(ULONG) + 1); if(n.nidx) memcpy(n.idx, r->IndexVector, n.nidx * sizeof(ULONG));
    n.ntpl = r->TemplateBlobSize; n.tpl = malloc(n.ntpl + 1); if(n.ntpl) memcpy(n.tpl, r->TemplateBlob, n.ntpl);
    n.npay = r->PayloadBlobSize; n.pay = malloc(n.npay + 1); if(n.npay) memcpy(n.pay, r->PayloadBlob, n.npay);
    recs = realloc(recs, (nrecs + 1) * sizeof(*recs));
    recs[nrecs++] = n;
    db_save();
    return S_OK;
}

static __winfnc HRESULT st_delete(WINBIO_PIPELINE *pl, WINBIO_IDENTITY *id, UCHAR sub) {
    size_t k = 0, del = 0;
    for(size_t i = 0; i < nrecs; i++) {
        if(id_match(id, &recs[i].id) && (sub == WINBIO_SUBTYPE_ANY || sub == recs[i].sub)) { del++; continue; }
        recs[k++] = recs[i];
    }
    nrecs = k;
    log_info("[archivio] DeleteRecord: %zu eliminati", del);
    result_reset();
    if(!del) return WINBIO_E_DATABASE_NO_SUCH_RECORD;
    db_save();
    return S_OK;
}

static __winfnc HRESULT st_qsubject(WINBIO_PIPELINE *pl, WINBIO_IDENTITY *id, UCHAR sub) {
    result_reset();
    for(size_t i = 0; i < nrecs; i++)
        if(id_match(id, &recs[i].id) && (sub == WINBIO_SUBTYPE_ANY || sub == recs[i].sub)) result_add(i);
    log_info("[archivio] QueryBySubject(tipo %u, sottofattore %u) -> %zu", id ? id->Type : 0, sub, nresult);
    return nresult ? S_OK : WINBIO_E_DATABASE_NO_RESULTS;
}

static __winfnc HRESULT st_qcontent(WINBIO_PIPELINE *pl, UCHAR sub, ULONG idx[], SIZE_T nidx) {
    result_reset();
    for(size_t i = 0; i < nrecs; i++) {
        if(sub != WINBIO_SUBTYPE_ANY && sub != recs[i].sub) continue;
        if(nidx && (nidx != recs[i].nidx || memcmp(idx, recs[i].idx, nidx * sizeof(ULONG)))) continue;
        result_add(i);
    }
    log_info("[archivio] QueryByContent(sottofattore %u, %zu indici) -> %zu", sub, (size_t) nidx, nresult);
    return nresult ? S_OK : WINBIO_E_DATABASE_NO_RESULTS;
}

static __winfnc HRESULT st_count(WINBIO_PIPELINE *pl, SIZE_T *n) { *n = nresult; return S_OK; }
static __winfnc HRESULT st_first(WINBIO_PIPELINE *pl) { cursor = 0; return nresult ? S_OK : WINBIO_E_DATABASE_NO_RESULTS; }
static __winfnc HRESULT st_next(WINBIO_PIPELINE *pl) {
    if(cursor + 1 >= nresult) return WINBIO_E_DATABASE_NO_MORE_RECORDS;
    cursor++;
    return S_OK;
}
static __winfnc HRESULT st_current(WINBIO_PIPELINE *pl, WINBIO_STORAGE_RECORD *out) {
    if(cursor >= nresult) return WINBIO_E_DATABASE_NO_RESULTS;
    struct rec *r = &recs[result[cursor]];
    out->Identity = &r->id;
    out->SubFactor = r->sub;
    out->IndexVector = r->idx; out->IndexElementCount = r->nidx;
    out->TemplateBlob = r->tpl; out->TemplateBlobSize = r->ntpl;
    out->PayloadBlob = r->pay; out->PayloadBlobSize = r->npay;
    log_info("[archivio] GetCurrentRecord #%zu: modello %zu byte", cursor, (size_t) r->ntpl);
    return S_OK;
}

static __winfnc HRESULT st_ctl(WINBIO_PIPELINE *pl, ULONG code, UCHAR *in, SIZE_T nin, UCHAR *out, SIZE_T nout, SIZE_T *got, ULONG *st) { return E_NOTIMPL; }
static __winfnc HRESULT st_power(WINBIO_PIPELINE *pl, ULONG ev) { return S_OK; }
static __winfnc HRESULT st_notify(WINBIO_PIPELINE *pl, BOOLEAN added) { return S_OK; }

static WINBIO_STORAGE_INTERFACE storage_iface;

WINBIO_STORAGE_INTERFACE *probe_storage_interface(void) {
    WINBIO_STORAGE_INTERFACE *s = &storage_iface;
    s->Version.MajorVersion = 1; /* nessuna funzione oltre NotifyPowerChange */
    s->Version.MinorVersion = 0;
    s->Type = 3; /* WINBIO_ADAPTER_TYPE_STORAGE */
    s->Size = sizeof(*s);
    s->Attach = st_attach; s->Detach = st_ok; s->ClearContext = st_ok;
    s->CreateDatabase = st_create; s->EraseDatabase = st_erase; s->OpenDatabase = st_open; s->CloseDatabase = st_close;
    s->GetDataFormat = st_format; s->GetDatabaseSize = st_size;
    s->AddRecord = st_add; s->DeleteRecord = st_delete;
    s->QueryBySubject = st_qsubject; s->QueryByContent = st_qcontent;
    s->GetRecordCount = st_count; s->FirstRecord = st_first; s->NextRecord = st_next; s->GetCurrentRecord = st_current;
    s->ControlUnit = st_ctl; s->ControlUnitPrivileged = st_ctl; s->NotifyPowerChange = st_power;
    s->PipelineInit = st_ok; s->PipelineCleanup = st_ok; s->Activate = st_ok; s->Deactivate = st_ok;
    s->NotifyDatabaseChange = st_notify;
    return s;
}

/* --- accesso diretto per il servizio (elenco ed eliminazione dei dita di un'identità) --- */
int storage_list(const WINBIO_IDENTITY *id, UCHAR *subs, int max) {
    if(!recs) db_load();
    int n = 0;
    for(size_t i = 0; i < nrecs && n < max; i++)
        if(id_match(id, &recs[i].id)) subs[n++] = recs[i].sub;
    return n;
}
int storage_delete(const WINBIO_IDENTITY *id, UCHAR sub) {
    if(!recs) db_load();
    return st_delete(NULL, (WINBIO_IDENTITY *) id, sub) == S_OK;
}
