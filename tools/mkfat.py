import struct, sys

START = 64
TAIL = 64


def make(path, megabytes, bits):
    total = megabytes * 2048
    per_cluster = 1 if bits == 32 else 2
    reserved = 32 if bits == 32 else 1
    root_entries = 0 if bits == 32 else 512
    entry = bits // 8
    fat = 1
    while True:
        data = reserved + 2 * fat + root_entries * 32 // 512
        clusters = (total - data) // per_cluster
        need = ((clusters + 2) * entry + 511) // 512
        if need <= fat:
            break
        fat = need
    image = bytearray((START + total + TAIL) * 512)
    boot = bytearray(512)
    boot[0:11] = b"\xEB\x3C\x90GAMMA2  "
    struct.pack_into("<HBHBHHBHHHII", boot, 11, 512, per_cluster, reserved, 2, root_entries, 0, 0xF8, 0 if bits == 32 else fat, 63, 255, 0, total)
    if bits == 32:
        struct.pack_into("<IHHIHH", boot, 36, fat, 0, 0, 2, 1, 6)
        boot[66] = 0x29
        boot[71:82] = b"TESTDISK   "
    else:
        boot[38] = 0x29
        boot[43:54] = b"TESTDISK   "
    boot[510:512] = b"\x55\xAA"
    at = START * 512
    image[at:at + 512] = boot
    if bits == 32:
        info = bytearray(512)
        struct.pack_into("<I", info, 0, 0x41615252)
        struct.pack_into("<III", info, 484, 0x61417272, clusters - 1, 3)
        info[510:512] = b"\x55\xAA"
        image[at + 512:at + 1024] = info
    first = [0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF] if bits == 32 else [0xFFF8, 0xFFFF]
    for copy in range(2):
        for i, v in enumerate(first):
            struct.pack_into("<I" if bits == 32 else "<H", image, at + (reserved + copy * fat) * 512 + i * entry, v)
    open(path, "wb").write(image)


def check(path, bits):
    image = open(path, "rb").read()
    v = image[START * 512:]
    per_cluster, reserved = v[13], struct.unpack_from("<H", v, 14)[0]
    entries = struct.unpack_from("<H", v, 17)[0]
    fat = struct.unpack_from("<I", v, 36)[0] if bits == 32 else struct.unpack_from("<H", v, 22)[0]
    total = struct.unpack_from("<I", v, 32)[0]
    data = reserved + 2 * fat + entries * 32 // 512
    clusters = (total - data) // per_cluster
    fmt, width, mask = ("I", 4, 0x0FFFFFFF) if bits == 32 else ("H", 2, 0xFFFF)
    tables = [[x & mask for x in struct.unpack_from("<%d%s" % (clusters + 2, fmt), v, (reserved + k * fat) * 512)] for k in range(2)]
    problems = [] if tables[0] == tables[1] else ["the two tables differ"]
    table, owner = tables[0], {}

    def chain(c, name):
        out = []
        while 2 <= c < clusters + 2:
            if c in owner:
                problems.append("%s shares cluster %d with %s" % (name, c, owner[c]))
                break
            owner[c] = name
            out.append(c)
            c = table[c]
        return out

    def read(cs):
        return b"".join(v[(data + (c - 2) * per_cluster) * 512:][:per_cluster * 512] for c in cs)

    def walk(raw, where):
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5 or e[11] == 0x0F or e[11] & 8 or e[0] == 0x2E:
                continue
            name = where + e[:11].decode("latin1")
            c = struct.unpack_from("<H", e, 26)[0] | (struct.unpack_from("<H", e, 20)[0] << 16 if bits == 32 else 0)
            size = struct.unpack_from("<I", e, 28)[0]
            cs = chain(c, name)
            if e[11] & 0x10:
                walk(read(cs), name + "/")
            elif len(cs) != (size + per_cluster * 512 - 1) // (per_cluster * 512):
                problems.append("%s: %d bytes in %d clusters" % (name, size, len(cs)))

    if bits == 32:
        walk(read(chain(struct.unpack_from("<I", v, 44)[0], "root")), "/")
    else:
        walk(v[(reserved + 2 * fat) * 512:][:entries * 32], "/")
    lost = sum(1 for c in range(2, clusters + 2) if table[c] and c not in owner)
    print("%s: %d files and folders' clusters used, %d lost clusters, %d problems" % (path, len(owner), lost, len(problems)))
    for p in problems[:10]:
        print("  ", p)
    return not problems


if __name__ == "__main__":
    command, path, bits = sys.argv[1], sys.argv[2], int(sys.argv[3])
    if command == "make":
        make(path, int(sys.argv[4]), bits)
    elif not check(path, bits):
        sys.exit(1)
