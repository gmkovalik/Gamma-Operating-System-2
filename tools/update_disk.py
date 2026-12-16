"""Puts a new Gamma 2 on a disk image that is already in use and leaves its Documents alone.
Run: python tools/update_disk.py used.img dist/gamma2.img"""
import struct
import sys

SECTOR = 512
TABLE = 446
LOADER = [b"EFI        ", b"BOOT       ", b"BOOTX64 EFI"]
LAST = 0xFFFF


class Fat16:
    def __init__(self, disk):
        self.disk = disk
        self.start = struct.unpack_from("<I", disk, TABLE + 8)[0] * SECTOR
        size, self.per, reserved, self.copies, self.entries, _, _, self.table_sectors = struct.unpack_from("<HBHBHHBH", disk, self.start + 11)
        if size != SECTOR or disk[self.start + 54:self.start + 59] != b"FAT16":
            sys.exit("this is not a Gamma 2 disk image")
        self.table = self.start + reserved * SECTOR
        self.root = self.table + self.copies * self.table_sectors * SECTOR
        self.data = self.root + self.entries * 32
        self.cluster = self.per * SECTOR
        sectors = struct.unpack_from("<H", disk, self.start + 19)[0] or struct.unpack_from("<I", disk, self.start + 32)[0]
        self.count = (self.start + sectors * SECTOR - self.data) // self.cluster

    def next(self, n):
        return struct.unpack_from("<H", self.disk, self.table + n * 2)[0]

    def link(self, n, value):
        for copy in range(self.copies):
            struct.pack_into("<H", self.disk, self.table + copy * self.table_sectors * SECTOR + n * 2, value)

    def chain(self, n):
        out = []
        while 2 <= n < self.count + 2 and n not in out:
            out.append(n)
            n = self.next(n)
        return out

    def place(self, n):
        return self.data + (n - 2) * self.cluster

    def find(self, spots, name):
        for spot, length in spots:
            for at in range(spot, spot + length, 32):
                if self.disk[at:at + 11] == name:
                    return at
        sys.exit("the disk has no " + name.decode().strip())

    def loader(self):
        spots = [(self.root, self.entries * 32)]
        for name in LOADER:
            at = self.find(spots, name)
            clusters = self.chain(struct.unpack_from("<H", self.disk, at + 26)[0])
            spots = [(self.place(n), self.cluster) for n in clusters]
        return at, clusters

    def read_loader(self):
        at, clusters = self.loader()
        return b"".join(bytes(self.disk[self.place(n):self.place(n) + self.cluster]) for n in clusters)[:struct.unpack_from("<I", self.disk, at + 28)[0]]

    def write_loader(self, data):
        at, old = self.loader()
        need = (len(data) + self.cluster - 1) // self.cluster
        free = old + [n for n in range(2, self.count + 2) if not self.next(n)]
        if len(free) < need:
            sys.exit("the disk is too full for the new version")
        used = free[:need]
        for n in old:
            self.link(n, 0)
        for i, n in enumerate(used):
            self.link(n, used[i + 1] if i + 1 < need else LAST)
            part = data[i * self.cluster:(i + 1) * self.cluster]
            self.disk[self.place(n):self.place(n) + len(part)] = part
        struct.pack_into("<HI", self.disk, at + 26, used[0], len(data))


def main():
    path, new_path = sys.argv[1:3]
    disk, new = bytearray(open(path, "rb").read()), bytearray(open(new_path, "rb").read())
    old_fat, new_fat = Fat16(disk), Fat16(new)
    if old_fat.start != new_fat.start or disk[TABLE:512] != new[TABLE:512]:
        sys.exit("the disk is divided differently, so it cannot be updated")
    data = new_fat.read_loader()
    old_fat.write_loader(data)
    disk[:old_fat.start] = new[:new_fat.start]
    if Fat16(disk).read_loader() != data:
        sys.exit("the check after writing failed, nothing was changed")
    open(path, "wb").write(disk)
    print("updated " + path)


if __name__ == "__main__":
    main()
