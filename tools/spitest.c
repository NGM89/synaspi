/* Test manuale: reset del sensore e un frame "01 00 00 00 00 00" (lo stesso del driver)
 * in vari modi SPI e velocità. Uso: spitest [ms_reset_basso] [ms_attesa] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>
#include <gpiod.h>

static struct gpiod_line_request *req(struct gpiod_chip *c, unsigned pin, int out, int val) {
    struct gpiod_line_settings *s = gpiod_line_settings_new();
    gpiod_line_settings_set_direction(s, out ? GPIOD_LINE_DIRECTION_OUTPUT : GPIOD_LINE_DIRECTION_INPUT);
    if(out) gpiod_line_settings_set_output_value(s, val);
    struct gpiod_line_config *lc = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lc, &pin, 1, s);
    return gpiod_chip_request_lines(c, NULL, lc);
}

int main(int argc, char **argv) {
    int lo = argc > 1 ? atoi(argv[1]) : 50, wait = argc > 2 ? atoi(argv[2]) : 200;
    struct gpiod_chip *c = gpiod_chip_open("/dev/gpiochip0");
    struct gpiod_line_request *rst = req(c, 108, 1, 1), *irq = req(c, 105, 0, 0);
    int fd = open("/dev/spidev1.0", O_RDWR);
    if(!c || !rst || !irq || fd < 0) { perror("apertura"); return 1; }
    printf("irq prima del reset: %d\n", gpiod_line_request_get_value(irq, 105));
    gpiod_line_request_set_value(rst, 108, 0);
    usleep(lo * 1000);
    printf("irq con reset basso: %d\n", gpiod_line_request_get_value(irq, 105));
    gpiod_line_request_set_value(rst, 108, 1);
    usleep(wait * 1000);
    printf("irq dopo il reset: %d\n", gpiod_line_request_get_value(irq, 105));
    unsigned speeds[] = {1000000, 4000000, 10000000};
    for(int m = 0; m < 4; m++) for(int s = 0; s < 3; s++) {
        uint8_t mode = m, bits = 8, tx[8] = {0x01, 0, 0, 0, 0, 0}, rx[8];
        memset(rx, 0xAA, sizeof(rx));
        ioctl(fd, SPI_IOC_WR_MODE, &mode); ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits);
        struct spi_ioc_transfer t = {.tx_buf = (uintptr_t) tx, .rx_buf = (uintptr_t) rx, .len = 6, .speed_hz = speeds[s]};
        int r = ioctl(fd, SPI_IOC_MESSAGE(1), &t);
        printf("modo %d %5u kHz r=%d: %02x %02x %02x %02x %02x %02x  irq=%d\n", m, speeds[s] / 1000, r, rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], gpiod_line_request_get_value(irq, 105));
        usleep(20000);
    }
    return 0;
}
