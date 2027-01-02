#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
"""Write and read back every attribute of every class of the model through
the real omcid message path (run by roundtrip-test.sh, which has the notes).

Frames go in with `omcli --inject-file`, answers are the `-> HEX` lines omcid
logs for an injected frame. The widths, access rights and actions expected
come from generated/omci_mib.c, the table omcid is built from, so a wrong
entry there passes: what this finds is omcid not doing what its own table
says. The result codes and the table row rules are written here, and the
value of a read-only attribute is only compared with what it was.
"""
import re
import subprocess
import sys
import time

Q = "qemu-mips-static"
CREATE, SET, GET, MIB_RESET, GET_NEXT = 4, 8, 9, 15, 26
AR = 0x40
OK, NOT_SUPPORTED, ATTR_FAILED = 0, 2, 9
ACC_R, ACC_W, ACC_SBC = 1, 2, 4

# The attributes a Set adds rows to instead of replacing a value
# (respond/mibstore.c, tbl_defs[]), with the rule that makes a row a write.
# Named here, not read from omcid, so a table that loses its rule fails.
TABLES = {
    (171, 6): "evtocd", (309, 7): "ctrl_part", (309, 8): "ctrl_part",
    (65531, 7): "ctrl_part", (65531, 8): "ctrl_part", (310, 6): "ctrl",
    (310, 7): "ctrl_part", (281, 9): "mcaddr", (281, 10): "mcaddr",
    (49, 1): "macfilt", (58, 10): "index", (58, 11): "index",
    (58, 12): "index", (58, 13): "index", (150, 12): "index16",
    (145, 6): "dialplan",
}

# The VoIP classes exist only with phone ports on; the session sets them on.
# These are the ones whose Set the ONU refuses with result 2 when the class
# does not list Set: class 46 and the voice classes are read-only by G.988,
# while omcid accepts a Set of any other class (respond/omcimsg.c).
REFUSES_UNLISTED = {46, 53, 58, 138, 139, 140, 141, 142, 143, 144, 145, 146,
                    147, 150, 151, 152, 153}

# Read-only values that move by themselves between two reads.
# (class, attribute): the reason.
VOLATILE = {
    (257, 10): "SysUpTime counts up",
}

# Set answered OK but the value a Get returns differs on purpose.
# (class, attribute): the reason. Empty: none needed so far.
SET_EXCEPTIONS = {}


class Attr:
    def __init__(self, name, kind, size, acc):
        self.name = name
        self.width = size - 1 if kind == "OMCI_STRING" and size else size
        self.acc = acc
        self.big = kind == "OMCI_OCTETS" or self.width >= 26


class Cls:
    def __init__(self, cid, name, attrs, actions, init):
        self.cid, self.name, self.actions, self.init = cid, name, actions, init
        self.attrs = attrs          # index 0 is the entity id

    def can(self, mt):
        return bool(self.actions & (1 << mt))


def model(path):
    text = open(path).read()
    arrays = {}
    for name, body in re.findall(r"^static const struct omci_attr attr_(\w+)\[\] = \{\n(.*?)^\};", text, re.M | re.S):
        arrays[name] = [Attr(n, t, int(s), int(a)) for n, t, s, a in
                        re.findall(r'\{ "(\w+)", (OMCI_\w+), (\d+), (\d+),', body)]
    out = []
    for cid, name, arr, n, actions, init in re.findall(
            r'^\t\{ *(\d+), "(\w+)", \d+, attr_(\w+), (\d+), (0x\w+)u, 0x\w+, (\d)', text, re.M):
        attrs = arrays[arr]
        assert len(attrs) == int(n), name
        out.append(Cls(int(cid), name, attrs, int(actions, 16), int(init)))
    return out


def instances(path):
    out = {}
    for cid, inst in re.findall(r"\{ *(\d+), (0x\w+) \}", open(path).read()):
        out.setdefault(int(cid), int(inst, 16))
    return out


def pattern(k, n, salt=0):
    """n bytes that differ from attribute to attribute, so that a value read
    back from the wrong place does not look right."""
    return bytes((0x10 + k + salt + 3 * i) & 0xFF for i in range(n))


def table_row(kind, w, n):
    """The n-th (1 or 2) row of a table, as a Set writes it, and as it is
    stored: G.988 has the two control bits read back as 00."""
    r = bytearray((0x20 * n + 3 * i + 1) & 0x7F for i in range(w))
    stored = None
    if kind == "evtocd":
        r[8] = 0                    # an all-ones treatment would delete
    elif kind in ("ctrl", "ctrl_part"):
        r[0], r[1] = 0x40, n        # set control 01 (write), row key n
        stored = bytearray(r)
        stored[0] = 0
    elif kind == "macfilt":
        r[0], r[1] = n, 0x80        # index n, operation 10 (add)
    elif kind in ("index", "index16"):
        r[0] = n
    elif kind == "dialplan":
        r[0], r[1] = n, 1           # dial plan n, action 1 (add)
    return bytes(r), bytes(stored if stored is not None else r)


class Daemon:
    def __init__(self, ext, logpath):
        self.ext = ext
        self.log = logpath
        open(logpath, "w").close()
        self.out = open(logpath, "a")
        self.proc = subprocess.Popen([Q, "respond/build/omcid", "-d", "-g", "/tmp/rt-gpon"],
                                     stdout=self.out, stderr=subprocess.STDOUT)
        self.pos = 0
        self.tci = 0
        self.answers = {}
        self.queue = []
        self.wait(lambda: "answering as" in open(logpath, errors="replace").read(), "omcid to start")

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(20)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            die("omcid did not exit within 20 s of SIGTERM")

    def wait(self, done, what):
        end = time.time() + 30
        while not done():
            if self.proc.poll() is not None:
                die("omcid died while waiting for " + what)
            if time.time() > end:
                die("timeout waiting for " + what)
            time.sleep(0.01)

    def read(self):
        with open(self.log, errors="replace") as f:
            f.seek(self.pos)
            for line in f:
                if not line.endswith("\n"):
                    break
                self.pos += len(line.encode(errors="replace"))
                m = re.fullmatch(r"-> ([0-9a-f]{28,})\n", line)
                if m:
                    raw = bytes.fromhex(m.group(1))
                    n = int.from_bytes(raw[8:10], "big")
                    self.answers[int(m.group(1)[:4], 16)] = raw[10:10 + n] if raw[3] == 0x0B else raw[8:40]

    def add(self, mt, cid, inst, contents=b""):
        """Queue one request; returns its transaction id."""
        self.tci += 1
        assert self.tci < 0x8000
        head = self.tci.to_bytes(2, "big") + bytes([AR | mt, 0x0B if self.ext else 0x0A]) + \
            cid.to_bytes(2, "big") + inst.to_bytes(2, "big")
        if self.ext:
            body = head + len(contents).to_bytes(2, "big") + contents
        else:
            assert len(contents) <= 32
            body = (head + contents).ljust(48, b"\0")
        self.queue.append((self.tci, body.hex()))
        return self.tci

    def flush(self):
        """Send what is queued and wait for all of it to be answered."""
        while self.queue:
            chunk, self.queue = self.queue[:250], self.queue[250:]
            with open("/tmp/rt-frames", "w") as f:
                f.writelines(h + "\n" for _, h in chunk)
            r = subprocess.run([Q, "cli/build/omcli", "--inject-file", "/tmp/rt-frames"],
                               capture_output=True, text=True, timeout=60)
            if r.returncode or "injected %d frames" % len(chunk) not in r.stdout:
                die("omcli --inject-file: " + r.stdout + r.stderr)
            last = chunk[-1][0]
            self.wait(lambda: self.read() or last in self.answers, "the answer to tci %04x" % last)

    def ans(self, tci):
        a = self.answers.get(tci)
        if a is None:
            die("no answer to tci %04x" % tci)
        return a


def die(msg):
    print("FAIL  " + msg)
    sys.exit(1)


class Check:
    def __init__(self, label):
        self.label = label
        self.n = 0
        self.failures = []

    def eq(self, c, inst, k, what, sent, got, want):
        self.n += 1
        if got != want:
            name = c.attrs[k].name if k is not None and k < len(c.attrs) else "-"
            self.failures.append("FAIL  %s class %d %s inst %04x attr %s %s: %s: sent %s, got %s, expected %s" % (
                self.label, c.cid, c.name, inst, k, name, what,
                sent.hex() if sent is not None else "-", show(got), show(want)))


def show(v):
    return v.hex() if isinstance(v, (bytes, bytearray)) else str(v)


def bit(k):
    return 1 << (16 - k)


class ClassRun:
    """The checks of one class in one session."""

    def __init__(self, d, ck, c, inst, skipped):
        self.d, self.ck, self.c, self.inst, self.skipped = d, ck, c, inst, skipped

    def ks(self):
        """The attributes a 16-bit mask can name."""
        for k in range(17, len(self.c.attrs)):
            self.skipped.add("%d %s attr %d %s: past the 16 bits of a mask"
                             % (self.c.cid, self.c.name, k, self.c.attrs[k].name))
        return range(1, min(len(self.c.attrs), 17))

    # --- requests and the parsing of their answers, both formats
    def get(self, k):
        return self.d.add(GET, self.c.cid, self.inst, bit(k).to_bytes(2, "big"))

    def got_get(self, tci, w):
        """(result, answered mask, values, unsupported mask). The values are
        the w bytes asked for; bytes past them, other than the zeros that pad
        a baseline frame, stay in and fail the comparison."""
        a = self.d.ans(tci)
        mask = int.from_bytes(a[1:3], "big")
        val = a[7:] if self.d.ext else a[3:28]
        if not self.d.ext and not any(val[w:]):
            val = val[:w]
        return a[0], mask, val, int.from_bytes(a[3:5] if self.d.ext else a[28:30], "big")

    def set(self, mask, value):
        return self.d.add(SET, self.c.cid, self.inst, mask.to_bytes(2, "big") + value)

    def got_set(self, tci):
        """(result, failed mask)."""
        a = self.d.ans(tci)
        return a[0], int.from_bytes(a[3:5], "big") if a[0] == ATTR_FAILED else 0

    def fits(self, n, overhead):
        return self.d.ext or n + overhead <= 32

    def read(self, k, size=None):
        """Queue the reads of attribute k; returns a function that gives
        (result, value) once the queue is flushed. A big one is a Get of its
        length and then Get next until it is read: when the caller does not
        say what length to expect, the queue is flushed here to learn it."""
        w = self.c.attrs[k].width
        if not self.c.attrs[k].big:
            t = self.get(k)
            def plain():
                res, mask, val, _ = self.got_get(t, w)
                return (res, val) if mask == bit(k) else (res, b"mask %04x" % mask)
            return plain
        t = self.get(k)
        if size is None:
            self.d.flush()
            res, mask, val, _ = self.got_get(t, 4)
            if res != OK or mask != bit(k):
                return lambda: (res, b"mask %04x" % mask)
            size = int.from_bytes(val, "big")
        step = 1963 if self.d.ext else 29
        nexts = [self.d.add(GET_NEXT, self.c.cid, self.inst,
                            bit(k).to_bytes(2, "big") + s.to_bytes(2, "big"))
                 for s in range((size + step - 1) // step)]

        def big():
            res, mask, val, _ = self.got_get(t, 4)
            got = int.from_bytes(val, "big")
            if res != OK or mask != bit(k) or got != size:
                return res, b"mask %04x, length %d" % (mask, got)
            data = b""
            for i, n in enumerate(nexts):
                a = self.d.ans(n)
                if a[0] != OK:
                    return a[0], data
                data += a[3:3 + min(step, size - i * step)]
            return OK, data
        return big

    # --- the phases
    def create(self):
        """A Create with a value of its own for every set-by-create attribute
        the frame holds, and each read back."""
        c = self.c
        sbc = [k for k in self.ks() if c.attrs[k].acc & ACC_SBC]
        values, body = {}, b""
        for k in sbc:
            v = pattern(k, c.attrs[k].width)
            if not self.fits(len(body) + len(v), 0):
                self.skipped.add("%d %s attr %d %s: past the 32 bytes of a baseline Create"
                                 % (c.cid, c.name, k, c.attrs[k].name))
                break
            values[k], body = v, body + v
        t = self.d.add(CREATE, c.cid, self.inst, body)
        reads = {k: self.read(k, len(v)) for k, v in values.items() if c.attrs[k].acc & ACC_R}
        self.d.flush()
        self.ck.eq(c, self.inst, None, "Create result", body, self.d.ans(t)[0], OK)
        for k, r in reads.items():
            self.ck.eq(c, self.inst, k, "Get after Create", values[k], r(), (OK, values[k]))

    def set_sweep(self):
        """Set every writable attribute to zero, all ones and a pattern and
        read each back."""
        c = self.c
        refuses = c.cid in REFUSES_UNLISTED and not c.can(SET)
        later = []
        for k in self.ks():
            a = c.attrs[k]
            if not a.acc & ACC_W or (c.cid, k) in TABLES:
                continue
            if not self.fits(a.width, 2):
                self.skipped.add("%d %s attr %d %s: %d bytes, past a baseline Set"
                                 % (c.cid, c.name, k, a.name, a.width))
                continue
            values = [bytes(a.width), b"\xff" * a.width, pattern(k, a.width, 0x80)]
            if refuses:
                before = self.read(k) if a.acc & ACC_R else None
                t = self.set(bit(k), values[2])
                after = self.read(k) if a.acc & ACC_R else None
                later.append((k, values[2], t, before, after))
                continue
            for v in values:
                t = self.set(bit(k), v)
                r = self.read(k, a.width) if a.acc & ACC_R else None
                later.append((k, v, t, None, r))
        self.d.flush()
        for k, v, t, before, r in later:
            if refuses:
                self.ck.eq(c, self.inst, k, "Set of a class the OLT may only get",
                           v, self.got_set(t), (NOT_SUPPORTED, 0))
                if before:
                    self.ck.eq(c, self.inst, k, "value after it", v, r(), before())
                continue
            self.ck.eq(c, self.inst, k, "Set result", v, self.got_set(t), (OK, 0))
            if r:
                self.ck.eq(c, self.inst, k, "Get after Set", v, r(),
                           (OK, SET_EXCEPTIONS.get((c.cid, k), v)))

    def tables(self):
        c = self.c
        for k in self.ks():
            kind = TABLES.get((c.cid, k))
            if not kind:
                continue
            a = c.attrs[k]
            if not self.fits(a.width, 2):
                self.skipped.add("%d %s attr %d %s: row of %d bytes, past a baseline Set"
                                 % (c.cid, c.name, k, a.name, a.width))
                continue
            rows, later = [], []
            for n in (1, 2):
                wire, stored = table_row(kind, a.width, n)
                t = self.set(bit(k), wire)
                rows.insert(0, stored)          # newest first
                want = b"".join(rows)
                later.append((n, wire, t, self.read(k, len(want)), want))
            self.d.flush()
            for n, wire, t, r, want in later:
                self.ck.eq(c, self.inst, k, "Set of table row %d" % n, wire, self.got_set(t), (OK, 0))
                self.ck.eq(c, self.inst, k, "table after row %d" % n, wire, r(), (OK, want))

    def together(self):
        """One Set and one Get naming several attributes: the values go in
        mask order, and each must land in its own place."""
        c = self.c
        if c.cid in REFUSES_UNLISTED and not c.can(SET):
            return
        room = 1959 if self.d.ext else 25      # the values of one Get answer
        groups, used = [[]], 0
        for k in self.ks():
            a = c.attrs[k]
            if a.acc & (ACC_R | ACC_W) != ACC_R | ACC_W or a.big or a.width > room \
                    or (c.cid, k) in TABLES or (c.cid, k) in VOLATILE:
                continue
            if used + a.width > room:
                groups.append([])
                used = 0
            groups[-1].append(k)
            used += a.width
        later = []
        for ks in groups:
            if len(ks) < 2:
                continue
            mask = sum(bit(k) for k in ks)
            v = b"".join(pattern(k, c.attrs[k].width, 0x60) for k in ks)
            later.append((mask, v, self.set(mask, v),
                          self.d.add(GET, c.cid, self.inst, mask.to_bytes(2, "big"))))
        self.d.flush()
        for mask, v, s, g in later:
            self.ck.eq(c, self.inst, None, "Set of mask %04x" % mask, v, self.got_set(s), (OK, 0))
            res, answered, val, _ = self.got_get(g, len(v))
            self.ck.eq(c, self.inst, None, "Get of mask %04x" % mask, v,
                       (res, answered, val.hex()), (OK, mask, v.hex()))

    def readonly(self):
        """A Set of an attribute the OLT may not write is refused, alone in
        the failed mask, and changes nothing."""
        c = self.c
        later = []
        for k in self.ks():
            a = c.attrs[k]
            if a.acc & ACC_W or not a.width:
                continue
            v = pattern(k, a.width, 0x40)
            if not self.fits(len(v), 2):
                v = v[:30]
            before = self.read(k)
            t = self.set(bit(k), v)
            later.append((k, v, t, before, self.read(k)))
        self.d.flush()
        refused = (NOT_SUPPORTED, 0) if c.cid in REFUSES_UNLISTED and not c.can(SET) else None
        for k, v, t, before, after in later:
            # Two failed reads would compare equal below.
            self.ck.eq(c, self.inst, k, "Get of a read-only attribute", None, before()[0], OK)
            self.ck.eq(c, self.inst, k, "Set of a read-only attribute", v,
                       self.got_set(t), refused or (ATTR_FAILED, bit(k)))
            if (c.cid, k) in VOLATILE:
                self.ck.eq(c, self.inst, k, "result after it", v, after()[0], OK)
            else:
                self.ck.eq(c, self.inst, k, "value after it", v, after(), before())

    def unsupported(self):
        """Mask bits past the last attribute of the class."""
        c = self.c
        mask = sum(bit(k) for k in range(len(c.attrs), 17))
        if not mask:
            return
        g = self.d.add(GET, c.cid, self.inst, mask.to_bytes(2, "big"))
        s = self.set(mask, b"\xaa" * 8)
        self.d.flush()
        res, answered, _, unsup = self.got_get(g, 0)
        self.ck.eq(c, self.inst, None, "Get of attributes the class lacks",
                   None, (res, answered, unsup), (ATTR_FAILED, 0, mask))
        want = (NOT_SUPPORTED, 0) if c.cid in REFUSES_UNLISTED and not c.can(SET) \
            else (ATTR_FAILED, mask)
        self.ck.eq(c, self.inst, None, "Set of attributes the class lacks", None, self.got_set(s), want)


def session(ext, classes, auto, ck, skipped):
    d = Daemon(ext, "/tmp/omcid-roundtrip%s.log" % ("-ext" if ext else ""))
    try:
        for c in classes:
            d.add(MIB_RESET, 2, 0)
            created = c.init and c.can(CREATE) and c.cid != 46
            inst = 0x0F01 if created else auto.get(c.cid, 1)
            run = ClassRun(d, ck, c, inst, skipped)
            if created:
                run.create()
            run.set_sweep()
            run.tables()
            run.together()
            run.readonly()
            run.unsupported()
            d.flush()
        t = d.add(GET, 2, 0, b"\x80\x00")
        d.flush()
        ck.eq(classes[0], 0, None, "omcid still serving after the sweep", None, d.ans(t)[0], OK)
    finally:
        d.stop()


def main(argv):
    ext = argv[1] == "ext"
    classes = model("generated/omci_mib.c")
    auto = instances("generated/omci_autonomous.c")
    unknown = [k for k in list(TABLES) + list(VOLATILE) + list(SET_EXCEPTIONS)
               if not any(c.cid == k[0] and k[1] < len(c.attrs) for c in classes)]
    if unknown:
        die("listed attributes the model lacks: %s" % unknown)
    attrs = sum(len(c.attrs) - 1 for c in classes)
    # A parser that silently misses classes would pass the rest: hold it to
    # the count the generator wrote at the top of the file.
    said = re.search(r"-- (\d+) managed entities, (\d+) attributes",
                     open("generated/omci_mib.c").read())
    if not said or (len(classes), attrs + len(classes)) != (int(said[1]), int(said[2])):
        die("read %d classes and %d attributes from generated/omci_mib.c, not what it says"
            % (len(classes), attrs + len(classes)))
    ck = Check("ext" if ext else "baseline")
    skipped = set()
    session(ext, classes, auto, ck, skipped)
    for line in sorted(skipped):
        print("skip  " + line)
    for line in ck.failures[:60]:
        print(line)
    if len(ck.failures) > 60:
        print("... and %d more" % (len(ck.failures) - 60))
    print("%s: %d classes, %d attributes, %d checks, %d failed, %d skipped"
          % (ck.label, len(classes), attrs, ck.n, len(ck.failures), len(skipped)))
    return 1 if ck.failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
