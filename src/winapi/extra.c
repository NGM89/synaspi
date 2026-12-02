/* Funzioni Windows aggiuntive richieste dal driver SPI (non presenti in synaTudor). */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <malloc.h>
#include "internal.h"
#include "umdf/iface.h"
typedef struct { uint8_t b[16]; } umdf_uuid_t;

/* --- puntatori codificati: la CRT li usa solo come offuscamento --------- */
__winfnc void *EncodePointer(void *ptr) { return ptr; }
WINAPI(EncodePointer)
__winfnc void *DecodePointer(void *ptr) { return ptr; }
WINAPI(DecodePointer)

/* --- heap ------------------------------------------------------------------ */
#define HEAP_ZERO_MEMORY 0x00000008
__winfnc SIZE_T HeapSize(HANDLE heap, DWORD flags, const void *mem) { return malloc_usable_size((void *) mem); }
WINAPI(HeapSize)
__winfnc void *HeapReAlloc(HANDLE heap, DWORD flags, void *mem, SIZE_T size) {
    size_t old = malloc_usable_size(mem);
    void *n = realloc(mem, size);
    if(!n) { winerr_set_errno(); return NULL; }
    if((flags & HEAP_ZERO_MEMORY) && size > old) memset((char *) n + old, 0, size - old);
    return n;
}
WINAPI(HeapReAlloc)

/* --- tempo ----------------------------------------------------------------- */
__winfnc BOOL QueryPerformanceFrequency(int64_t *freq) { *freq = 1000000000LL; return TRUE; }
WINAPI(QueryPerformanceFrequency)

typedef struct { uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME_;
__winfnc void GetLocalTime(SYSTEMTIME_ *st) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    st->wYear = tm.tm_year + 1900; st->wMonth = tm.tm_mon + 1; st->wDayOfWeek = tm.tm_wday; st->wDay = tm.tm_mday;
    st->wHour = tm.tm_hour; st->wMinute = tm.tm_min; st->wSecond = tm.tm_sec; st->wMilliseconds = ts.tv_nsec / 1000000;
}
WINAPI(GetLocalTime)

__winfnc LONG CompareFileTime(const uint64_t *a, const uint64_t *b) { return *a < *b ? -1 : *a > *b ? 1 : 0; }
WINAPI(CompareFileTime)

/* --- log di debug del driver ---------------------------------------------- */
__winfnc void OutputDebugStringA(const char *s) { log_debug("[driver] %s", s); }
WINAPI(OutputDebugStringA)
__winfnc void OutputDebugStringW(const char16_t *s) {
    char *c = winstr_to_str(s);
    log_debug("[driver] %s", c);
    free(c);
}
WINAPI(OutputDebugStringW)

/* --- handle standard e console: nessuna console ---------------------------- */
#define FILE_TYPE_UNKNOWN 0
__winfnc DWORD GetFileType(HANDLE h) { return FILE_TYPE_UNKNOWN; }
WINAPI(GetFileType)
__winfnc BOOL SetStdHandle(DWORD id, HANDLE h) { return TRUE; }
WINAPI(SetStdHandle)
__winfnc UINT GetConsoleCP(void) { return 65001; }
WINAPI(GetConsoleCP)
__winfnc UINT GetOEMCP(void) { return 437; }
WINAPI(GetOEMCP)
__winfnc BOOL GetConsoleMode(HANDLE h, DWORD *mode) { winerr_set_code(6 /* ERROR_INVALID_HANDLE */); return FALSE; }
WINAPI(GetConsoleMode)

/* --- sessione e processo --------------------------------------------------- */
__winfnc DWORD WTSGetActiveConsoleSessionId(void) { return 1; }
WINAPI(WTSGetActiveConsoleSessionId)
__winfnc DWORD GetProcessVersion(DWORD pid) { return 0x000A0000; } /* Windows 10 */
WINAPI(GetProcessVersion)

__winfnc int lstrcmpA(const char *a, const char *b) { return strcmp(a, b); }
WINAPI(lstrcmpA)

/* --- identità del processo: il driver si aspetta di girare in WUDFHost.exe -- */
__winfnc HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid) {
    log_debug("OpenProcess(access=0x%x, pid=%u)", access, pid);
    return winhandle_create(NULL, NULL); /* chiuso dal driver con CloseHandle */
}
WINAPI(OpenProcess)

static DWORD copy_str_a(char *buf, DWORD size, const char *s) {
    DWORD n = strlen(s);
    if(!buf || size == 0) return 0;
    if(n >= size) n = size - 1;
    memcpy(buf, s, n);
    buf[n] = 0;
    return n;
}
__winfnc DWORD K32GetModuleFileNameExA(HANDLE proc, HANDLE mod, char *buf, DWORD size) {
    log_debug("K32GetModuleFileNameExA(mod=%p)", mod);
    return copy_str_a(buf, size, "C:\\Windows\\System32\\WUDFHost.exe");
}
WINAPI(K32GetModuleFileNameExA)
__winfnc DWORD K32GetProcessImageFileNameA(HANDLE proc, char *buf, DWORD size) {
    return copy_str_a(buf, size, "\\Device\\HarddiskVolume3\\Windows\\System32\\WUDFHost.exe");
}
WINAPI(K32GetProcessImageFileNameA)

/* --- registro eventi: stampato nel log ---------------------------------------- */
__winfnc HANDLE RegisterEventSourceA(const char *server, const char *source) {
    log_debug("RegisterEventSource(%s)", source ? source : "");
    return winhandle_create(NULL, NULL);
}
WINAPI(RegisterEventSourceA)
__winfnc BOOL DeregisterEventSource(HANDLE h) { winhandle_destroy(h); return TRUE; }
WINAPI(DeregisterEventSource)
__winfnc BOOL ReportEventA(HANDLE h, uint16_t type, uint16_t category, DWORD event_id, void *sid, uint16_t num_strings, DWORD data_size, const char **strings, void *data) {
    for(int i = 0; i < num_strings; i++) log_info("[evento %u tipo %u] %s", event_id & 0xffff, type, strings[i]);
    if(!num_strings) log_info("[evento %u tipo %u]", event_id & 0xffff, type);
    return TRUE;
}
WINAPI(ReportEventA)

/* --- ETW (tracciamento di Windows): sessioni finte, nessun evento abilitato ------ */
__winfnc ULONG StartTraceA(uint64_t *handle, const char *name, void *props) { *handle = 1; return 0; }
WINAPI(StartTraceA)
__winfnc ULONG ControlTraceA(uint64_t handle, const char *name, void *props, ULONG code) { return 0; }
WINAPI(ControlTraceA)
__winfnc ULONG EnableTrace(ULONG enable, ULONG flags, ULONG level, const void *guid, uint64_t handle) { return 0; }
WINAPI(EnableTrace)
__winfnc uint64_t GetTraceLoggerHandle(void *buffer) { return 0; }
WINAPI(GetTraceLoggerHandle)
__winfnc ULONG GetTraceEnableFlags(uint64_t handle) { return 0; }
WINAPI(GetTraceEnableFlags)
__winfnc uint8_t GetTraceEnableLevel(uint64_t handle) { return 0; }
WINAPI(GetTraceEnableLevel)
__winfnc ULONG TraceEvent(uint64_t handle, void *header) { return 0; }
WINAPI(TraceEvent)

/* --- sicurezza: il driver prepara ACL per file e oggetti; qui non servono ------- */
__winfnc BOOL AllocateAndInitializeSid(void *auth, uint8_t count, DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, void **sid) {
    *sid = calloc(1, 68);
    ((uint8_t *) *sid)[0] = 1;
    ((uint8_t *) *sid)[1] = count;
    return TRUE;
}
WINAPI(AllocateAndInitializeSid)
__winfnc void *FreeSid(void *sid) { free(sid); return NULL; }
WINAPI(FreeSid)
__winfnc DWORD GetLengthSid(void *sid) { return 8 + 4 * ((uint8_t *) sid)[1]; }
WINAPI(GetLengthSid)
__winfnc BOOL IsValidSid(void *sid) { return sid != NULL; }
WINAPI(IsValidSid)
__winfnc BOOL CopySid(DWORD len, void *dst, void *src) { memcpy(dst, src, len < 68 ? len : 68); return TRUE; }
WINAPI(CopySid)
__winfnc BOOL InitializeSecurityDescriptor(void *sd, DWORD rev) { memset(sd, 0, 40); return TRUE; }
WINAPI(InitializeSecurityDescriptor)
__winfnc BOOL SetSecurityDescriptorDacl(void *sd, BOOL present, void *acl, BOOL defaulted) { return TRUE; }
WINAPI(SetSecurityDescriptorDacl)
__winfnc DWORD SetEntriesInAclA(ULONG count, void *entries, void *old_acl, void **new_acl) { *new_acl = calloc(1, 64); return 0; }
WINAPI(SetEntriesInAclA)
__winfnc BOOL OpenProcessToken(HANDLE proc, DWORD access, HANDLE *token) { *token = winhandle_create(NULL, NULL); return TRUE; }
WINAPI(OpenProcessToken)
__winfnc BOOL LookupPrivilegeValueA(const char *sys, const char *name, uint64_t *luid) { *luid = 20; return TRUE; }
WINAPI(LookupPrivilegeValueA)
__winfnc BOOL AdjustTokenPrivileges(HANDLE token, BOOL disable_all, void *newp, DWORD len, void *prev, DWORD *ret_len) { winerr_set_code(0); return TRUE; }
WINAPI(AdjustTokenPrivileges)

/* --- varie ------------------------------------------------------------------------ */
__winfnc LONG UuidCreate(umdf_uuid_t *uuid) {
    FILE *f = fopen("/dev/urandom", "rb");
    if(!f || fread(uuid, 16, 1, f) != 1) abort();
    fclose(f);
    return 0;
}
WINAPI(UuidCreate)

__winfnc BOOL SetEnvironmentVariableA(const char *name, const char *val) {
    if(val) setenv(name, val, 1); else unsetenv(name);
    return TRUE;
}
WINAPI(SetEnvironmentVariableA)

__winfnc BOOL VerifyVersionInfoA(void *info, DWORD mask, uint64_t cond) { return TRUE; } /* "sì, è Windows 10" */
WINAPI(VerifyVersionInfoA)

__winfnc DWORD GetTimeZoneInformation(void *tzi) { memset(tzi, 0, 172); return 0; /* TIME_ZONE_ID_UNKNOWN */ }
WINAPI(GetTimeZoneInformation)

__winfnc void RaiseException(DWORD code, DWORD flags, DWORD nargs, const uint64_t *args) {
    log_error("RaiseException(0x%08x, flags=0x%x, nargs=%u) dal driver: eccezioni non supportate", code, flags, nargs);
    abort();
}
WINAPI(RaiseException)

__winfnc uint32_t CoCreateInstance(const void *clsid, void *outer, DWORD ctx, const void *iid, void **out) {
    log_warn("CoCreateInstance(%s) non supportata", umdf_guid_str(clsid));
    *out = NULL;
    return 0x80040154u; /* REGDB_E_CLASSNOTREG */
}
WINAPI(CoCreateInstance)
