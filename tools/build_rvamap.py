#!/usr/bin/env python3
# symbol dumps + target table -> rvamap.txt
# build_rvamap.py <targets.tsv> <modinfo.tsv> <dumpdir> > rvamap.txt
import sys, os

def read_rows(path):
    for line in open(path, encoding="utf-8"):
        line = line.rstrip("\n")
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        yield line.split("\t")

def basename_no_ext(module):
    return os.path.splitext(module)[0].lower()

def main():
    targets_path, modinfo_path, dumpdir = sys.argv[1], sys.argv[2], sys.argv[3]

    modinfo = {}
    for cols in read_rows(modinfo_path):
        if len(cols) >= 3:
            modinfo[cols[0].lower()] = (cols[1], int(cols[2]))

    dumps = {}
    def dump_for(module):
        key = basename_no_ext(module)
        if key not in dumps:
            p = os.path.join(dumpdir, key + ".tsv")
            d = {}
            if os.path.exists(p):
                for c in (l.rstrip("\n").split("\t") for l in open(p, encoding="latin1")):
                    if len(c) >= 2:
                        d[c[0]] = c[1]
            dumps[key] = d
        return dumps[key]

    emitted = 0
    missing = []
    for cols in read_rows(targets_path):
        if len(cols) < 3:
            continue
        module, logical, mangled = cols[0], cols[1], cols[2]
        if module.lower() not in modinfo:
            continue  # no guid yet
        guid, age = modinfo[module.lower()]
        rva = dump_for(module).get(mangled)
        if not rva:
            missing.append((module, logical))
            continue
        print("%s %s %d %s %s" % (module, guid, age, logical, rva))
        emitted += 1

    sys.stderr.write("rvamap: %d entries emitted, %d missing\n" % (emitted, len(missing)))
    for m, l in missing:
        sys.stderr.write("  MISSING %s %s\n" % (m, l))

if __name__ == "__main__":
    main()
