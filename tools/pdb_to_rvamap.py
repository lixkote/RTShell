#!/usr/bin/env python3
# pdb -> rva map (S_PUB32 straight from the pdb, no dia)
# pdb_to_rvamap.py <module> <version> <file.pdb> [targets...]
import sys, struct, subprocess, io

# msf
class Msf:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        magic = b"Microsoft C/C++ MSF 7.00\r\n\x1aDS\0\0\0"
        if d[:len(magic)] != magic:
            raise SystemExit("not an MSF 7.00 PDB")
        (self.block_size, self.free_map, self.num_blocks,
         self.dir_bytes, _unused, self.dir_block_map) = struct.unpack_from("<IIIIII", d, 32)
        n_dir_blocks = (self.dir_bytes + self.block_size - 1) // self.block_size
        map_block = self.dir_block_map
        idx = struct.unpack_from("<%dI" % n_dir_blocks,
                                 d, map_block * self.block_size)
        dir_data = b"".join(self._block(b) for b in idx)[:self.dir_bytes]
        self._parse_dir(dir_data)

    def _block(self, n):
        off = n * self.block_size
        return self.data[off:off + self.block_size]

    def _parse_dir(self, dd):
        p = 0
        (num_streams,) = struct.unpack_from("<I", dd, p); p += 4
        sizes = list(struct.unpack_from("<%dI" % num_streams, dd, p)); p += 4 * num_streams
        self.streams = []
        for sz in sizes:
            if sz == 0xFFFFFFFF:
                sz = 0
            nb = (sz + self.block_size - 1) // self.block_size
            blocks = list(struct.unpack_from("<%dI" % nb, dd, p)); p += 4 * nb
            self.streams.append((sz, blocks))

    def stream(self, i):
        sz, blocks = self.streams[i]
        return b"".join(self._block(b) for b in blocks)[:sz]

# dbi (stream 3)
def parse_dbi(dbi):
    (sig, ver, age, gs, build, ps, pdbver, symrec, pdbrbld,
     modinfo_sz, seccontrib_sz, secmap_sz, srcinfo_sz, tsmap_sz,
     mfc, optdbg_sz, ec_sz, flags, machine, pad) = struct.unpack_from("<iIIHHHHHHiiiiiIiiHHI", dbi, 0)
    off = 64 + modinfo_sz + seccontrib_sz + secmap_sz + srcinfo_sz + tsmap_sz + ec_sz
    optdbg = dbi[off:off + optdbg_sz]
    dbg = list(struct.unpack_from("<%dH" % (len(optdbg) // 2), optdbg, 0))
    get = lambda i: dbg[i] if len(dbg) > i else 0xFFFF
    # [4] omap from src, [5] final sections, [10] original sections
    return symrec, get(5), get(4), get(10)

# omap: core binaries are bbt/pogo relaid, pdb rvas need mapping or everything is shifted
class Omap:
    def __init__(self, buf):
        n = len(buf) // 8
        pairs = struct.unpack_from("<%dI" % (n * 2), buf, 0)
        self.src = pairs[0::2]
        self.dst = pairs[1::2]

    def map(self, rva):
        import bisect
        i = bisect.bisect_right(self.src, rva) - 1
        if i < 0:
            return None
        to = self.dst[i]
        if to == 0:
            return None  # optimized out
        return to + (rva - self.src[i])

# section headers
def parse_sections(buf):
    vas = []
    for off in range(0, len(buf) - 39, 40):
        vsize, vaddr = struct.unpack_from("<II", buf, off + 8)
        vas.append(vaddr)
    return vas

# S_PUB32 (0x110E)
S_PUB32 = 0x110E
def scan_pub32(symrec):
    out = []  # (name, seg, off)
    p = 0
    n = len(symrec)
    while p + 4 <= n:
        (reclen, kind) = struct.unpack_from("<HH", symrec, p)
        if reclen < 2:
            break
        end = p + 2 + reclen
        if end > n:
            break
        if kind == S_PUB32:
            # flags, offset, segment, name
            flags, offset, seg = struct.unpack_from("<IIH", symrec, p + 4)
            name_start = p + 4 + 10
            z = symrec.index(b"\0", name_start)
            name = symrec[name_start:z].decode("latin1")
            out.append((name, seg, offset))
        p = end
    return out

def demangle_all(names):
    joined = "\n".join(names).encode("latin1", "replace")
    r = subprocess.run(["llvm-undname"], input=joined,
                       capture_output=True)
    return r.stdout.decode("latin1").splitlines()

def pdb_guid_age(msf):
    s1 = msf.stream(1)
    _ver, _sig, age = struct.unpack_from("<III", s1, 0)
    d1, d2, d3 = struct.unpack_from("<IHH", s1, 12)
    d4 = s1[20:28]
    return ("{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}" % ((d1, d2, d3) + tuple(d4)), age)

def emit_map(module, pdb, targets_path):
    import io, contextlib
    want = {}
    for line in open(targets_path, encoding="utf-8"):
        line = line.rstrip("\n")
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        c = line.split("\t")
        if len(c) >= 3 and c[0].lower() == module.lower():
            want[c[2]] = c[1]
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        dump(pdb)
    guid, age = pdb_guid_age(Msf(pdb))
    found = set()
    for row in buf.getvalue().splitlines():
        mangled, _, rva = row.partition("\t")
        if mangled in want:
            print("%s %s %d %s %s" % (module, guid, age, want[mangled], rva))
            found.add(mangled)
    for m, logical in want.items():
        if m not in found:
            sys.stderr.write("MISSING %s %s\n" % (module, logical))

def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "--emit":
        # --emit <module.dll> <file.pdb> <rvamap_targets.tsv>
        emit_map(sys.argv[2], sys.argv[3], sys.argv[4])
        return
    if len(sys.argv) < 4:
        raise SystemExit("usage: pdb_to_rvamap.py <module> <version> <pdb>\n"
                         "       pdb_to_rvamap.py --emit <module.dll> <pdb> <targets.tsv>")
    dump(sys.argv[3])

# python is a piece of shit

def dump(pdb):
    msf = Msf(pdb)
    symrec_idx, sechdr_idx, omap_idx, sechdr_orig_idx = parse_dbi(msf.stream(3))
    pubs = scan_pub32(msf.stream(symrec_idx))

    omap = None
    if omap_idx != 0xFFFF and sechdr_orig_idx != 0xFFFF:
        omap_buf = msf.stream(omap_idx)
        if omap_buf:
            omap = Omap(omap_buf)

    if omap:
        sections = parse_sections(msf.stream(sechdr_orig_idx))
        sys.stderr.write("OMAP present: translating %d symbols\n" % len(pubs))
    else:
        sections = parse_sections(msf.stream(sechdr_idx))

    dropped = 0
    for name, seg, offset in pubs:
        if not (1 <= seg <= len(sections)):
            continue
        rva = sections[seg - 1] + offset
        if omap:
            rva = omap.map(rva)
            if rva is None:
                dropped += 1
                continue
        sys.stdout.write("%s\t%X\n" % (name, rva))
    if dropped:
        sys.stderr.write("OMAP: %d symbols had no mapping (eliminated)\n" % dropped)

if __name__ == "__main__":
    main()
