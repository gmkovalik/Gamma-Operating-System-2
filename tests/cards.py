import ctypes as C, hashlib, hmac, os, struct, sys

dll = C.CDLL(os.path.join(os.path.dirname(__file__), "..", "build", "cards.dll"))
for f in "t_read t_join t_status t_search".split(): getattr(dll, f).restype = C.c_char_p
dll.t_seal.argtypes = [C.c_char_p, C.c_uint64, C.c_char_p, C.c_char_p, C.c_int, C.c_char_p]
dll.t_config.restype = C.c_uint32
READ, WRITE, SAY = C.CFUNCTYPE(C.c_uint32, C.c_uint32, C.c_int), C.CFUNCTYPE(None, C.c_uint32, C.c_uint32, C.c_int), C.CFUNCTYPE(None, C.c_char_p)
failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"{what:<66} {'ok' if ok else 'FAIL'}")


def mem(a, n): return C.string_at(a, n)
def put(a, d): C.memmove(a, bytes(d), len(d))


def xt(a): return (a << 1 ^ (0x11B if a & 128 else 0)) & 255
def mul(a, b):
    r = 0
    while b:
        if b & 1: r ^= a
        a = xt(a); b >>= 1
    return r
SB = [0] * 256
for i in range(256):
    x = next((j for j in range(256) if mul(i, j) == 1), 0)
    SB[i] = 0x63 ^ x ^ (x << 1 | x >> 7) & 255 ^ (x << 2 | x >> 6) & 255 ^ (x << 3 | x >> 5) & 255 ^ (x << 4 | x >> 4) & 255


def aes(key, block):
    w = [list(key[i:i + 4]) for i in range(0, 16, 4)]
    r = 1
    for i in range(4, 44):
        t = list(w[-1])
        if i % 4 == 0: t = [SB[b] for b in t[1:] + t[:1]]; t[0] ^= r; r = xt(r)
        w.append([a ^ b for a, b in zip(w[i - 4], t)])
    k = [sum(w[i:i + 4], []) for i in range(0, 44, 4)]
    s = [a ^ b for a, b in zip(block, k[0])]
    for n in range(1, 11):
        s = [SB[s[(i + 4 * (i % 4)) % 16]] for i in range(16)]
        if n < 10:
            s = [mul(s[c + i], 2) ^ mul(s[c + (i + 1) % 4], 3) ^ s[c + (i + 2) % 4] ^ s[c + (i + 3) % 4] for c in (0, 4, 8, 12) for i in range(4)]
        s = [a ^ b for a, b in zip(s, k[n])]
    return bytes(s)


def xor(a, b): return bytes(x ^ y for x, y in zip(a, b))


def wrap(kek, plain):
    a, r = b"\xA6" * 8, [plain[i:i + 8] for i in range(0, len(plain), 8)]
    for j in range(6):
        for i in range(len(r)):
            b = aes(kek, a + r[i])
            a = xor(b[:8], struct.pack(">Q", len(r) * j + i + 1))
            r[i] = b[8:]
    return a + b"".join(r)


def ccm(key, header, count, plain):
    nonce = b"\0" + header[10:16] + count.to_bytes(6, "big")
    fc = struct.pack("<H", struct.unpack("<H", header[:2])[0] & ~0x3870 | 0x4000)
    aad = fc + header[4:22] + struct.pack("<H", struct.unpack("<H", header[22:24])[0] & 15)
    m = struct.pack(">H", len(aad)) + aad
    m += b"\0" * (-len(m) % 16) + plain
    m += b"\0" * (-len(m) % 16)
    x = aes(key, b"\x59" + nonce + struct.pack(">H", len(plain)))
    for i in range(0, len(m), 16): x = aes(key, xor(x, m[i:i + 16]))
    s = lambda i: aes(key, b"\x01" + nonce + struct.pack(">H", i))
    return b"".join(xor(plain[i:i + 16], s(i // 16 + 1)) for i in range(0, len(plain), 16)), xor(x[:8], s(0))


def seal(key, header, count, plain, key_id=0):
    c = count.to_bytes(6, "little")
    data, mic = ccm(key, header, count, plain)
    return c[:2] + bytes([0, 0x20 | key_id << 6]) + c[2:] + data + mic


def unseal(key, header, body):
    count = int.from_bytes(body[:2] + body[4:8], "little")
    plain, _ = ccm(key, header, count, body[8:-8])
    _, mic = ccm(key, header, count, plain)
    return count, plain if mic == body[-8:] else None


AP, ME = bytes.fromhex("020000aabbcc"), bytes.fromhex("0012f0112233")
RSN = bytes.fromhex("30140100000fac040100000fac040100000fac020000")
SNAP = b"\xAA\xAA\x03\0\0\0"


class AccessPoint:
    def __init__(s, chip, ssid, password, rsn=RSN):
        s.chip, s.ssid, s.rsn, s.password = chip, ssid, rsn, password
        s.pmk = hashlib.pbkdf2_hmac("sha1", password, ssid, 4096, 32) if password else None
        s.replay, s.sent, s.ptk, s.log, s.frames, s.counts, s.gsent = 0, 0, None, [], [], [], 0
        s.gtk = bytes(range(16))

    live = None

    def beacon(s, channel=6):
        body = struct.pack("<QHH", 123456789, 100, 0x0011 if s.password else 1) + b"\0" + bytes([len(s.ssid)]) + s.ssid
        body += bytes.fromhex("010882848b960c121824") + b"\x03\x01" + bytes([channel]) + bytes.fromhex("3204 3048606c".replace(" ", ""))
        return b"\x80\0\0\0" + b"\xFF" * 6 + AP + AP + b"\0\0" + body + (s.rsn if s.password else b"")

    def to_me(s, plain, locked, dest=None, src=None, count=None, key=None, key_id=0):
        h = bytes([8, 2 | (0x40 if locked else 0), 0, 0]) + (dest or ME) + AP + (src or AP) + b"\x10\x00"
        if locked:
            if count is None:
                if key: s.gsent += 1; count = s.gsent
                else: s.sent += 1; count = s.sent
            plain = seal(key or s.live, h, count, plain, key_id)
        s.chip.frame(h + plain)

    def key(s, info, nonce=b"\0" * 32, data=b"", mic=True, locked=False, replay=None):
        if replay is None: s.replay += 1; replay = s.replay
        m = bytearray(b"\x02\x03" + struct.pack(">H", 95 + len(data)) + b"\x02" + struct.pack(">HHQ", info, 16, replay) + nonce + b"\0" * 48 + struct.pack(">H", len(data)) + data)
        if mic: m[81:97] = hmac.new(s.ptk[:16], bytes(m), "sha1").digest()[:16]
        s.to_me(SNAP + b"\x88\x8E" + bytes(m), locked)

    def gtk_data(s, rsn=b"", key_id=1):
        d = rsn + bytes.fromhex("dd16000fac01") + bytes([key_id, 0]) + s.gtk
        if len(d) % 8: d += b"\xDD" + b"\0" * (-(len(d) + 1) % 8)
        return wrap(s.ptk[16:32], d)

    def hello(s):
        s.anonce = os.urandom(32)
        s.key(0x008A, s.anonce, mic=False)

    def got(s, header, body):
        assert header[4:10] == AP and header[10:16] == ME and header[1] & 1
        if header[1] & 0x40:
            count, plain = unseal(s.live, header, body)
            s.counts.append(count)
            if plain is None: s.log.append("bad seal"); return
        else: plain = body
        assert plain[:6] == SNAP
        if plain[6:8] != b"\x88\x8E": s.frames.append((header[16:22] + header[10:16] + plain[6:], bool(header[1] & 0x40))); return
        m = plain[8:]
        info, replay = struct.unpack(">H", m[5:7])[0], struct.unpack(">Q", m[9:17])[0]
        if replay != s.replay: s.log.append("wrong replay"); return
        if info == 0x010A:
            nonces, macs = sorted([s.anonce, m[17:49]]), sorted([AP, ME])
            ptk = b"".join(hmac.new(s.pmk, b"Pairwise key expansion\0" + b"".join(macs + nonces) + bytes([i]), "sha1").digest() for i in range(3))[:48]
            if hmac.new(ptk[:16], m[:81] + b"\0" * 16 + m[97:], "sha1").digest()[:16] != m[81:97]: s.log.append("wrong password"); return
            s.ptk, s.rules = ptk, m[99:]
            s.log.append("message 2")
            s.third()
        elif hmac.new(s.ptk[:16], m[:81] + b"\0" * 16 + m[97:], "sha1").digest()[:16] == m[81:97]:
            if info == 0x030A: s.live = s.ptk[32:]
            s.log.append({0x030A: "message 4", 0x0302: "group 2"}.get(info, hex(info)))
        else: s.log.append("bad check")

    def third(s): s.key(0x13CA, s.anonce, s.gtk_data(s.sent_rsn if hasattr(s, "sent_rsn") else s.rsn))


class Chip:
    """Intel 2200: registers, memory, loader DMA, queues"""
    def __init__(s):
        s.direct, s.sram, s.far = {}, bytearray(0x30000), {}
        s.far_at = s.fill_at = 0
        s.reg = {0x20: 0, 0x24: 0, 0x30: 0x10000, 0x08: 0, 0x0C: 0}
        s.stage, s.loaded, s.micro, s.commands, s.rx_index, s.joined = 0, {}, bytearray(), [], 0, False
        s.prom = bytearray(256); s.prom[0x42:0x48] = ME; s.prom[0x49] = 5
        s.pins, s.bits, s.out, s.problems, s.ap, s.silent = 0, [], [], [], None, False
        s.item = 0

    def read(s, a, size):
        if a == 0x10: return s.far_at
        if a == 0x14: return s.far_read()
        if a in s.reg: return s.reg[a]
        if 0x200 <= a < 0x1000: return s.direct.get(a & ~3, 0)
        if a == 0x90: return 0
        s.problems.append(f"read {a:x}")
        return 0

    def write(s, a, v, size):
        if a == 0x10: s.far_at = v
        elif a == 0x14: s.far_write(v, size)
        elif a == 0x18: s.fill_at = v
        elif a == 0x1C: s.sram[s.fill_at:s.fill_at + 4] = struct.pack("<I", v); s.fill_at += 4
        elif a == 0x08: s.reg[8] &= ~v
        elif a == 0x20:
            if v & 0x200: v |= 0x100
            started = s.reg[0x20] & 1 and not v & 1 and not v & 0x200
            s.reg[0x20] = v & ~0x80
            if started: s.run()
        elif a == 0x24: s.reg[0x24] = v | (1 if v & 4 else 0)
        elif a in (0x0C, 0xFF4): s.reg[a] = v
        elif 0x200 <= a < 0x1000:
            if size == 1: w = bytearray(struct.pack("<I", s.direct.get(a & ~3, 0))); w[a & 3] = v; v = struct.unpack("<I", w)[0]
            s.direct[a & ~3] = v
            if a == 0xF80: s.command_queue(v)
            if a == 0xF84: s.data_queue(v)
        else: s.problems.append(f"write {a:x}")

    def far_read(s):
        a = s.far_at
        if a == 0x3000D0: return 0x27000 + 16 * s.item
        if a == 0x200000: return 1 if s.alive else 0
        if a == 0x200004: s.alive_at += 4; return struct.unpack("<I", s.alive[s.alive_at - 4:s.alive_at])[0]
        if a == 0x300040: return s.prom_bit << 4
        return s.far.get(a, 0)

    def far_write(s, v, size):
        a = s.far_at
        if a == 0x3000A4 and v & 0x100: s.dma()
        elif a == 0x200000:
            if v == 0x80 and s.micro: s.alive = b"\x01" + b"\0" * 24 + b"\x01\0\0"; s.alive_at = 0
            if v == 0: s.alive = b""
        elif a == 0x200010: s.micro += struct.pack("<H", v & 0xFFFF)
        elif a == 0x300040: s.eeprom(v)
        s.far[a] = v

    alive, prom_bit = b"", 0

    def eeprom(s, v):
        rise = v & 1 and not s.pins & 1
        if not v & 2: s.bits = []
        elif rise:
            if len(s.bits) < 12: s.bits.append(v >> 2 & 1)
            else: s.bits.append(0)
            b = s.bits[next((i for i, x in enumerate(s.bits) if x), 0):]
            if len(b) >= 12:
                assert b[:3] == [1, 1, 0]
                at = int("".join(map(str, b[3:11])), 2)
                word = struct.unpack("<H", s.prom[at * 2:at * 2 + 2])[0]
                s.prom_bit = word >> (15 - (len(b) - 12)) & 1 if len(b) < 28 else 0
        s.pins = v

    def dma(s):
        s.item = 0
        if s.far.get(0x3000A0) != 0x27000: s.problems.append("loader list address")
        while s.item < 64:
            c, src, dst, st = struct.unpack("<4I", s.sram[0x27000 + s.item * 16:0x27010 + s.item * 16])
            if not c >> 31: break
            if st != c ^ src ^ dst: s.problems.append("loader check")
            s.loaded[dst] = mem(src, c & 0x1FFF)
            s.item += 1

    def image(s): return b"".join(s.loaded[k] for k in sorted(s.loaded))

    def run(s):
        s.stage += 1
        s.images = getattr(s, "images", []) + [s.image()]
        s.loaded = {}
        s.reg[8] |= 0x01000000
        s.rx_index = 0

    def command_queue(s, w):
        if s.reg[0x20] & 0x301: return
        at = s.direct.get(0x280, 0)
        while at != w:
            t = mem(s.direct[0x200] + at * 128, 128)
            assert t[0] == 1
            s.commands.append((t[4], t[8:8 + t[5]]))
            at = (at + 1) % s.direct[0x204]
            s.direct[0x280] = at
            s.act(*s.commands[-1])

    def act(s, which, d):
        if which == 26:
            for f in s.beacons: s.out.append(("frame", f))
            s.out.append(("note", 13, b"\0\x0b\x01\0"))
        if which == 21:
            if d[2] == 0 and not s.silent:
                s.joined = True
                s.out += [("note", 11, b"\x09" + b"\0" * 27), ("note", 10, b"\x0C"), ("hello",)]
            elif d[2] == 2: s.joined = False; s.out.append(("note", 10, b"\0"))

    beacons = ()

    def data_queue(s, w):
        at = s.direct.get(0x284, 0)
        while at != w:
            t = mem(s.direct[0x208] + at * 128, 128)
            n, ptr, size = struct.unpack("<I", t[88:92])[0], struct.unpack("<I", t[92:96])[0], struct.unpack("<H", t[116:118])[0]
            if t[12] != 11 or n != 1 or not t[17] & 0x20: s.problems.append("data descriptor")
            at = (at + 1) % s.direct[0x20C]
            s.direct[0x284] = at
            s.out.append(("up", t[48:72], mem(ptr, size)))

    def deliver(s, packet):
        r = s.rx_index
        if (r + 1) % 32 == s.direct[0xFA0]: s.problems.append("no receive buffer")
        put(s.direct[0x500 + r * 4], packet)
        s.rx_index = s.direct[0x2A0] = (r + 1) % 32
        s.reg[8] |= 2

    def frame(s, f, rssi=70): s.deliver(b"\x09\0\0\0" + b"\0" * 13 + bytes([rssi]) + b"\0" * 8 + struct.pack("<H", len(f)) + f)

    def pump(s, turns=60, ms=20):
        for _ in range(turns):
            todo, s.out = s.out[:20], s.out[20:]
            for o in todo:
                if o[0] == "frame": s.frame(o[1])
                elif o[0] == "note": s.deliver(b"\x03\0\0\0" + b"\0" * 8 + bytes([o[1], 0]) + struct.pack("<H", len(o[2])) + o[2])
                elif o[0] == "hello" and s.ap and s.ap.password: s.ap.hello()
                elif o[0] == "up": s.ap.got(o[1], o[2])
            dll.t_poll(ms)


class Broadcom:
    def __init__(s):
        s.r = {0x400: 0, 0x000: 0x8400, 0xF98: 0x10000, 0xF9C: 0, 0xF90: 0x60000}
        s.rom = bytearray(128); s.phy = {1: 4, 24: 3, 26: 0xFFFF, 27: 0, 0: 0}
        for i, b in zip((79, 78, 81, 80, 83, 82), ME): s.rom[i] = b
        s.rom[90] = 1; s.sent, s.rx, s.tx, s.problems, s.cam = [], 0, 0, [], {}

    def read(s, a, size):
        if a >= 0x1000: return struct.unpack("<H", s.rom[a - 0x1000:a - 0xFFE])[0]
        if a == 0x20C: return 0x1000 | s.tx * 8
        if a == 0x21C: return 0x2000 | s.rx * 8
        return s.r.get(a, 0)

    def write(s, a, v, size):
        if dll.t_config(0x80) == 0x18002000 and a not in (0xF94, 0x108): s.problems.append("window")
        if a == 0x42C and v & 2: v = 0
        s.r[a] = v
        if a == 0x41C: s.r[a] = 0
        if a == 0x414:
            if v >> 23 & 31 != 1: s.problems.append("phy number")
            reg = v >> 18 & 31
            if v >> 28 & 3 == 2: s.r[a] = v & 0xFFFF0000 | s.phy.get(reg, 0)
            else: s.phy[reg] = v & 0x7FFF if reg == 0 else v & 0xFFFF
            s.r[0x41C] = 1
        if a == 0x428: s.r[a] = v & ~0x80000000; s.cam[v >> 16 & 63] = (s.r.get(0x424), s.r.get(0x420)) if v & 8 else s.cam.get(v >> 16 & 63)
        if a == 0x208:
            while s.tx * 8 != v:
                c, at = struct.unpack("<II", mem(s.r[0x204] - 0x40000000 + s.tx * 8, 8))
                if (c >> 28 & 1) != (s.tx == 31) or c >> 29 != 7 and c >> 30 != 3: s.problems.append(f"send slot {c:x}")
                s.sent.append(mem(at - 0x40000000, c & 0x1FFF))
                s.tx = 0 if c >> 28 & 1 else s.tx + 1

    def give(s, f, flags=0):
        if s.rx * 8 == s.r[0x218]: return False
        c, at = struct.unpack("<II", mem(s.r[0x214] - 0x40000000 + s.rx * 8, 8))
        if len(f) + 4 > c & 0x1FFF: s.problems.append("receive room")
        put(at - 0x40000000, struct.pack("<HH", len(f) + 4, flags) + b"\0" * 26 + f + b"crc!")
        s.rx = 0 if c >> 28 & 1 else s.rx + 1
        return True


chip, said = Chip(), []
now = chip
read = READ(lambda a, n: now.read(a - 0x1000000, n))
write = WRITE(lambda a, v, n: now.write(a - 0x1000000, v & 0xFFFFFFFF, n))
say = SAY(lambda t: said.append(t.decode()))
SIZE = 64 << 20
C.windll.kernel32.VirtualAlloc.restype = C.c_void_p
arena = C.windll.kernel32.VirtualAlloc(C.c_void_p(0x20000000), C.c_size_t(SIZE), 0x3000, 4)
assert arena == 0x20000000
dll.t_setup(read, write, say, C.c_void_p(arena), C.c_size_t(SIZE))


def secret(password, ssid): o = C.create_string_buffer(32); dll.t_password(password, ssid, o); return o.raw


print("--- security, against published values and Python's own")
o = C.create_string_buffer(64)
ok = True
for n in list(range(130)) + [1000]: d = os.urandom(n); dll.t_sha1(d, n, o); ok &= o.raw[:20] == hashlib.sha1(d).digest()
check("SHA-1, 131 lengths", ok)
check("published password key (password, IEEE)", secret(b"password", b"IEEE").hex() == "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e")
check("password key, long password and name", secret(b"x" * 63, b"s" * 32) == hashlib.pbkdf2_hmac("sha1", b"x" * 63, b"s" * 32, 4096, 32))
kek, wrapped = bytes(range(16)), bytes.fromhex("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5")
check("published key wrap (RFC 3394), opened", dll.t_unwrap(kek, wrapped, 24, o) == 1 and o.raw[:16].hex() == "00112233445566778899aabbccddeeff")
check("this test's own wrap gives the published value", wrap(kek, bytes.fromhex("00112233445566778899aabbccddeeff")) == wrapped)
check("a damaged key wrap is refused", not dll.t_unwrap(kek, wrapped[:-1] + b"\0", 24, o))
h = bytes.fromhex("0848c32c0fd2e128a57c5030f1844408abaea5b8fcba8033")
p = bytes.fromhex("f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050")
want = "0ce70020769703b5f3d0a2fe9a3dbf2342a643e43246e80c3c04d0197845ce0b16f97623"
n = dll.t_seal(bytes.fromhex("c97c1f67ce371185514a8a19f2bdd52f"), 0xB5039776E70C, h, p, len(p), o)
check("published sealed frame (802.11 annex)", o.raw[:n].hex() == want)
check("this test's own sealing gives the published value", seal(bytes.fromhex("c97c1f67ce371185514a8a19f2bdd52f"), h, 0xB5039776E70C, p).hex() == want)

print("--- Intel 2200 driver")
dll.t_start(0x4220)
dll.t_poll(10)
check("without the firmware file it says what is missing", b"ipw2200-bss.fw" in dll.t_status())


def chunks(seed, sizes):
    out, plain, at = b"", b"", 0x1000 * seed
    for n in sizes: d = os.urandom(n); out += struct.pack("<II", at, n) + d; plain += d; at += n
    return out, plain


boot_code, boot_plain = chunks(1, [600, 12])
radio = os.urandom(2000)
main_code, main_plain = chunks(2, [40000, 9000, 4])
fw = struct.pack("<4I", 0x00030001, len(boot_code), len(radio), len(main_code)) + boot_code + radio + main_code
dll.t_file(b"ipw2200-bss.fw", fw, len(fw))
home, cafe = AccessPoint(chip, b"Home", b"correct horse"), AccessPoint(chip, b"Cafe", None)
old = AccessPoint(chip, b"Old", b"whatever1", RSN.replace(b"\x00\x0f\xac\x04\x01", b"\x00\x0f\xac\x02\x01", 1))
chip.ap = home
chip.beacons = [home.beacon(), cafe.beacon().replace(AP, b"\2\0\0\0\0\2"), old.beacon().replace(AP, b"\2\0\0\0\0\3"), home.beacon()[:50]]
dll.t_poll(5000)
chip.pump()
check("starter, radio code and main program arrived whole", chip.images == [boot_plain, main_plain] and bytes(chip.micro) == radio)
check("the copy of the card's memory was made", all(chip.direct.get(0xA20 + i, 0) == struct.unpack("<I", chip.prom[i:i + 4])[0] for i in range(0, 256, 4)))
check("settings were sent in order", [c for c, _ in chip.commands[:8]] == [35, 35, 11, 6, 22, 15, 34, 2])
m = C.create_string_buffer(6); dll.t_mac(0, m)
check("hardware address read", m.raw == ME)
found, name = {}, C.create_string_buffer(40)
signal, lock = C.c_int(), C.c_int()
for i in range(dll.t_net(99, None, None, None)): dll.t_net(i, name, C.byref(signal), C.byref(lock)); found[name.value] = (signal.value, lock.value)
check("networks found with their kind of security", found == {b"Home": (-42, 1), b"Cafe": (-42, 0), b"Old": (-42, 2)})
check("older security is refused", b"not supported" in (dll.t_join(b"Old", b"whatever1") or b""))
check("a short password is refused", b"8 to 63" in (dll.t_join(b"Home", b"short") or b""))
check("a locked network needs a password", b"needs a password" in (dll.t_join(b"Home", b"") or b""))

check("wrong password: joining starts", dll.t_join(b"Home", b"wrong horse") is None)
chip.pump(600)
check("wrong password: it is told, and nothing is saved", b"did not accept the password" in dll.t_status() and "wrong password" in home.log and not dll.t_link(0) and dll.t_read(b"wifi-networks.txt") == b"")

home.log.clear()
check("right password: joining starts", dll.t_join(b"Home", b"correct horse") is None)
a = [d for c, d in chip.commands if c == 21][-1]
check("the join request names the access point and channel", a[0] == 6 and a[8:14] == AP and a[28:34] == AP and len(a) == 40 and struct.unpack("<H", a[4:6])[0] == 2)
chip.pump(30)
check("the four messages were exchanged", home.log == ["message 2", "message 4"] and home.rules == RSN)
check("connected", dll.t_status() == b"Connected to Home" and dll.t_link(0) == 1)
check("the network is remembered without its password", dll.t_read(b"wifi-networks.txt") == home.pmk.hex().encode() + b" Home\n")

PC = bytes.fromhex("020000112233")
def up(d, dest=PC, i=0): f = dest + ME + b"\x08\0" + d; return dll.t_send(i, f, len(f)), f
def down(i=0): b = C.create_string_buffer(1600); n = dll.t_recv(i, b, 1600); return b.raw[:n] if n > 0 else None
def drain():
    r = []
    while (x := down()) is not None: r.append(x)
    return r
sent = [up(os.urandom(n))[1] for n in (46, 100, 1499, 1500, 1)]
chip.pump(5)
check("sent frames arrive sealed and correct", [f for f, _ in home.frames] == sent and all(k for _, k in home.frames))
check("each sealed frame has its own number", len(set(home.counts)) == len(home.counts) and home.counts == sorted(home.counts))
d = [os.urandom(n) for n in (46, 1500)]
for x in d: home.to_me(SNAP + b"\x08\0" + x, True, src=PC)
home.to_me(SNAP + b"\x08\x06hello", True, dest=b"\xFF" * 6, src=PC, key=home.gtk, key_id=1)
chip.pump(2)
check("received frames are opened, broadcast too", drain() == [ME + PC + b"\x08\0" + x for x in d] + [b"\xFF" * 6 + PC + b"\x08\x06hello"])
home.to_me(SNAP + b"\x08\0" + d[0], True, src=PC, count=home.sent)
home.to_me(SNAP + b"\x08\0" + d[0], False, src=PC)
home.to_me(SNAP + b"\x08\0" + d[0], True, src=PC, count=home.sent + 9, key=os.urandom(16))
chip.pump(2)
check("repeated, unsealed and forged frames are dropped", drain() == [])

home.log.clear(); before = home.counts[-1]
home.third(); chip.pump(3); up(b"after"); chip.pump(3)
check("a repeated third message does not reset the numbers", home.log == ["message 4"] and home.counts[-1] > before)
home.gtk, home.gsent = os.urandom(16), 0
home.log.clear()
home.key(0x1382, data=home.gtk_data(key_id=2), locked=True); chip.pump(3)
home.to_me(SNAP + b"\x08\x06again", True, dest=b"\xFF" * 6, src=PC, key=home.gtk, key_id=2); chip.pump(2)
check("a new group key is taken", home.log == ["group 2"] and drain() == [b"\xFF" * 6 + PC + b"\x08\x06again"])
home.log.clear(); home.sent = 0
old_ptk = home.ptk
home.hello(); chip.pump(8)
up(b"fresh keys"); home.to_me(SNAP + b"\x08\0back", True, src=PC); chip.pump(3)
check("new keys during a connection", home.log == ["message 2", "message 4"] and home.ptk != old_ptk and home.frames[-1][0].endswith(b"fresh keys") and drain() == [ME + PC + b"\x08\0back"])
for i in range(200): home.to_me(SNAP + b"\x08\0" + bytes([i]), True, src=PC); chip.pump(1, 1); got = drain(); ok = got == [ME + PC + b"\x08\0" + bytes([i])]; assert ok, i
for i in range(200): assert up(bytes([i]))[0]; chip.pump(1, 1)
check("200 frames each way, around both rings", home.frames[-1][0][-1] == 199)

chip.out.append(("note", 10, b"\0")); chip.pump(2)
check("losing the access point is noticed", not dll.t_link(0) and b"lost" in dll.t_status())
home.log.clear(); chip.pump(1500)
check("it joins a known network again by itself", dll.t_link(0) == 1 and home.log == ["message 2", "message 4"])

home.sent_rsn = RSN[:-2] + b"\x01\0"
dll.t_leave(); chip.pump(5)
check("leaving works", not chip.joined and not dll.t_link(0))
home.log.clear(); dll.t_join(b"Home", b"correct horse"); chip.pump(30)
check("a changed security list in message 3 is refused", home.log == ["message 2"] and not dll.t_link(0))
del home.sent_rsn
chip.pump(700)

chip.ap = cafe
cafe.log.clear()
dll.t_leave(); chip.pump(1500); dll.t_search(); chip.pump(20)
cafe.frames.clear()
AP_save, AP = AP, b"\2\0\0\0\0\2"
check("open network: joining starts", dll.t_join(b"Cafe", None) is None)
chip.pump(10)
x = up(b"plain")[1]; chip.pump(3); cafe.to_me(SNAP + b"\x08\0reply", False, src=PC); chip.pump(2)
check("open network: frames both ways, unsealed", cafe.frames == [(x, False)] and drain() == [ME + PC + b"\x08\0reply"])
AP = AP_save
chip.reg[0x30] = 0; chip.pump(2)
check("the wireless switch is noticed", b"switch" in dll.t_status() and not dll.t_link(0))
chip.reg[0x30] = 0x10000; stage = chip.stage; chip.pump(200)
check("after the switch the card is started again", chip.stage == stage + 2 and b"switch" not in dll.t_status())
chip.reg[8] |= 0x40000000; stage = chip.stage; chip.pump(200)
check("after a fault the card is started again", chip.stage == stage + 2)
chip.pump(1500)
import random
random.seed(5)
chip.ap = home
dll.t_leave(); chip.pump(5); dll.t_search(); chip.pump(20); dll.t_join(b"Home", b"correct horse"); chip.pump(40)
good = dll.t_link(0)
for i in range(4000):
    f = bytearray(random.choice([home.beacon(), b"\x08\x02\0\0" + ME + AP + PC + b"\0\0" + SNAP + b"\x88\x8E\x02\x03\0\x5f\x02" + os.urandom(120), b"\x88\x42\0\0" + ME + AP + PC + b"\0\0\0\0" + os.urandom(60)]))
    for _ in range(random.randrange(1, 6)): f[random.randrange(len(f))] = random.randrange(256)
    chip.frame(bytes(f[:random.randrange(len(f) + 1)]))
    chip.pump(1, 1); drain()
up(b"still here"); chip.pump(3)
check("4000 damaged frames do no harm", good and home.frames[-1][0].endswith(b"still here"))
check("nothing unexpected was asked of the chip", chip.problems == [])
if chip.problems: print(set(chip.problems))

print("--- Broadcom 440x driver")
now = net = Broadcom()
dll.t_start(0x4402)
dll.t_mac(1, m)
check("hardware address read and set as filter", m.raw == ME and net.cam[0] == (0x10000 | ME[0] << 8 | ME[1], int.from_bytes(ME[2:], "big")))
check("bus window restored, part and links set up", dll.t_config(0x80) == 0 and net.r[0xF98] == 0x10000 and net.phy[4] == 0x1E1 and net.r[0x42C] & 1 and net.r[0x428] & 1)
check("link up, full duplex", dll.t_link(1) == 1 and net.r[0x430] & 1)
sent = [up(os.urandom(n), i=1)[1] for n in [46, 1500, 3] * 40]
check("120 frames sent around the ring, short ones filled up", [x[:max(len(x), 60)] for x in net.sent] == [x + b"\0" * (60 - len(x)) for x in sent])
ok = True
for i in range(300): f = os.urandom(60 + i * 4); ok &= net.give(f) and down(1) == f
check("300 frames received around the ring", ok and down(1) is None)
net.give(b"x" * 60, 2)
check("a frame with an error is dropped", down(1) is None and down(1) is None)
n = 0
while net.give(bytes([n]) * 60): n += 1
check("a full ring stops the card and loses nothing", n == 63 and all(down(1) == bytes([i]) * 60 for i in range(n)) and net.give(b"y" * 60) and down(1) == b"y" * 60)
check("nothing unexpected was asked of the chip", net.problems == [])
print("problems:", failures)
if failures or "-v" in sys.argv: print("\n".join(said[-40:]))
sys.exit(failures > 0)
