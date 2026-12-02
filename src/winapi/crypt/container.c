/* Contenitori di chiavi CryptoAPI persistenti (PROV_RSA_FULL), es. "VFS key container".
 * Ogni contenitore è una cartella sotto winroot/c/ProgramData/Microsoft/Crypto/RSA/. */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <linux/limits.h>
#include "crypt.h"

#define NTE_BAD_KEYSET 0x80090016
#define NTE_EXISTS 0x8009000F
#define NTE_NOT_SUPPORTED 0x80090029

#define CRYPT_VERIFYCONTEXT 0xF0000000
#define CRYPT_NEWKEYSET 0x8
#define CRYPT_DELETEKEYSET 0x10

struct crypt_container {
    struct crypt_provider base; /* primo campo: compatibile con struct crypt_provider* */
    char *name;
    char dir[PATH_MAX];
};

static void container_dir(const char *name, char *out, size_t size) {
    const char *root = getenv("SYNASPI_WINROOT");
    char safe[256];
    snprintf(safe, sizeof(safe), "%s", name);
    for(char *p = safe; *p; p++) if(*p == '/' || *p == '\\') *p = '_';
    snprintf(out, size, "%s/c/ProgramData/Microsoft/Crypto/RSA/%s", root ? root : "winroot", safe);
}

static void mkdirs(const char *path) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for(char *s = tmp + 1; *s; s++) if(*s == '/') { *s = 0; mkdir(tmp, 0700); *s = '/'; }
    mkdir(tmp, 0700);
}

static void rmtree(const char *dir) {
    char cmd[PATH_MAX + 16];
    /* contiene solo i file delle chiavi creati da noi */
    snprintf(cmd, sizeof(cmd), "%s/key", dir); unlink(cmd);
    snprintf(cmd, sizeof(cmd), "%s/sig", dir); unlink(cmd);
    rmdir(dir);
}

extern struct crypt_provider crypt_prov_rsa_aes;

BOOL crypt_container_acquire(struct crypt_provider **prov, const char *cont_name, const char *prov_name, DWORD prov_type, DWORD flags) {
    char dir[PATH_MAX];
    if((flags & CRYPT_VERIFYCONTEXT) || !cont_name) {
        *prov = &crypt_prov_rsa_aes; /* contesto effimero: nessun contenitore */
        return TRUE;
    }
    container_dir(cont_name, dir, sizeof(dir));
    bool exists = access(dir, F_OK) == 0;

    if(flags & CRYPT_DELETEKEYSET) {
        log_info("[crypt] elimino il contenitore '%s'", cont_name);
        if(exists) rmtree(dir);
        *prov = NULL;
        return TRUE;
    }
    if((flags & CRYPT_NEWKEYSET) && exists) { winerr_set_code(NTE_EXISTS); return FALSE; }
    if(!(flags & CRYPT_NEWKEYSET) && !exists) { winerr_set_code(NTE_BAD_KEYSET); return FALSE; }
    if(flags & CRYPT_NEWKEYSET) {
        mkdirs(dir);
        log_info("[crypt] creato il contenitore '%s' (%s, tipo %u)", cont_name, prov_name ? prov_name : "-", prov_type);
    } else log_debug("[crypt] aperto il contenitore '%s'", cont_name);

    struct crypt_container *c = calloc(1, sizeof(*c));
    c->base = crypt_prov_rsa_aes;
    c->name = strdup(cont_name);
    snprintf(c->dir, sizeof(c->dir), "%s", dir);
    *prov = &c->base;
    return TRUE;
}

/* --- operazioni sulle chiavi non ancora implementate: registrano i parametri ---------- */
__winfnc BOOL CryptGenKey(struct crypt_provider *prov, ALG_ID alg, DWORD flags, struct crypt_key **out) {
    log_warn("[crypt] CryptGenKey(alg=0x%x, flags=0x%x) non implementata", alg, flags);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptGenKey)

__winfnc BOOL CryptGetUserKey(struct crypt_provider *prov, DWORD spec, struct crypt_key **out) {
    log_warn("[crypt] CryptGetUserKey(spec=%u) non implementata", spec);
    winerr_set_code(0x8009000D); /* NTE_NO_KEY */
    return FALSE;
}
WINAPI(CryptGetUserKey)

__winfnc BOOL CryptExportKey(struct crypt_key *key, struct crypt_key *exp_key, DWORD type, DWORD flags, BYTE *data, DWORD *len) {
    log_warn("[crypt] CryptExportKey(tipo=%u, flags=0x%x, len=%u) non implementata", type, flags, len ? *len : 0);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptExportKey)

__winfnc BOOL CryptEncrypt(struct crypt_key *key, struct crypt_hash *hash, BOOL final, DWORD flags, BYTE *data, DWORD *len, DWORD buf_len) {
    log_warn("[crypt] CryptEncrypt(final=%d, flags=0x%x, len=%u, buf=%u) non implementata", final, flags, len ? *len : 0, buf_len);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptEncrypt)

__winfnc BOOL CryptDecrypt(struct crypt_key *key, struct crypt_hash *hash, BOOL final, DWORD flags, BYTE *data, DWORD *len) {
    log_warn("[crypt] CryptDecrypt(final=%d, flags=0x%x, len=%u) non implementata", final, flags, len ? *len : 0);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptDecrypt)

__winfnc BOOL CryptSetKeyParam(struct crypt_key *key, DWORD param, const BYTE *data, DWORD flags) {
    log_warn("[crypt] CryptSetKeyParam(param=%u) non implementata", param);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptSetKeyParam)

__winfnc BOOL CryptSignHashA(struct crypt_hash *hash, DWORD spec, const char *descr, DWORD flags, BYTE *sig, DWORD *len) {
    log_warn("[crypt] CryptSignHashA(spec=%u, flags=0x%x) non implementata", spec, flags);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptSignHashA)

__winfnc BOOL CryptVerifySignatureA(struct crypt_hash *hash, const BYTE *sig, DWORD sig_len, struct crypt_key *pub, const char *descr, DWORD flags) {
    log_warn("[crypt] CryptVerifySignatureA(len=%u, flags=0x%x) non implementata", sig_len, flags);
    winerr_set_code(NTE_NOT_SUPPORTED);
    return FALSE;
}
WINAPI(CryptVerifySignatureA)
