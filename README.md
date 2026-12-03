# synaspi

Linux support for the **Synaptics SYNA8007 SPI fingerprint reader** found in some HP laptops,
through an fprintd-compatible D-Bus service. Fingerprint unlock works in the KDE/GNOME lock
screen, `fprintd-enroll`/`fprintd-verify` and anything else that uses `pam_fprintd`.

There is no Linux driver and no libfprint support for this sensor. synaspi does not
reimplement the protocol: it **runs the official Windows driver** (`synaWudfBioSPI.dll`, a
UMDF 1 driver, plus the `synaBscAdapter.dll` WinBio adapter that does the matching) inside a
small Windows/UMDF emulation layer. Data reaches the sensor through `spidev` and `libgpiod`.

> **Status: experimental.** It has been tested on **one** laptop only. It works well there
> (enroll, verify, several fingers, suspend/resume, reboot), but on another model it may not
> work at all. Use it at your own risk.

## Tested hardware

| Laptop | Board | BIOS | Sensor | Result |
|---|---|---|---|---|
| HP Pavilion Laptop (i5-8265U) | 84BC | F.32 | SYNA8007, firmware 6/0x15 | works |

To check whether your laptop has this sensor:

```sh
ls /sys/bus/spi/devices/ | grep SYNA      # expect: spi-SYNA8007:00
```

If you test it on another model, please open an issue with the result, whether it works or not.

## How it works

```
pam_fprintd / KDE / fprintd-* ──D-Bus──> synaspi-fprintd.py (root, net.reactivated.Fprint)
                                               │ text protocol over a socketpair
                                               ▼
                                     synaspi-backend (user "synaspi")
                                     PE loader + Win32/UMDF 1 emulation
                                     synaWudfBioSPI.dll + synaBscAdapter.dll
                                               │ spidev + GPIO (reset, interrupt)
                                               ▼
                                         SYNA8007 sensor
```

* `synaspi-fprintd.py` implements the fprintd D-Bus API (Manager/Device, enroll, verify,
  list, delete, polkit checks). It stays root because polkit only answers authorization
  checks for other users from privileged callers.
* `synaspi-backend` hosts the Windows driver. It runs as the unprivileged `synaspi` user and
  can access only the sensor's SPI and GPIO nodes and `/var/lib/synaspi`.
* The driver keeps its state in `/var/lib/synaspi`: pairing keys, calibration and the
  fingerprint templates. Matching happens on the host, in the Synaptics engine adapter.
  Templates are stored per Unix user.

### Safety measures

The sensor holds firmware and flash memory that must never be damaged. The backend sits
between the driver and the hardware and only lets through an **allow-list of commands**
(see `cmd_allowed()` in `src/realhw.c`):

* Firmware updates and flash erase/write commands are always blocked. The firmware update
  path of the driver is stubbed out.
* Pairing commands (`0x4f`, `0x50`) are only allowed during `synaspi-pair`.
* Inside the encrypted channel, the decrypted command is checked too. Register writes are
  limited to volatile registers.
* The code that binds `spidev` refuses any SPI device that is not an ACPI `SYNA*` device. On
  these laptops the BIOS flash chip is also on SPI, and it must never be touched.
* If the driver keeps resetting the sensor (more than 12 resets in 2 minutes), the backend
  stops.

## Installation

### Arch Linux (AUR)

```sh
yay -S synaspi-git         # or any AUR helper / makepkg
```

The PKGBUILD downloads the Synaptics driver (version 5.5.11.1093) from the Microsoft Update
Catalog, checks its checksums and extracts the two DLLs. The driver is **not** part of this
repository and is not redistributed.

### Manual

Dependencies: `gcc`, `make`, `openssl`, `libgpiod` (2.x), `python`, `python-dbus`,
`python-gobject`, `fprintd` (needed for `pam_fprintd` and the `fprintd-*` tools), `polkit`,
`cabextract`.

```sh
make
sudo make install          # installs into /usr; run it as root
# put the driver DLLs in /usr/lib/synaspi/driver/ (see dist/aur/PKGBUILD for the source and checksums)
sudo systemd-sysusers && sudo systemd-tmpfiles --create
```

### First-time setup

```sh
sudo synaspi-pair                                  # pair this computer with the sensor (once)
sudo systemctl mask fprintd.service                # the stock fprintd must not take the D-Bus name
sudo systemctl enable --now synaspi-fprintd.service
fprintd-enroll                                     # or System Settings → Users → Fingerprint
```

`synaspi-pair` writes new pairing keys into the sensor; the firmware is not changed. If Windows
is installed on the same computer, Windows Hello loses its pairing and its fingerprints.
Windows re-pairs on its next start, and you have to enroll your fingers again there.

Enrolling takes 12–20 touches. Move the finger slightly between touches so that the edges and
the tip are covered too.

### Using it

* **Lock screen:** works as with any fprintd reader. KDE starts fingerprint authentication only
  once the password prompt is shown, so press a key or move the mouse first.
* **sudo / login:** add `pam_fprintd.so` to the PAM stack yourself if you want it. A
  password at login is still recommended: the KDE wallet and the GNOME keyring need it.
* **Several fingers:** supported. Each one is checked in turn.

## Other laptops

The defaults match the tested HP. On another laptop with a SYNA8007 (or a related `SYNA*`
SPI sensor) the SPI device and the GPIO lines can differ. Set them in `/etc/synaspi.conf`:

| Variable | Default | Meaning |
|---|---|---|
| `SYNASPI_ACPI_DEV` | `spi-SYNA8007:00` | SPI device created by the kernel from ACPI |
| `SYNASPI_GPIOCHIP` | `/dev/gpiochip0` | GPIO chip of the reset and interrupt pins |
| `SYNASPI_RESET_LINE` | `108` | reset pin (ACPI `GpioIo` of the sensor) |
| `SYNASPI_IRQ_LINE` | `105` | interrupt pin (ACPI `GpioInt`, active low) |

The pins come from the sensor's `_CRS` in the DSDT (`sudo acpidump -b; iasl -d dsdt.dat`,
then look at the `FPNT`/`SYNA8007` device). On the tested Intel laptop, they are resolved to
Linux line numbers with `\_SB.GNUM` through `acpi_call`. If you are not sure about the
values, do not guess: open an issue with your DSDT.

The driver is tested only with the firmware patch for sensor version 6/0x15. Other sensor
versions may need different handling.

## Troubleshooting

```sh
journalctl -u synaspi-fprintd -b         # service log
fprintd-list $USER                       # enrolled fingers
```

* Detailed backend log: add `SYNASPI_DEBUG_LOG=1` and `SYNASPI_BACKEND_LOG=/var/lib/synaspi/backend.log`
  to `/etc/synaspi.conf`, then restart the service.
* "Pairing failed": the log file path is printed by `synaspi-pair`.
* The sensor sometimes reboots by itself on the first touch after a long pause. The backend
  recovers automatically; at worst you have to touch the sensor again.

## Uninstall

```sh
sudo systemctl disable --now synaspi-fprintd.service
sudo systemctl unmask fprintd.service
sudo pacman -R synaspi-git
sudo rm -rf /var/lib/synaspi              # pairing data and fingerprints
```

## Development

`tools/probe.c` is the backend entry point. Run it directly for experiments:
`tools/run-real.sh LOG [extra-allowed-commands]` (after `sudo tools/hw-setup.sh up $USER`), with
data in `./winroot` and the DLLs in `./driver`. Code comments and log messages are in Italian.

## Developed with AI

This driver was developed with the help of AI: the analysis of the Windows driver, the UMDF 1
emulation, the SPI/GPIO transport and the fprintd service were written largely by
[Claude](https://www.anthropic.com/claude) (Claude Code), working together with the author on the
real hardware. Every step that touched the sensor was done with the author's approval, and
the result has been tested on the laptop listed above. Review the code before trusting it with
your hardware, as you would with any experimental driver.

## Credits and license

* The PE loader and the Win32 emulation layer come from
  [synaTudor](https://github.com/Popax21/synaTudor) by Popax21, which does the same for
  Synaptics "Tudor" USB sensors. synaspi adds UMDF 1 (COM-based) driver hosting, an SPI/GPIO
  transport, the WinBio adapter host and the fprintd service.
* License: **LGPL-2.1**, like synaTudor (see `LICENSE`).
* The Synaptics driver is proprietary software owned by Synaptics. It is not included here,
  and its license terms apply to it.
* This project is not affiliated with Synaptics, HP or Microsoft. It studies and runs the
  driver only to make the hardware usable on Linux (interoperability).
