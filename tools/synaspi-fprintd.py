#!/usr/bin/env python3
"""Servizio D-Bus compatibile con fprintd (net.reactivated.Fprint) per il lettore Synaptics SYNA8007.

Il lavoro vero lo fa build/probe in modalità servizio (driver Windows nel nostro ambiente),
avviato come processo figlio e comandato con righe di testo su un socket (vedi tools/probe.c,
"modalità servizio"). Questo programma traduce l'API di fprintd in quei comandi, così
pam_fprintd (login, sudo, sblocco schermo), fprintd-enroll/verify e le Impostazioni di KDE
funzionano senza modifiche.

Autorizzazioni come fprintd: root può tutto; gli altri utenti solo per se stessi, con le
regole polkit di fprintd (net.reactivated.fprint.device.verify / .enroll).

Separazione dei privilegi: questo programma gira come root (serve per le verifiche polkit
per conto di altri utenti), ma il processo che esegue il codice Windows del driver gira come
l'utente indicato da SYNASPI_USER (nel pacchetto: "synaspi"), che può accedere solo al
sensore e ai propri dati.

Variabili d'ambiente: SYNASPI_PROBE (eseguibile del backend), SYNASPI_DRIVER_DIR (DLL del
driver), SYNASPI_WINROOT (dati), SYNASPI_USER, SYNASPI_BACKEND_LOG, più quelle hardware
lette dal backend (SYNASPI_SPIDEV, SYNASPI_GPIOCHIP, SYNASPI_RESET_LINE, SYNASPI_IRQ_LINE).
"""
import hashlib
import os
import pwd
import signal
import socket
import subprocess
import sys

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

BUS_NAME = "net.reactivated.Fprint"
MANAGER_PATH = "/net/reactivated/Fprint/Manager"
DEVICE_PATH = "/net/reactivated/Fprint/Device/0"
MANAGER_IFACE = "net.reactivated.Fprint.Manager"
DEVICE_IFACE = "net.reactivated.Fprint.Device"
PROPS_IFACE = "org.freedesktop.DBus.Properties"
ERR = "net.reactivated.Fprint.Error."

SESSION_TEST = "--session" in sys.argv  # prove sul bus di sessione, senza root né polkit
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROBE = os.environ.get("SYNASPI_PROBE") or os.path.join(HERE, "build", "probe")
NUM_STAGES = 20  # la registrazione Synaptics chiede di solito 12-20 appoggi

# nomi fprintd -> sottofattori WinBio (1-5 mano destra pollice..mignolo, 6-10 sinistra)
FINGERS = {
    "right-thumb": 1, "right-index-finger": 2, "right-middle-finger": 3,
    "right-ring-finger": 4, "right-little-finger": 5,
    "left-thumb": 6, "left-index-finger": 7, "left-middle-finger": 8,
    "left-ring-finger": 9, "left-little-finger": 10,
}
FINGER_NAMES = {v: k for k, v in FINGERS.items()}


def log(msg):
    print(f"[synaspi-fprintd] {msg}", file=sys.stderr, flush=True)


def identity(username):
    """Identità WinBio (GUID, 16 byte) di un utente Unix, in esadecimale."""
    return hashlib.sha256(b"synaspi-fprint:" + username.encode()).hexdigest()[:32]


class Fail(dbus.exceptions.DBusException):
    def __init__(self, name, msg=""):
        super().__init__(msg or name, name=ERR + name)


class Backend:
    """Processo build/probe in modalità servizio."""

    def __init__(self, on_event, on_exit):
        self.on_event = on_event
        self.on_exit = on_exit
        self.proc = None
        self.sock = None
        self.buf = b""
        self.ready = False

    def start(self):
        parent, child = socket.socketpair()
        env = dict(os.environ)
        env.update({
            "SYNASPI_SERVER_FD": str(child.fileno()),
            "SYNASPI_BACKEND": "real",
            "SYNASPI_TLS_OK": "1",
            "SYNASPI_ALLOW": "",
            "SYNASPI_MAX_RESETS": env.get("SYNASPI_MAX_RESETS", "12"),
            "SYNASPI_CAPTURE": "0",
            "SYNASPI_NO_NOTIFY": "1",
        })
        # contatori di errore del driver azzerati a ogni avvio (come tools/run-real.sh)
        props = os.path.join(env.get("SYNASPI_WINROOT", os.path.join(HERE, "winroot")), "registry", "Device Data.props")
        try:
            with open(props) as f:
                lines = f.readlines()
            keep = [l for l in lines if not l.startswith(("deviceInitializeFailures\t", "SetOwnershipFailureCount\t", "UpdateFirmwareFailureCount\t"))]
            if keep != lines:
                st = os.stat(props)
                with open(props + ".tmp", "w") as f:
                    f.writelines(keep)
                os.chown(props + ".tmp", st.st_uid, st.st_gid)  # il file resta del backend
                os.chmod(props + ".tmp", st.st_mode & 0o7777)
                os.replace(props + ".tmp", props)
        except FileNotFoundError:
            pass
        drop = {}
        user = os.environ.get("SYNASPI_USER")
        if user and os.geteuid() == 0:
            pw = pwd.getpwnam(user)
            drop = {"user": pw.pw_uid, "group": pw.pw_gid, "extra_groups": []}
            env["HOME"] = pw.pw_dir
        out = open(os.environ.get("SYNASPI_BACKEND_LOG", "/dev/null"), "ab")
        self.proc = subprocess.Popen([PROBE], cwd=HERE if os.path.isdir(os.path.join(HERE, "driver")) else "/",
                                     env=env, pass_fds=(child.fileno(),), stdout=out, stderr=subprocess.STDOUT
                                     if os.environ.get("SYNASPI_BACKEND_LOG") else None, **drop)
        child.close()
        self.sock = parent
        self.ready = False
        GLib.io_add_watch(self.sock.fileno(), GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, self._readable)
        log(f"backend avviato (pid {self.proc.pid})")

    def send(self, line):
        log(f"-> backend: {line}")
        self.sock.sendall((line + "\n").encode())

    def _readable(self, fd, cond):
        data = b""
        if cond & GLib.IO_IN:
            try:
                data = self.sock.recv(4096)
            except OSError:
                data = b""
        if not data:
            log("backend terminato")
            self.ready = False
            self.sock.close()
            code = self.proc.wait()
            self.on_exit(code)
            return False
        self.buf += data
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            line = line.decode(errors="replace").strip()
            if not line:
                continue
            log(f"<- backend: {line}")
            if line == "READY":
                self.ready = True
            self.on_event(line)
        return True


class Manager(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, MANAGER_PATH)

    @dbus.service.method(MANAGER_IFACE, in_signature="", out_signature="ao")
    def GetDevices(self):
        return [dbus.ObjectPath(DEVICE_PATH)]

    @dbus.service.method(MANAGER_IFACE, in_signature="", out_signature="o")
    def GetDefaultDevice(self):
        return dbus.ObjectPath(DEVICE_PATH)


class Device(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, DEVICE_PATH)
        self.bus = bus
        self.owner = None        # nome univoco D-Bus di chi ha "preso" il lettore
        self.user = None         # utente per cui lavora
        self.action = None       # None | "enroll" | "verify" (resta impostata fino a Stop, come in fprintd)
        self.finished = False    # l'azione ha già dato il risultato finale
        self.backend_busy = False
        self.pending = None      # comando da inviare quando il backend si libera
        self.watch = None
        self.stopping = False
        self.backend = Backend(self._event, self._backend_exit)
        self.backend.start()

    # ---------- autorizzazioni ----------
    def _uid(self, sender):
        return int(self.bus.get_unix_user(sender))

    def _polkit(self, sender, action):
        if self._uid(sender) == 0 or SESSION_TEST:
            return
        pk = dbus.Interface(self.bus.get_object("org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority"),
                            "org.freedesktop.PolicyKit1.Authority")
        subject = ("system-bus-name", {"name": dbus.String(sender, variant_level=1)})
        ok, _challenge, _details = pk.CheckAuthorization(subject, action, {}, dbus.UInt32(1), "", timeout=300)
        if not ok:
            raise Fail("PermissionDenied", f"azione {action} non autorizzata")

    def _resolve_user(self, sender, username):
        uid = self._uid(sender)
        if not username:
            return pwd.getpwuid(uid).pw_name
        if uid != 0 and pwd.getpwuid(uid).pw_name != username:
            self._polkit(sender, "net.reactivated.fprint.device.setusername")
        try:
            pwd.getpwnam(username)
        except KeyError:
            raise Fail("Internal", f"utente sconosciuto: {username}")
        return username

    def _check_owner(self, sender):
        if self.owner is None:
            raise Fail("ClaimDevice", "il lettore non è stato preso con Claim")
        if self.owner != sender:
            raise Fail("AlreadyInUse", "il lettore è in uso da un altro programma")

    # ---------- backend ----------
    def _send_op(self, line):
        if not self.backend.ready or self.backend_busy:
            self.pending = line
            return
        self.backend_busy = line.startswith(("ENROLL", "VERIFY"))
        self.backend.send(line)

    def _sync(self, line, prefix, timeout_ms=5000):
        """Comando breve (LIST/DELETE) con risposta immediata: aspetta la riga di risposta."""
        if not self.backend.ready:
            raise Fail("Internal", "lettore non ancora pronto")
        if self.backend_busy:
            raise Fail("AlreadyInUse", "operazione in corso")
        self._sync_reply = None
        self._sync_prefix = prefix
        self.backend.send(line)
        ctx = GLib.MainContext.default()
        deadline = GLib.get_monotonic_time() + timeout_ms * 1000
        while self._sync_reply is None and GLib.get_monotonic_time() < deadline:
            ctx.iteration(True)
        reply, self._sync_reply, self._sync_prefix = self._sync_reply, None, None
        if reply is None:
            raise Fail("Internal", "il lettore non risponde")
        return reply

    _sync_reply = None
    _sync_prefix = None

    def _event(self, line):
        word, _, rest = line.partition(" ")
        if self._sync_prefix and word in self._sync_prefix:
            self._sync_reply = line
            return
        if word == "READY":
            self.backend_busy = False
            if self.pending:
                p, self.pending = self.pending, None
                self._send_op(p)
            return
        terminal = word in ("ENROLLED", "MATCH", "NOMATCH", "FAIL", "CANCELED")
        if terminal:
            self.backend_busy = False
        if word == "BUSY":
            log("il backend era occupato: riprovo quando si libera")
            return
        if self.action == "enroll":
            if word == "STAGE":
                self.EnrollStatus("enroll-stage-passed", False)
            elif word == "RETRY":
                self.EnrollStatus("enroll-remove-and-retry" if rest == "remove-and-retry" else "enroll-retry-scan", False)
            elif word == "ENROLLED":
                self.finished = True
                self.EnrollStatus("enroll-completed", True)
            elif word == "FAIL":
                self.finished = True
                self.EnrollStatus("enroll-duplicate" if rest == "duplicate" else "enroll-failed", True)
        elif self.action == "verify":
            if word == "RETRY":
                self.VerifyStatus("verify-remove-and-retry" if rest == "remove-and-retry" else "verify-retry-scan", False)
            elif word == "MATCH":
                self.finished = True
                self.VerifyStatus("verify-match", True)
            elif word == "NOMATCH":
                self.finished = True
                self.VerifyStatus("verify-no-match", True)
            elif word == "FAIL":
                self.finished = True
                self.VerifyStatus("verify-unknown-error", True)
        if terminal and self.pending:
            p, self.pending = self.pending, None
            self._send_op(p)

    def _backend_exit(self, code):
        if self.stopping:
            log(f"backend uscito con codice {code}")
            return
        log(f"backend uscito con codice {code}: lo riavvio fra 3 s")
        if self.action == "enroll":
            self.EnrollStatus("enroll-disconnected", True)
        elif self.action == "verify":
            self.VerifyStatus("verify-disconnected", True)
        self.action = None
        self.backend_busy = False
        GLib.timeout_add_seconds(3, lambda: (self.backend.start(), False)[1])

    def _stop_action(self):
        self.finished = False
        if self.action or self.backend_busy:
            self.pending = None
            if self.backend_busy:
                self.backend.send("CANCEL")
        self.action = None

    def _owner_changed(self, new_owner):
        if not new_owner and self.owner:
            log(f"{self.owner} è sparito: rilascio il lettore")
            self._release()

    def _release(self):
        self._stop_action()
        self.owner = None
        self.user = None
        if self.watch:
            self.watch.cancel()
            self.watch = None

    def _fingers(self, user):
        reply = self._sync(f"LIST {identity(user)}", ("FINGERS",))
        subs = [int(x) for x in reply.split()[1:]]
        return [FINGER_NAMES[s] for s in subs if s in FINGER_NAMES]

    # ---------- API fprintd ----------
    @dbus.service.method(DEVICE_IFACE, in_signature="s", out_signature="as", sender_keyword="sender")
    def ListEnrolledFingers(self, username, sender=None):
        user = self._resolve_user(sender, username)
        fingers = self._fingers(user)
        if not fingers:
            raise Fail("NoEnrolledPrints", "nessuna impronta registrata")
        return dbus.Array(fingers, signature="s")

    @dbus.service.method(DEVICE_IFACE, in_signature="s", out_signature="", sender_keyword="sender")
    def DeleteEnrolledFingers(self, username, sender=None):
        user = self._resolve_user(sender, username)
        self._polkit(sender, "net.reactivated.fprint.device.enroll")
        self._sync(f"DELETE {identity(user)} 0", ("OK", "NONE"))

    @dbus.service.method(DEVICE_IFACE, in_signature="", out_signature="", sender_keyword="sender")
    def DeleteEnrolledFingers2(self, sender=None):
        self._check_owner(sender)
        self._polkit(sender, "net.reactivated.fprint.device.enroll")
        self._sync(f"DELETE {identity(self.user)} 0", ("OK", "NONE"))

    @dbus.service.method(DEVICE_IFACE, in_signature="s", out_signature="", sender_keyword="sender")
    def DeleteEnrolledFinger(self, finger_name, sender=None):
        self._check_owner(sender)
        if finger_name not in FINGERS:
            raise Fail("InvalidFingername", finger_name)
        self._polkit(sender, "net.reactivated.fprint.device.enroll")
        r = self._sync(f"DELETE {identity(self.user)} {FINGERS[finger_name]}", ("OK", "NONE"))
        if r == "NONE":
            raise Fail("NoEnrolledPrints", "dito non registrato")

    @dbus.service.method(DEVICE_IFACE, in_signature="s", out_signature="", sender_keyword="sender")
    def Claim(self, username, sender=None):
        if self.owner is not None:
            raise Fail("AlreadyInUse", "il lettore è già in uso")
        user = self._resolve_user(sender, username)
        self._polkit(sender, "net.reactivated.fprint.device.verify")
        self.owner, self.user = sender, user
        self.watch = self.bus.watch_name_owner(sender, self._owner_changed)
        log(f"Claim da {sender} per l'utente {user}")

    @dbus.service.method(DEVICE_IFACE, in_signature="", out_signature="", sender_keyword="sender")
    def Release(self, sender=None):
        self._check_owner(sender)
        log(f"Release da {sender}")
        self._release()

    @dbus.service.method(DEVICE_IFACE, in_signature="s", out_signature="", sender_keyword="sender")
    def VerifyStart(self, finger_name, sender=None):
        self._check_owner(sender)
        if self.action:
            raise Fail("AlreadyInUse", "operazione già in corso")
        fingers = self._fingers(self.user) if not self.backend_busy else None
        if fingers is not None and not fingers:
            raise Fail("NoEnrolledPrints", "nessuna impronta registrata")
        if finger_name in ("", "any"):
            sub = 0
            selected = fingers[0] if fingers and len(fingers) == 1 else "any"
        elif finger_name in FINGERS:
            if fingers is not None and finger_name not in fingers:
                raise Fail("NoEnrolledPrints", "dito non registrato")
            sub, selected = FINGERS[finger_name], finger_name
        else:
            raise Fail("InvalidFingername", finger_name)
        self.action, self.finished = "verify", False
        self._send_op(f"VERIFY {identity(self.user)} {sub}")
        GLib.idle_add(lambda: (self.VerifyFingerSelected(selected), False)[1])

    @dbus.service.method(DEVICE_IFACE, in_signature="", out_signature="", sender_keyword="sender")
    def VerifyStop(self, sender=None):
        self._check_owner(sender)
        if self.action != "verify" and not self.backend_busy:
            raise Fail("NoActionInProgress", "nessuna verifica in corso")
        self._stop_action()

    @dbus.service.method(DEVICE_IFACE, in_signature="s", out_signature="", sender_keyword="sender")
    def EnrollStart(self, finger_name, sender=None):
        self._check_owner(sender)
        if finger_name not in FINGERS:
            raise Fail("InvalidFingername", finger_name)
        if self.action:
            raise Fail("AlreadyInUse", "operazione già in corso")
        self._polkit(sender, "net.reactivated.fprint.device.enroll")
        self.action, self.finished = "enroll", False
        self._send_op(f"ENROLL {identity(self.user)} {FINGERS[finger_name]}")

    @dbus.service.method(DEVICE_IFACE, in_signature="", out_signature="", sender_keyword="sender")
    def EnrollStop(self, sender=None):
        self._check_owner(sender)
        if self.action != "enroll" and not self.backend_busy:
            raise Fail("NoActionInProgress", "nessuna registrazione in corso")
        self._stop_action()

    @dbus.service.signal(DEVICE_IFACE, signature="s")
    def VerifyFingerSelected(self, finger_name):
        log(f"VerifyFingerSelected {finger_name}")

    @dbus.service.signal(DEVICE_IFACE, signature="sb")
    def VerifyStatus(self, result, done):
        log(f"VerifyStatus {result} {done}")

    @dbus.service.signal(DEVICE_IFACE, signature="sb")
    def EnrollStatus(self, result, done):
        log(f"EnrollStatus {result} {done}")

    # ---------- proprietà ----------
    def _props(self):
        return {
            "name": dbus.String("Synaptics SYNA8007 (synaspi)"),
            "num-enroll-stages": dbus.Int32(NUM_STAGES),
            "scan-type": dbus.String("press"),
            "finger-present": dbus.Boolean(False),
            "finger-needed": dbus.Boolean(self.action is not None and not self.finished),
        }

    @dbus.service.method(PROPS_IFACE, in_signature="ss", out_signature="v")
    def Get(self, iface, prop):
        p = self._props()
        if iface != DEVICE_IFACE or prop not in p:
            raise dbus.exceptions.DBusException(f"proprietà sconosciuta {prop}", name="org.freedesktop.DBus.Error.InvalidArgs")
        return p[prop]

    @dbus.service.method(PROPS_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return self._props() if iface == DEVICE_IFACE else {}

    @dbus.service.method(PROPS_IFACE, in_signature="ssv", out_signature="")
    def Set(self, iface, prop, value):
        raise dbus.exceptions.DBusException("proprietà in sola lettura", name="org.freedesktop.DBus.Error.PropertyReadOnly")


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    use_session = "--session" in sys.argv  # per le prove senza root
    bus = dbus.SessionBus() if use_session else dbus.SystemBus()
    loop = GLib.MainLoop()
    Manager(bus)
    dev = Device(bus)

    def own_name():
        if dev.backend.ready:
            dev.bus_name = dbus.service.BusName(BUS_NAME, bus, do_not_queue=True)  # il riferimento va tenuto
            log(f"pronto: nome {BUS_NAME} acquisito sul bus {'di sessione' if use_session else 'di sistema'}")
            return False
        return True
    GLib.timeout_add(200, own_name)

    def stop(*_):
        log("arresto")
        dev.stopping = True  # niente riavvio automatico del backend
        loop.quit()
        if dev.backend.proc and dev.backend.proc.poll() is None:
            try:
                dev.backend.proc.terminate()
            except OSError as e:  # in ogni caso systemd manda SIGTERM a tutto il gruppo
                log(f"impossibile fermare il backend: {e}")
    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    loop.run()
    if dev.backend.proc:
        try:
            dev.backend.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            dev.backend.proc.kill()


if __name__ == "__main__":
    main()
