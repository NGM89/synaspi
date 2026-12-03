#include <stdio.h>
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
#define ERROR_MORE_DATA 234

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

/* --- chiavi simmetriche AES (CryptoAPI) via OpenSSL ------------------------------- */
#include <openssl/evp.h>
#include <openssl/rand.h>

#define KP_IV 1
#define KP_PADDING 3
#define KP_MODE 4
#define CRYPT_MODE_CBC 1
#define CRYPT_MODE_ECB 2

static size_t aes_keylen(ALG_ID alg) {
    switch(alg) {
        case CALG_AES_128: return 16;
        case CALG_AES_192: return 24;
        case CALG_AES_256: return 32;
        default: return 0;
    }
}

static const EVP_CIPHER *aes_cipher(struct crypt_key *k) {
    size_t n = k->plain_size;
    bool ecb = k->mode == CRYPT_MODE_ECB;
    if(n == 16) return ecb ? EVP_aes_128_ecb() : EVP_aes_128_cbc();
    if(n == 24) return ecb ? EVP_aes_192_ecb() : EVP_aes_192_cbc();
    if(n == 32) return ecb ? EVP_aes_256_ecb() : EVP_aes_256_cbc();
    return NULL;
}

__winfnc BOOL CryptGenKey(struct crypt_provider *prov, ALG_ID alg, DWORD flags, struct crypt_key **out) {
    size_t n = aes_keylen(alg);
    if(!n) {
        log_warn("[crypt] CryptGenKey(alg=0x%x, flags=0x%x) non supportata", alg, flags);
        winerr_set_code(NTE_NOT_SUPPORTED);
        return FALSE;
    }
    struct crypt_key *k = calloc(1, sizeof(*k));
    k->prov = prov;
    k->alg = alg;
    k->mode = CRYPT_MODE_CBC;
    k->padding = 1;
    k->plain_size = n;
    k->plain_data = malloc(n);
    RAND_bytes(k->plain_data, n);
    log_debug("[crypt] CryptGenKey AES-%zu", n * 8);
    *out = k;
    return TRUE;
}
WINAPI(CryptGenKey)

__winfnc BOOL CryptGetUserKey(struct crypt_provider *prov, DWORD spec, struct crypt_key **out) {
    log_warn("[crypt] CryptGetUserKey(spec=%u) non implementata", spec);
    winerr_set_code(0x8009000D); /* NTE_NO_KEY */
    return FALSE;
}
WINAPI(CryptGetUserKey)

__winfnc BOOL CryptExportKey(struct crypt_key *key, struct crypt_key *exp_key, DWORD type, DWORD flags, BYTE *data, DWORD *len) {
    if(type != type_PLAINTEXTKEYBLOB || exp_key || !key->plain_data) {
        log_warn("[crypt] CryptExportKey(tipo=%u, flags=0x%x) non supportata", type, flags);
        winerr_set_code(NTE_NOT_SUPPORTED);
        return FALSE;
    }
    DWORD need = sizeof(PLAINTEXTKEYBLOB) + key->plain_size;
    if(!data) { *len = need; return TRUE; }
    if(*len < need) { *len = need; winerr_set_code(ERROR_MORE_DATA); return FALSE; }
    PLAINTEXTKEYBLOB *b = (PLAINTEXTKEYBLOB *) data;
    b->hdr = (BLOBHEADER) {.bType = type_PLAINTEXTKEYBLOB, .bVersion = 2, .aiKeyAlg = key->alg};
    b->dwKeySize = key->plain_size;
    memcpy(b->rgbKeyData, key->plain_data, key->plain_size);
    *len = need;
    return TRUE;
}
WINAPI(CryptExportKey)

/* ultimo testo in chiaro cifrato: il backend hardware lo usa per sapere quale comando
 * viaggia dentro il record TLS successivo */
uint8_t crypt_last_plain[64];
DWORD crypt_last_plain_len;

static BOOL aes_run(struct crypt_key *k, bool enc, BOOL final, BYTE *data, DWORD *len, DWORD buf_len) {
    const EVP_CIPHER *c = aes_cipher(k);
    if(!c) { log_warn("[crypt] chiave non AES (alg 0x%x, %zu byte)", k->alg, k->plain_size); winerr_set_code(NTE_NOT_SUPPORTED); return FALSE; }
    DWORD in = *len;
    bool pad = final && k->padding;
    if(enc) {
        DWORD need = pad ? (in / 16 + 1) * 16 : in;
        if(!data) { *len = need; return TRUE; }
        if(buf_len < need) { *len = need; winerr_set_code(ERROR_MORE_DATA); return FALSE; }
    }
    if(!pad && in % 16) { winerr_set_code(0x80090004); /* NTE_BAD_LEN */ return FALSE; }
    if(enc && data) {
        crypt_last_plain_len = in < sizeof(crypt_last_plain) ? in : sizeof(crypt_last_plain);
        memcpy(crypt_last_plain, data, crypt_last_plain_len);
        char hex[3 * 24 + 1]; int n = 0;
        for(DWORD i = 0; i < in && i < 24; i++) n += sprintf(hex + n, "%02x ", data[i]);
        log_info("[crypt] in chiaro (%u byte): %s", in, hex);
    }
    BYTE last[16] = {0};
    if(!enc && in >= 16) memcpy(last, data + in - 16, 16);
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int o1 = 0, o2 = 0;
    bool ok = EVP_CipherInit_ex(ctx, c, NULL, k->plain_data, k->mode == CRYPT_MODE_ECB ? NULL : k->iv, enc) &&
              EVP_CIPHER_CTX_set_padding(ctx, pad) &&
              EVP_CipherUpdate(ctx, data, &o1, data, in) &&
              EVP_CipherFinal_ex(ctx, data + o1, &o2);
    EVP_CIPHER_CTX_free(ctx);
    if(!ok) { log_warn("[crypt] Crypt%s fallita (len %u, final %d)", enc ? "Encrypt" : "Decrypt", in, final); winerr_set_code(0x80090005); /* NTE_BAD_DATA */ return FALSE; }
    *len = o1 + o2;
    if(final) memcpy(k->iv, k->iv_set, 16);
    else if(enc) memcpy(k->iv, data + *len - 16, 16);
    else memcpy(k->iv, last, 16);
    log_debug("[crypt] Crypt%s AES-%zu %s: %u -> %u byte", enc ? "Encrypt" : "Decrypt", k->plain_size * 8, k->mode == CRYPT_MODE_ECB ? "ECB" : "CBC", in, *len);
    /* SYNASPI_DUMP_DIR: salva i blocchi decifrati grandi (immagini del sensore) per analisi */
    const char *dump = getenv("SYNASPI_DUMP_DIR");
    if(!enc && dump && *dump && *len >= 4096) {
        static int seq;
        char fn[512];
        snprintf(fn, sizeof(fn), "%s/dec-%03d-%u.bin", dump, ++seq, *len);
        FILE *f = fopen(fn, "wb");
        if(f) { fwrite(data, 1, *len, f); fclose(f); log_info("[crypt] salvato %s", fn); }
    }
    return TRUE;
}

__winfnc BOOL CryptEncrypt(struct crypt_key *key, struct crypt_hash *hash, BOOL final, DWORD flags, BYTE *data, DWORD *len, DWORD buf_len) {
    if(hash) log_warn("[crypt] CryptEncrypt con hash non supportato");
    return aes_run(key, true, final, data, len, buf_len);
}
WINAPI(CryptEncrypt)

__winfnc BOOL CryptDecrypt(struct crypt_key *key, struct crypt_hash *hash, BOOL final, DWORD flags, BYTE *data, DWORD *len) {
    if(hash) log_warn("[crypt] CryptDecrypt con hash non supportato");
    return aes_run(key, false, final, data, len, *len);
}
WINAPI(CryptDecrypt)

__winfnc BOOL CryptSetKeyParam(struct crypt_key *key, DWORD param, const BYTE *data, DWORD flags) {
    switch(param) {
        case KP_IV: memcpy(key->iv_set, data, 16); memcpy(key->iv, data, 16); return TRUE;
        case KP_MODE: key->mode = *(const DWORD *) data; log_debug("[crypt] KP_MODE = %u", key->mode); return TRUE;
        case KP_PADDING: key->padding = *(const DWORD *) data; return TRUE;
    }
    log_warn("[crypt] CryptSetKeyParam(param=%u) non supportato", param);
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
