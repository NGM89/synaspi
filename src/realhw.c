/* Backend hardware reale: SPI via spidev, pin di reset e di interrupt via libgpiod.
 * Attivato con SYNASPI_BACKEND=real. Accetta solo le IOCTL note (scrittura pin GPIO,
 * SPB full duplex / sequenza); tutte le altre vengono rifiutate. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <time.h>
#include <linux/spi/spidev.h>
#include <dirent.h>
#include <gpiod.h>
#include <tudor/log.h>
#include "winapi/api.h"
#include "umdf/umdf.h"

/* Valori predefiniti: HP Pavilion 84BC (BIOS F.32), gli unici provati. Su altri modelli si
 * impostano con le variabili d'ambiente (vedi dist/synaspi.conf e README):
 *   SYNASPI_SPIDEV, SYNASPI_GPIOCHIP, SYNASPI_RESET_LINE, SYNASPI_IRQ_LINE, SYNASPI_SPI_HZ */
#define SPI_DEV_DEFAULT "/dev/spidev1.0"
#define GPIO_CHIP env_str("SYNASPI_GPIOCHIP", "/dev/gpiochip0")
#define PIN_RESET env_uint("SYNASPI_RESET_LINE", 108) /* GFPS: _SB.GNUM(0x0403000C) */
#define PIN_IRQ env_uint("SYNASPI_IRQ_LINE", 105)     /* GFPI: _SB.GNUM(0x04030009), livello attivo basso */
#define SPI_HZ 10000000 /* dal _CRS: 10 MHz, modo 0, 8 bit */

static const char *env_str(const char *name, const char *def) {
    const char *v = getenv(name);
    return v && *v ? v : def;
}
static unsigned env_uint(const char *name, unsigned def) {
    const char *v = getenv(name);
    return v && *v ? (unsigned) strtoul(v, NULL, 0) : def;
}

#define IOCTL_GPIO_WRITE_PINS 0x480004
#define IOCTL_SPB_FULL_DUPLEX 0x41814
#define IOCTL_SPB_EXECUTE_SEQUENCE 0x41810

static int spi_fd = -1;
static struct gpiod_chip *chip;
static struct gpiod_line_request *reset_req, *irq_req;
static pthread_mutex_t bus_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned long n_xfer;
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

struct spb_entry { uint32_t dir, delay, fmt, pad; uint8_t *addr; uint32_t len, pad2; };
struct spb_list { uint32_t size, reserved, count, pad; struct spb_entry e[]; };

static struct gpiod_line_request *request_line(unsigned pin, bool output, int value, const char *who) {
    struct gpiod_line_settings *s = gpiod_line_settings_new();
    if(output) {
        gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_OUTPUT);
        gpiod_line_settings_set_output_value(s, value ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
    } else gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_INPUT);
    struct gpiod_line_config *lc = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lc, &pin, 1, s);
    struct gpiod_request_config *rc = gpiod_request_config_new();
    gpiod_request_config_set_consumer(rc, who);
    struct gpiod_line_request *r = gpiod_chip_request_lines(chip, rc, lc);
    gpiod_request_config_free(rc);
    gpiod_line_config_free(lc);
    gpiod_line_settings_free(s);
    return r;
}

static int current_value(unsigned pin) {
    struct gpiod_line_info *i = gpiod_chip_get_line_info(chip, pin);
    int out = i && gpiod_line_info_get_direction(i) == GPIOD_LINE_DIRECTION_OUTPUT;
    if(i) gpiod_line_info_free(i);
    if(!out) return 1;
    /* leggere il valore di un'uscita senza riconfigurarla: richiesta "as-is" */
    struct gpiod_line_settings *s = gpiod_line_settings_new();
    struct gpiod_line_config *lc = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lc, &pin, 1, s);
    struct gpiod_line_request *r = gpiod_chip_request_lines(chip, NULL, lc);
    int v = r ? gpiod_line_request_get_value(r, pin) : 1;
    if(r) gpiod_line_request_release(r);
    gpiod_line_config_free(lc);
    gpiod_line_settings_free(s);
    return v == GPIOD_LINE_VALUE_ACTIVE;
}

static uint32_t real_open(const char *path) {
    if(strstr(path, "0000000000000001")) {
        /* nodo spidev: SYNASPI_SPIDEV, altrimenti quello collegato al dispositivo ACPI
         * (SYNASPI_ACPI_DEV, predefinito spi-SYNA8007:00) da tools/hw-setup.sh */
        static char found[300];
        const char *dev = getenv("SYNASPI_SPIDEV");
        if(!dev || !*dev) {
            char dir[256];
            snprintf(dir, sizeof(dir), "/sys/bus/spi/devices/%s/spidev", env_str("SYNASPI_ACPI_DEV", "spi-SYNA8007:00"));
            DIR *d = opendir(dir);
            struct dirent *e;
            while(d && (e = readdir(d))) if(!strncmp(e->d_name, "spidev", 6)) snprintf(found, sizeof(found), "/dev/%s", e->d_name);
            if(d) closedir(d);
            dev = *found ? found : SPI_DEV_DEFAULT;
        }
        spi_fd = open(dev, O_RDWR);
        if(spi_fd < 0) { log_error("[HW] apertura %s: %s", dev, strerror(errno)); return 0x80070005; }
        uint8_t mode = SPI_MODE_0, bits = 8;
        uint32_t hz = SPI_HZ;
        if(getenv("SYNASPI_SPI_HZ")) hz = atoi(getenv("SYNASPI_SPI_HZ"));
        if(ioctl(spi_fd, SPI_IOC_WR_MODE, &mode) < 0 || ioctl(spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
           ioctl(spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0) {
            log_error("[HW] configurazione SPI: %s", strerror(errno));
            return 0x80004005;
        }
        log_info("[HW] SPI aperto: %s, modo 0, 8 bit, %u Hz", dev, hz);
        return S_OK;
    }
    if(strstr(path, "0000000000000002")) {
        if(!chip && !(chip = gpiod_chip_open(GPIO_CHIP))) { log_error("[HW] apertura %s: %s", GPIO_CHIP, strerror(errno)); return 0x80070005; }
        int v = current_value(PIN_RESET);
        reset_req = request_line(PIN_RESET, true, v, "synaspi-reset");
        if(!reset_req) { log_error("[HW] richiesta linea %d: %s", PIN_RESET, strerror(errno)); return 0x80070005; }
        log_info("[HW] pin di reset %d acquisito (valore attuale %d)", PIN_RESET, v);
        return S_OK;
    }
    log_error("[HW] apertura rifiutata: %s", path);
    return 0x80070002;
}

static bool cmd_allowed(uint8_t cmd);

static void xfer_log(const char *dir, const uint8_t *b, uint32_t len) {
    char line[3 * 32 + 8];
    int n = 0;
    for(uint32_t i = 0; i < len && i < 32; i++) n += sprintf(line + n, "%02x ", b[i]);
    log_info("[HW] %10.1f  %s %4u byte: %s%s", now_ms(), dir, len, line, len > 32 ? "..." : "");
}

static uint32_t real_ioctl(ULONG code, const void *in, size_t in_size, void *out, size_t out_size, size_t *info) {
    *info = 0;
    if(code == IOCTL_GPIO_WRITE_PINS) {
        if(!reset_req || in_size < 1) return 0x80070057;
        int v = *(const uint8_t *) in & 1;
        /* limite di sicurezza: il driver ripete all'infinito il ciclo reset/inizializzazione
         * quando qualcosa fallisce; più di SYNASPI_MAX_RESETS (predefinito 3) reset entro
         * 2 minuti -> ci si ferma. A finestra, non sull'intera vita del processo: il servizio
         * gira per giorni e i ripristini occasionali dopo un'acquisizione fallita sono normali. */
        static int resets;
        static double window_start;
        int max = getenv("SYNASPI_MAX_RESETS") ? atoi(getenv("SYNASPI_MAX_RESETS")) : 3;
        if(v == 0) {
            double t = now_ms();
            if(resets == 0 || t - window_start > 120000.0) { resets = 0; window_start = t; }
            if(++resets > max) {
                log_error("[HW] %d reset in %.0f s: arresto per non ripetere i comandi all'infinito", resets, (t - window_start) / 1000.0);
                gpiod_line_request_set_value(reset_req, PIN_RESET, GPIOD_LINE_VALUE_ACTIVE);
                /* niente fflush(NULL): bloccherebbe se un altro thread tiene il lock di stdout */
                _exit(3);
            }
        }
        log_info("[HW] %10.1f pin di reset = %d", now_ms(), v);
        gpiod_line_request_set_value(reset_req, PIN_RESET, v ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
        return S_OK;
    }
    if((code == IOCTL_SPB_FULL_DUPLEX || code == IOCTL_SPB_EXECUTE_SEQUENCE) && in_size >= 16 && spi_fd >= 0) {
        const struct spb_list *l = in;
        if(l->count < 1 || l->count > 8 || 16 + 32 * l->count > in_size) return 0x80070057;
        struct spi_ioc_transfer t[8];
        memset(t, 0, sizeof(t));
        int nt = 0;
        size_t total = 0;
        if(code == IOCTL_SPB_FULL_DUPLEX) {
            /* sempre due buffer: scrittura e lettura simultanee */
            if(l->count != 2 || l->e[0].dir != 2 || l->e[1].dir != 1 || l->e[0].fmt != 1 || l->e[1].fmt != 1) return 0x80070057;
            uint32_t len = l->e[0].len > l->e[1].len ? l->e[0].len : l->e[1].len;
            uint8_t *tx = calloc(1, len), *rx = calloc(1, len);
            memcpy(tx, l->e[0].addr, l->e[0].len);
            t[0] = (struct spi_ioc_transfer) {.tx_buf = (uintptr_t) tx, .rx_buf = (uintptr_t) rx, .len = len, .delay_usecs = l->e[0].delay};
            pthread_mutex_lock(&bus_lock);
            int r = ioctl(spi_fd, SPI_IOC_MESSAGE(1), t);
            pthread_mutex_unlock(&bus_lock);
            n_xfer++;
            xfer_log("->", l->e[0].addr, l->e[0].len);
            if(r < 0) { log_error("[HW] trasferimento SPI: %s", strerror(errno)); free(tx); free(rx); return 0x8007001F; }
            memcpy(l->e[1].addr, rx, l->e[1].len);
            xfer_log("<-", l->e[1].addr, l->e[1].len);
            free(tx); free(rx);
            *info = l->e[0].len + l->e[1].len;
            return S_OK;
        }
        for(uint32_t i = 0; i < l->count; i++) {
            const struct spb_entry *e = &l->e[i];
            if(e->fmt != 1) return 0x80070057;
            t[nt].len = e->len;
            t[nt].delay_usecs = e->delay;
            if(e->dir == 2) t[nt].tx_buf = (uintptr_t) e->addr; else t[nt].rx_buf = (uintptr_t) e->addr;
            total += e->len;
            nt++;
        }
        pthread_mutex_lock(&bus_lock);
        int r = ioctl(spi_fd, SPI_IOC_MESSAGE(nt), t);
        pthread_mutex_unlock(&bus_lock);
        n_xfer++;
        for(uint32_t i = 0; i < l->count; i++) xfer_log(l->e[i].dir == 2 ? "->" : "<-", l->e[i].addr, l->e[i].len);
        if(r < 0) { log_error("[HW] sequenza SPI: %s", strerror(errno)); return 0x8007001F; }
        *info = total;
        return S_OK;
    }
    if((code == UMDF_PSEUDO_WRITE && in && in_size) || (code == UMDF_PSEUDO_READ && out && out_size)) {
        bool wr = code == UMDF_PSEUDO_WRITE;
        size_t len = wr ? in_size : out_size;
        if(wr) {
            const uint8_t *b = in;
            extern uint8_t crypt_last_plain[64];
            extern DWORD crypt_last_plain_len;
            bool tls = len >= 6 && b[0] == 0x02 && b[2] == 0x03 && b[3] == 0x03 && b[1] >= 0x14 && b[1] <= 0x17;
            if(tls && b[1] != 0x17) {
                log_info("[HW] record TLS di controllo (tipo 0x%02x)", b[1]); /* handshake, change cipher spec, alert */
            } else if(tls) {
                uint8_t inner = crypt_last_plain_len ? crypt_last_plain[0] : 0;
                log_info("[HW] record TLS dati: comando interno 0x%02x", inner);
                bool ok = crypt_last_plain_len && (cmd_allowed(inner) || inner == 0x07);
                /* 0x05 02 00 = riavvio software del sensore (come il reset GPIO): il driver lo usa
                 * per riprendersi quando il sensore smette di rispondere */
                if(inner == 0x05) ok = crypt_last_plain_len >= 3 && crypt_last_plain[1] == 0x02 && crypt_last_plain[2] == 0x00;
                /* 0x04 e 0x52: comandi di un solo byte che il driver manda quando annulla
                 * un'acquisizione (vfmCapture -> scsSensorDevice). Ammessi solo senza dati.
                 * Testo in chiaro del record = comando + MAC (32) + riempimento CBC (ultimo byte = lunghezza). */
                if(inner == 0x04 || inner == 0x52) {
                    DWORD n = crypt_last_plain_len;
                    int content = (n >= 33 && n <= 64) ? (int) n - crypt_last_plain[n - 1] - 1 - 32 : -1;
                    ok = content == 1;
                    log_info("[HW]   comando di annullamento 0x%02x, %d byte di contenuto %s", inner, content, ok ? "(ammesso)" : "(NON ammesso)");
                }
                if(inner == 0x08) { /* poke: solo registri volatili 0x8xxxxxxx */
                    uint32_t addr = crypt_last_plain[1] | crypt_last_plain[2] << 8 | crypt_last_plain[3] << 16 | (uint32_t) crypt_last_plain[4] << 24;
                    ok = crypt_last_plain_len >= 5 && (addr & 0xF0000000u) == 0x80000000u;
                    log_info("[HW]   poke all'indirizzo 0x%08x %s", addr, ok ? "(registro, ammesso)" : "(NON ammesso)");
                }
                if(!getenv("SYNASPI_TLS_OK") || !ok) {
                    xfer_log("BLOCCATO", b, len);
                    log_warn("[HW] comando TLS interno 0x%02x NON inviato", inner);
                    return 0x80070005;
                }
            } else if(len == 4 && b[0] == 0x02 && b[1] == 0x05 && b[2] == 0x02 && b[3] == 0x00) {
                log_info("[HW] riavvio software del sensore (05 02 00)");
            } else if(len < 2 || b[0] != 0x02 || !cmd_allowed(b[1])) {
                xfer_log("BLOCCATO", b, len);
                log_warn("[HW] comando 0x%02x NON inviato (non nella lista ammessa)", len >= 2 ? b[1] : 0);
                return 0x80070005; /* E_ACCESSDENIED */
            }
        }
        if(len > 1 << 20) return 0x80070057;
        struct spi_ioc_transfer t = {.len = len};
        if(wr) t.tx_buf = (uintptr_t) in; else t.rx_buf = (uintptr_t) out;
        pthread_mutex_lock(&bus_lock);
        int r = ioctl(spi_fd, SPI_IOC_MESSAGE(1), &t);
        pthread_mutex_unlock(&bus_lock);
        n_xfer++;
        xfer_log(wr ? "W>" : "R<", wr ? in : out, len);
        if(r < 0) { log_error("[HW] %s SPI: %s", wr ? "scrittura" : "lettura", strerror(errno)); return 0x8007001F; }
        *info = len;
        return S_OK;
    }
    log_warn("[HW] IOCTL 0x%08x rifiutata (in %zu, out %zu)", code, in_size, out_size);
    return 0x80070001; /* ERROR_INVALID_FUNCTION */
}

/* Comandi del sensore ammessi (frame di scrittura "02 <cmd> ..."). Tutto il resto viene
 * bloccato: in particolare scritture/cancellazioni della flash e il pairing.
 *  0x01 versione, 0x19 info di avvio, 0x57 (lettura stato, 2 byte di argomento),
 *  0x06 carica patch in RAM (tabella interna al driver), 0x1a scarica patch,
 *  0x44 canale TLS, 0x75 stato (10 byte), 0x6f interrogazione (>=4 KB), 0x02 configurazione
 *  di acquisizione ("line update"), 0x51 lettura buffer. Dentro TLS anche 0x07 (peek) e 0x08
 *  (poke, solo registri 0x8xxxxxxx). Il pairing (0x4f, 0x50) va abilitato esplicitamente.
 * SYNASPI_ALLOW="xx,yy" aggiunge comandi (esadecimali). */
static bool cmd_allowed(uint8_t cmd) {
    static const uint8_t base[] = {0x01, 0x19, 0x57, 0x06, 0x1a, 0x44, 0x75, 0x6f, 0x02, 0x51};
    for(size_t i = 0; i < sizeof(base); i++) if(base[i] == cmd) return true;
    const char *extra = getenv("SYNASPI_ALLOW");
    if(extra) {
        char buf[256], *save = NULL;
        snprintf(buf, sizeof(buf), "%s", extra);
        for(char *t = strtok_r(buf, ",", &save); t; t = strtok_r(NULL, ",", &save))
            if((uint8_t) strtoul(t, NULL, 16) == cmd) return true;
    }
    return false;
}

const struct umdf_target_backend realhw_backend = {"reale", real_open, real_ioctl};

/* --- interrupt: il _CRS dichiara GpioInt(Level, ActiveLow) ma a runtime imposta
 * GLVL=0 (attivo alto) e GTRG=1 (fronte): quindi è sul fronte di salita. Una chiamata
 * all'ISR del driver per ogni fronte. */
static void *irq_thread(void *arg) {
    struct gpiod_edge_event_buffer *buf = gpiod_edge_event_buffer_new(16);
    unsigned long n = 0;
    for(;;) {
        int r = gpiod_line_request_wait_edge_events(irq_req, -1);
        if(r <= 0) continue;
        int k = gpiod_line_request_read_edge_events(irq_req, buf, 16);
        for(int i = 0; i < k; i++) {
            if(++n <= 40 || n % 100 == 0) log_info("[HW] %10.1f interrupt #%lu", now_ms(), n);
            pthread_mutex_lock(umdf_obj_lock(umdf_dev.irq_view->obj));
            umdf_dev.irq_cfg.OnInterruptIsr(umdf_dev.irq_view, 0, 0);
            pthread_mutex_unlock(umdf_obj_lock(umdf_dev.irq_view->obj));
        }
    }
    return NULL;
}

/* solo per collaudo: simula un riavvio spontaneo del sensore (impulso sul pin di reset, come
 * quello che il driver fa a ogni avvio) per verificare che il driver sappia riprendersi */
void realhw_test_reset(void) {
    if(!reset_req) return;
    log_warn("[HW] %10.1f COLLAUDO: impulso di reset simulato", now_ms());
    gpiod_line_request_set_value(reset_req, PIN_RESET, GPIOD_LINE_VALUE_INACTIVE);
    usleep(5000);
    gpiod_line_request_set_value(reset_req, PIN_RESET, GPIOD_LINE_VALUE_ACTIVE);
}

void realhw_start_irq(void) {
    if(!umdf_dev.irq_view || !umdf_dev.irq_cfg.OnInterruptIsr) return;
    if(!chip && !(chip = gpiod_chip_open(GPIO_CHIP))) return;
    struct gpiod_line_settings *s = gpiod_line_settings_new();
    gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_INPUT);
    gpiod_line_settings_set_edge_detection(s, GPIOD_LINE_EDGE_RISING);
    unsigned pin = PIN_IRQ;
    struct gpiod_line_config *lc = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lc, &pin, 1, s);
    struct gpiod_request_config *rc = gpiod_request_config_new();
    gpiod_request_config_set_consumer(rc, "synaspi-irq");
    irq_req = gpiod_chip_request_lines(chip, rc, lc);
    gpiod_request_config_free(rc);
    gpiod_line_config_free(lc);
    gpiod_line_settings_free(s);
    if(!irq_req) { log_error("[HW] richiesta linea interrupt %d: %s", PIN_IRQ, strerror(errno)); return; }
    log_info("[HW] interrupt sulla linea %d (valore attuale %d)", PIN_IRQ, gpiod_line_request_get_value(irq_req, PIN_IRQ));
    pthread_t t;
    pthread_create(&t, NULL, irq_thread, NULL);
}
