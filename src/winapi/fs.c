/* File system Windows minimale: i percorsi "C:\..." vengono riportati sotto una cartella
 * radice ($SYNASPI_WINROOT, predefinita ./winroot), così il driver non tocca il resto del
 * disco e si può vedere esattamente cosa legge e scrive. */
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <linux/limits.h>
#include "internal.h"
#include "umdf/umdf.h"

#define ERROR_FILE_NOT_FOUND 2
#define ERROR_NO_MORE_FILES 18
#define ERROR_ALREADY_EXISTS 183

static const char *winroot(void) {
    const char *r = getenv("SYNASPI_WINROOT");
    return r ? r : "winroot";
}

/* Converte un percorso Windows in uno Linux sotto la radice. */
static void map_path(const char *win, char *out, size_t size) {
    char drive = 'c';
    const char *p = win;
    if(p[0] && p[1] == ':') { drive = tolower((unsigned char) p[0]); p += 2; }
    if(strncmp(p, "\\\\?\\", 4) == 0) return map_path(p + 4, out, size);
    int n = snprintf(out, size, "%s/%c/", winroot(), drive);
    while(*p == '\\' || *p == '/') p++;
    for(; *p && n < (int) size - 1; p++) out[n++] = (*p == '\\') ? '/' : *p;
    out[n] = 0;
}

static void mkdirs_parent(const char *path) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for(char *s = tmp + 1; *s; s++) {
        if(*s != '/') continue;
        *s = 0;
        mkdir(tmp, 0755);
        *s = '/';
    }
}

static DWORD copy_out_a(char *buf, DWORD size, const char *s) {
    DWORD n = strlen(s);
    if(n + 1 > size) return n + 1;
    memcpy(buf, s, n + 1);
    return n;
}

/* --- cartelle note ---------------------------------------------------------- */
__winfnc BOOL GetAllUsersProfileDirectoryA(char *buf, DWORD *size) {
    const char *dir = "C:\\ProgramData";
    DWORD need = strlen(dir) + 1;
    if(!buf || *size < need) { *size = need; winerr_set_code(122 /* INSUFFICIENT_BUFFER */); return FALSE; }
    memcpy(buf, dir, need);
    *size = need;
    return TRUE;
}
WINAPI(GetAllUsersProfileDirectoryA)

__winfnc DWORD GetCurrentDirectoryA(DWORD size, char *buf) { return copy_out_a(buf, size, "C:\\Windows\\System32"); }
WINAPI(GetCurrentDirectoryA)

/* --- SHLWAPI ------------------------------------------------------------------ */
__winfnc BOOL PathAppendA(char *path, const char *more) {
    size_t n = strlen(path);
    while(*more == '\\') more++;
    if(n && path[n - 1] != '\\' && *more) strcat(path, "\\");
    strcat(path, more);
    return TRUE;
}
WINAPI(PathAppendA)

__winfnc BOOL PathFileExistsA(const char *path) {
    char lp[PATH_MAX];
    map_path(path, lp, sizeof(lp));
    bool ok = access(lp, F_OK) == 0;
    log_debug("[fs] PathFileExists(%s) -> %d", path, ok);
    return ok;
}
WINAPI(PathFileExistsA)

/* --- cartelle ------------------------------------------------------------------ */
__winfnc BOOL CreateDirectoryA(const char *path, void *attrs) {
    char lp[PATH_MAX];
    map_path(path, lp, sizeof(lp));
    mkdirs_parent(lp);
    log_debug("[fs] CreateDirectory(%s)", path);
    if(mkdir(lp, 0755) == 0) return TRUE;
    if(errno == EEXIST) winerr_set_code(ERROR_ALREADY_EXISTS); else winerr_set_errno();
    return FALSE;
}
WINAPI(CreateDirectoryA)

/* --- file ------------------------------------------------------------------------ */
struct winfs_file { int fd; char *path; };

static NTSTATUS fs_read(struct winfs_file *f, OVERLAPPED *ovlp, off_t off, void *buf, size_t size, void **op_ctx) {
    ssize_t n = read(f->fd, buf, size);
    if(n < 0) return winerr_from_errno();
    winio_complete_overlapped(ovlp, STATUS_SUCCESS, n);
    return STATUS_SUCCESS;
}

static NTSTATUS fs_write(struct winfs_file *f, OVERLAPPED *ovlp, off_t off, const void *buf, size_t size, void **op_ctx) {
    ssize_t n = write(f->fd, buf, size);
    if(n < 0) return winerr_from_errno();
    winio_complete_overlapped(ovlp, STATUS_SUCCESS, n);
    return STATUS_SUCCESS;
}

static void fs_destroy(struct winfs_file *f) {
    close(f->fd);
    free(f->path);
    free(f);
}

#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
enum { CREATE_NEW = 1, CREATE_ALWAYS, OPEN_EXISTING, OPEN_ALWAYS, TRUNCATE_EXISTING };

/* Dispositivi (\\.\...): instradati al backend del bus (SPI). */
static NTSTATUS dev_devctrl(void *ctx, OVERLAPPED *ovlp, ULONG code, const void *in, size_t in_size, void *out, size_t out_size, void **op_ctx) {
    size_t info = 0;
    uint32_t hr = umdf_target_backend ? umdf_target_backend->ioctl(code, in, in_size, out, out_size, &info) : 0x80004005u;
    winio_complete_overlapped(ovlp, hr ? 0xC0000001 : STATUS_SUCCESS, info);
    return STATUS_SUCCESS;
}

__winfnc HANDLE CreateFileA(const char *name, DWORD acc, DWORD share, void *sec, DWORD disp, DWORD flags, HANDLE templ) {
    char lp[PATH_MAX];
    if(strncmp(name, "\\\\.\\", 4) == 0) {
        log_info("[fs] CreateFile su dispositivo %s (flags=0x%x)", name, flags);
        if(!umdf_target_backend || !umdf_target_backend->open || umdf_target_backend->open(name) != 0) {
            winerr_set_code(ERROR_FILE_NOT_FOUND);
            return INVALID_HANDLE_VALUE;
        }
        return winio_create_file(NULL, (flags & 0x40000000) != 0, NULL, NULL, dev_devctrl, NULL, NULL, NULL);
    }
    map_path(name, lp, sizeof(lp));

    int oflags = (acc & GENERIC_WRITE) ? ((acc & GENERIC_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
    switch(disp) {
        case CREATE_NEW: oflags |= O_CREAT | O_EXCL; break;
        case CREATE_ALWAYS: oflags |= O_CREAT | O_TRUNC; break;
        case OPEN_ALWAYS: oflags |= O_CREAT; break;
        case TRUNCATE_EXISTING: oflags |= O_TRUNC; break;
    }
    if(oflags & O_CREAT) mkdirs_parent(lp);
    bool existed = access(lp, F_OK) == 0;
    int fd = open(lp, oflags | O_CLOEXEC, 0644);
    log_debug("[fs] CreateFile(%s, access=0x%x, disp=%u) -> %s", name, acc, disp, fd < 0 ? strerror(errno) : "ok");
    if(fd < 0) { winerr_set_errno(); return INVALID_HANDLE_VALUE; }

    struct winfs_file *f = malloc(sizeof(*f));
    f->fd = fd;
    f->path = strdup(lp);
    winerr_set_code((existed && (disp == CREATE_ALWAYS || disp == OPEN_ALWAYS)) ? ERROR_ALREADY_EXISTS : 0);
    return winio_create_file(f, false, (winio_read_fnc *) fs_read, (winio_write_fnc *) fs_write, NULL, NULL, NULL, (winio_destroy_fnc *) fs_destroy);
}
WINAPI(CreateFileA)

__winfnc HANDLE CreateFileW(const char16_t *name, DWORD access, DWORD share, void *sec, DWORD disp, DWORD flags, HANDLE templ) {
    char *n = winstr_to_str(name);
    HANDLE h = CreateFileA(n, access, share, sec, disp, flags, templ);
    free(n);
    return h;
}
WINAPI(CreateFileW)

__winfnc BOOL SetFilePointerEx(HANDLE h, int64_t dist, int64_t *newpos, DWORD method) {
    struct winfs_file *f = winio_get_file_context(h);
    off_t r = lseek(f->fd, dist, method == 0 ? SEEK_SET : method == 1 ? SEEK_CUR : SEEK_END);
    if(r < 0) { winerr_set_errno(); return FALSE; }
    if(newpos) *newpos = r;
    return TRUE;
}
WINAPI(SetFilePointerEx)

__winfnc BOOL SetEndOfFile(HANDLE h) {
    struct winfs_file *f = winio_get_file_context(h);
    off_t cur = lseek(f->fd, 0, SEEK_CUR);
    if(ftruncate(f->fd, cur) < 0) { winerr_set_errno(); return FALSE; }
    return TRUE;
}
WINAPI(SetEndOfFile)

__winfnc BOOL FlushFileBuffers(HANDLE h) {
    struct winfs_file *f = winio_get_file_context(h);
    fsync(f->fd);
    return TRUE;
}
WINAPI(FlushFileBuffers)

__winfnc BOOL DeleteFileW(const char16_t *name) {
    char *n = winstr_to_str(name), lp[PATH_MAX];
    map_path(n, lp, sizeof(lp));
    log_debug("[fs] DeleteFile(%s)", n);
    free(n);
    if(unlink(lp) == 0) return TRUE;
    winerr_set_errno();
    return FALSE;
}
WINAPI(DeleteFileW)

__winfnc BOOL MoveFileExW(const char16_t *from, const char16_t *to, DWORD flags) {
    char *a = winstr_to_str(from), *b = winstr_to_str(to), la[PATH_MAX], lb[PATH_MAX];
    map_path(a, la, sizeof(la));
    map_path(b, lb, sizeof(lb));
    log_debug("[fs] MoveFileEx(%s -> %s)", a, b);
    free(a); free(b);
    if(rename(la, lb) == 0) return TRUE;
    winerr_set_errno();
    return FALSE;
}
WINAPI(MoveFileExW)

/* --- ricerca file --------------------------------------------------------------- */
typedef struct {
    DWORD dwFileAttributes;
    uint64_t ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    char cFileName[260];
    char cAlternateFileName[14];
} __packed WIN32_FIND_DATAA_;

struct winfs_find { DIR *dir; char dirpath[PATH_MAX]; char pattern[260]; };

static bool find_next(struct winfs_find *fd, WIN32_FIND_DATAA_ *out) {
    struct dirent *e;
    while((e = readdir(fd->dir))) {
        if(fnmatch(fd->pattern, e->d_name, FNM_CASEFOLD) != 0) continue;
        char full[PATH_MAX + 256];
        struct stat st;
        snprintf(full, sizeof(full), "%s/%s", fd->dirpath, e->d_name);
        if(stat(full, &st) != 0) continue;
        memset(out, 0, sizeof(*out));
        out->dwFileAttributes = S_ISDIR(st.st_mode) ? 0x10 : 0x80;
        out->nFileSizeLow = st.st_size & 0xffffffff;
        out->nFileSizeHigh = (uint64_t) st.st_size >> 32;
        uint64_t ft = ((uint64_t) st.st_mtime + 11644473600ULL) * 10000000ULL;
        out->ftCreationTime = out->ftLastAccessTime = out->ftLastWriteTime = ft;
        snprintf(out->cFileName, sizeof(out->cFileName), "%s", e->d_name);
        return true;
    }
    return false;
}

static void find_destroy(struct winfs_find *fd) { closedir(fd->dir); free(fd); }

__winfnc HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA_ *out) {
    char lp[PATH_MAX];
    map_path(pattern, lp, sizeof(lp));
    char *slash = strrchr(lp, '/');
    struct winfs_find *fd = calloc(1, sizeof(*fd));
    snprintf(fd->pattern, sizeof(fd->pattern), "%s", slash + 1);
    *slash = 0;
    snprintf(fd->dirpath, sizeof(fd->dirpath), "%s", lp);
    log_debug("[fs] FindFirstFile(%s)", pattern);
    if(!(fd->dir = opendir(fd->dirpath))) { free(fd); winerr_set_code(3 /* PATH_NOT_FOUND */); return INVALID_HANDLE_VALUE; }
    if(!find_next(fd, out)) { find_destroy(fd); winerr_set_code(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    return winhandle_create(fd, (winhandle_destr_fnc *) find_destroy);
}
WINAPI(FindFirstFileA)

__winfnc HANDLE FindFirstFileExA(const char *pattern, int level, WIN32_FIND_DATAA_ *out, int search_op, void *filter, DWORD flags) {
    return FindFirstFileA(pattern, out);
}
WINAPI(FindFirstFileExA)

__winfnc BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA_ *out) {
    if(find_next(h->data, out)) return TRUE;
    winerr_set_code(ERROR_NO_MORE_FILES);
    return FALSE;
}
WINAPI(FindNextFileA)

__winfnc BOOL FindClose(HANDLE h) { winhandle_destroy(h); return TRUE; }
WINAPI(FindClose)
