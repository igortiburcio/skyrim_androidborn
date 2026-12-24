#!/usr/bin/env python3
"""Audits the uncovered byte ranges (.gaps) left by discover.py.

For each module it reads the executable image, analysis/functions*.json and
analysis/functions*.json.gaps, then classifies every gap (padding, zeroes,
strings, pointer/jump tables, candidate code or other data), records which
gaps are referenced from code/data, and checks gen/ for direct calls or tail
jumps whose target has no recompiled function.

Usage:
    tools/gap_audit.py [GAME_DIR] [OUT_JSON]

Defaults: GAME and analysis/gap_audit.json.  Needs capstone and pefile
(tests/python/requirements.txt).

This is a read-only diagnostic: it never changes analysis/ or gen/.
"""
import collections
import glob
import json
import os
import re
import struct
import sys

import capstone

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import peimg  # noqa: E402

CASES = [
    ("exe", "TESV_unpacked.exe", "functions.json", None),
    ("d3dx9", "d3dx9_42.dll", "functions_d3dx.json", 0x08000000),
    ("bink", "binkw32.dll", "functions_bink.json", 0x09000000),
    ("x3da", "X3DAudio1_7.dll", "functions_x3da.json", 0x0A000000),
]

JUNK = {
    "in", "out", "insb", "insd", "insw", "outsb", "outsd", "outsw", "hlt",
    "retf", "iretd", "les", "lds", "arpl", "bound", "into", "sti", "cli",
    "daa", "das", "aaa", "aas", "aam", "aad", "salc", "sldt", "lcall",
    "ljmp", "xabort", "int1", "fstpnce", "lock sbb", "fbld", "loope",
    "loopne", "enter", "jo", "jno",
}

PADS = (
    b"\xcc", b"\x90", b"\x8d\x49\x00", b"\x8b\xff",
    b"\x8d\xa4\x24\x00\x00\x00\x00", b"\x8d\x9b\x00\x00\x00\x00",
    b"\x8d\x64\x24\x00",
)

CALL_RE = re.compile(
    r"M32\(esp\) = 0x([0-9A-Fa-f]+)u;\s*SPILL\(\);\s*"
    r"rt_call\(c, 0x([0-9A-Fa-f]+)u\);\s*RELOAD\(\);")
TAIL_RE = re.compile(
    r"\{\s*SPILL\(\);\s*rt_call\(c, 0x([0-9A-Fa-f]+)u\);\s*return;\s*\}")
UNIMPL_RE = re.compile(
    r'rt_unimpl\(c, 0x([0-9A-Fa-f]+)u, "([^"]*)"\)')
FUNC_RE = re.compile(r"void f_([0-9A-Fa-f]+)\(CPU \*c\) \{")


def strip_pad(data):
    """Number of leading alignment/hotpatch bytes."""
    pos = 0
    changed = True
    while changed:
        changed = False
        for pad in PADS:
            if data.startswith(pad, pos):
                pos += len(pad)
                changed = True
    return pos


def pointer_table(data, addr, base, code_ranges):
    """True when data is mostly an array of addresses into executable code."""
    def in_code(v):
        return any(lo <= v < hi for lo, hi in code_ranges)

    best = (0, 0, 0)
    limit = min(len(data), 32)
    for off in range(0, min(limit, len(data))):
        words = len(data[off:]) // 4
        if words < 3:
            continue
        vals = [struct.unpack_from("<I", data, off + 4 * k)[0] for k in range(words)]
        hits = sum(1 for v in vals if in_code(v))
        if hits >= 3 and hits * 2 >= words and hits > best[0]:
            best = (hits, words, off)
    return best if best[0] else None


def classify(data, addr, base, code_ranges):
    flags = []
    if not any(data):
        flags.append("zeros")
    if all(b in (0, 0xCC, 0x90, 0x66) for b in data):
        flags.append("pad")
    n = len(data)
    if n >= 4:
        printable = sum(1 for b in data if 32 <= b < 127 or b in (9, 10, 13, 0))
        if printable / n > 0.85:
            flags.append("string")
    if n >= 6:
        pairs = data[0:n - (n & 1):2]
        if pairs and sum(1 for b in pairs if 32 <= b < 127 or b == 0) / len(pairs) > 0.85 \
                and sum(1 for b in data[1:n - (n & 1):2] if b == 0) > len(pairs) * 0.5:
            flags.append("string_utf16")
    body = data[strip_pad(data):]
    ptab = pointer_table(body, addr, base, code_ranges) if body else None
    if ptab:
        flags.append("pointer_table")
    if "string" not in flags and "string_utf16" not in flags and not ptab:
        if body:
            ins = list(md.disasm(body, addr))
            consumed = sum(i.size for i in ins)
            if ins and consumed == len(body) and all(i.mnemonic not in JUNK for i in ins):
                flags.append("decodes_full")
                if body[:3] == b"\x55\x8b\xec" or body[:5] == b"\x8b\xff\x55\x8b\xec" \
                        or body[:1] in (b"\x53", b"\x55", b"\x56", b"\x57") \
                        or body[:2] in (b"\x83\xec", b"\x81\xec"):
                    flags.append("code_prologue")
    if "zeros" in flags or "pad" in flags:
        category = "padding"
    elif "string" in flags or "string_utf16" in flags:
        category = "string"
    elif ptab:
        category = "data_pointer_table"
    elif "code_prologue" in flags:
        category = "code_prologue"
    elif "decodes_full" in flags:
        category = "code_decode_candidate"
    elif not body:
        category = "padding"
    else:
        category = "data_other"
    return category, flags, ptab


def load_gen_functions(mod):
    """Function starts present in gen/funcs_*.h and generated table."""
    hdr = {"exe": "funcs_exe.h", "d3dx9": "funcs_d3dx9.h",
           "bink": "funcs_bink.h", "x3da": "funcs_x3da.h"}[mod]
    path = os.path.join(ROOT, "gen", hdr)
    if not os.path.exists(path):
        return set()
    return set(int(x, 16) for x in re.findall(r"void f_([0-9A-Fa-f]+)\(", open(path).read()))


def audit_gen(mod, starts, in_code):
    """Missing rt_call targets and unsupported-instruction traps in gen/."""
    missing_calls = []
    missing_tails = []
    unimpl = collections.Counter()
    unimpl_sites = []
    files = sorted(glob.glob(os.path.join(ROOT, "gen", "%s_*.c" % mod)))
    for path in files:
        if os.path.basename(path).startswith("image_"):
            continue
        text = open(path, errors="replace").read()
        func_at = []
        for m in FUNC_RE.finditer(text):
            func_at.append((m.start(), int(m.group(1), 16)))

        def enclosing(pos):
            line = text.count("\n", 0, pos) + 1
            name = None
            for off, fn in func_at:
                if off > pos:
                    break
                name = fn
            return line, name

        for m in CALL_RE.finditer(text):
            tgt = int(m.group(2), 16)
            if tgt not in starts and in_code(tgt):
                line, fn = enclosing(m.start())
                missing_calls.append({
                    "target": "0x%08X" % tgt, "return": "0x%08X" % int(m.group(1), 16),
                    "file": os.path.basename(path), "line": line,
                    "caller": "0x%X" % fn if fn is not None else None,
                })
        for m in TAIL_RE.finditer(text):
            tgt = int(m.group(1), 16)
            if tgt not in starts and in_code(tgt):
                line, fn = enclosing(m.start())
                missing_tails.append({
                    "target": "0x%08X" % tgt, "file": os.path.basename(path),
                    "line": line, "caller": "0x%X" % fn if fn is not None else None,
                })
        for m in UNIMPL_RE.finditer(text):
            addr = int(m.group(1), 16)
            name = m.group(2)
            line, fn = enclosing(m.start())
            unimpl[name] += 1
            unimpl_sites.append({
                "address": "0x%08X" % addr, "instruction": name,
                "file": os.path.basename(path), "line": line,
                "function": "0x%X" % fn if fn is not None else None,
            })
    return {
        "missing_direct_calls": missing_calls,
        "missing_tail_calls": missing_tails,
        "unimplemented_instructions": dict(unimpl.most_common()),
        "unimplemented_sites": unimpl_sites,
    }


def find_file(game_dir, filename):
    path = os.path.join(game_dir, filename)
    if os.path.exists(path):
        return path
    want = filename.lower()
    for name in os.listdir(game_dir):
        if name.lower() == want:
            return os.path.join(game_dir, name)
    raise SystemExit("missing %s in %s" % (filename, game_dir))


def audit_module(mod, filename, analysis_name, new_base, game_dir):
    path = find_file(game_dir, filename)
    pe, base, img = peimg.load(path, new_base)
    fjson = os.path.join(ROOT, "analysis", analysis_name)
    data = json.load(open(fjson))
    funcs = {int(k, 16): [tuple(b) for b in v] for k, v in data["functions"].items()}
    starts = set(funcs)
    gaps = [tuple(x) for x in json.load(open(fjson + ".gaps"))]
    code_ranges = [(base + s.VirtualAddress,
                    base + s.VirtualAddress + s.Misc_VirtualSize)
                   for s in pe.sections if s.Characteristics & 0x20000000]

    def in_code(a):
        return any(lo <= a < hi for lo, hi in code_ranges)

    gen_info = audit_gen(mod, starts, in_code)
    called_gaps = set()
    for item in gen_info["missing_direct_calls"]:
        called_gaps.add(int(item["target"], 16))

    # Map gap bytes to gap index for pointer/xref lookup.
    owner = {}
    for i, (a, b) in enumerate(gaps):
        for x in range(a, b):
            owner[x] = i
    ptr_refs = collections.Counter()
    ptr_examples = collections.defaultdict(list)
    for off in range(0, len(img) - 3, 4):
        v = struct.unpack_from("<I", img, off)[0]
        if v in owner and not (base + off in owner):
            gi = owner[v]
            ptr_refs[gi] += 1
            if len(ptr_examples[gi]) < 5:
                ptr_examples[gi].append("0x%08X" % (base + off))

    # Rel32 calls/jmps from covered bytes into gaps (candidate refs; may have
    # false positives inside instruction bytes, so reported for follow-up).
    covered = sorted((a, b) for rs in funcs.values() for a, b in rs)
    cov_starts = [a for a, _ in covered]

    def is_covered(a):
        import bisect
        k = bisect.bisect_right(cov_starts, a) - 1
        return k >= 0 and covered[k][0] <= a < covered[k][1]

    rel_refs = collections.Counter()
    rel_examples = collections.defaultdict(list)
    lo, hi = code_ranges[0][0], code_ranges[-1][1]
    for a in range(lo, hi - 5):
        if not is_covered(a):
            continue
        op = img[a - base]
        if op in (0xE8, 0xE9):
            rel = struct.unpack_from("<i", img, a + 1 - base)[0]
            t = (a + 5 + rel) & 0xFFFFFFFF
            if t in owner:
                gi = owner[t]
                rel_refs[gi] += 1
                if len(rel_examples[gi]) < 5:
                    rel_examples[gi].append("0x%08X" % a)

    cats = collections.Counter()
    cat_bytes = collections.Counter()
    rows = []
    for i, (a, b) in enumerate(gaps):
        raw = bytes(img[a - base:b - base])
        category, flags, ptab = classify(raw, a, base, code_ranges)
        if any(t in called_gaps for t in range(a, b)):
            category = "missing_code_called"
            flags = list(dict.fromkeys(flags + ["called_without_function"]))
        elif "code_prologue" in flags:
            category = "code_prologue"
        elif rel_refs[i] and category not in ("data_pointer_table", "string", "string_utf16", "padding"):
            category = "code_relref_candidate"
        if ptr_refs[i]:
            flags = list(dict.fromkeys(flags + ["ptr_referenced"]))
        if rel_refs[i]:
            flags = list(dict.fromkeys(flags + ["rel_referenced"]))
        cats[category] += 1
        cat_bytes[category] += b - a
        rows.append({
            "start": "0x%08X" % a, "end": "0x%08X" % b, "size": b - a,
            "category": category, "flags": flags,
            "ptr_refs": ptr_refs[i], "rel_refs": rel_refs[i],
            "ptr_examples": ptr_examples[i], "rel_examples": rel_examples[i],
            "pointer_table": list(ptab) if ptab else None,
        })

    return {
        "module": mod, "base": "0x%08X" % base,
        "functions": len(funcs), "gaps": len(gaps),
        "gap_bytes": sum(b - a for a, b in gaps),
        "categories": dict(cats), "category_bytes": dict(cat_bytes),
        "highlighted_gaps": [r for r in rows
                             if r["category"] in ("missing_code_called", "code_prologue",
                                                  "code_relref_candidate")
                             or (r["category"] == "code_decode_candidate"
                                 and (r["ptr_refs"] or r["rel_refs"]))],
        "gaps_detail": rows,
        "gen": gen_info,
    }


def main(argv):
    game_dir = os.path.abspath(argv[1]) if len(argv) > 1 else os.path.join(ROOT, "GAME")
    out_path = argv[2] if len(argv) > 2 else os.path.join(ROOT, "analysis", "gap_audit.json")
    report = {"game_dir": game_dir, "modules": {}}
    for mod, filename, analysis_name, new_base in CASES:
        print("auditing %s ..." % mod, flush=True)
        report["modules"][mod] = audit_module(mod, filename, analysis_name, new_base, game_dir)
        m = report["modules"][mod]
        print("  %d functions, %d gaps (%d bytes)" % (m["functions"], m["gaps"], m["gap_bytes"]))
        print("  categories:", m["categories"])
        print("  missing direct calls:", len(m["gen"]["missing_direct_calls"]),
              "| code highlights:", len(m["highlighted_gaps"]))
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    json.dump(report, open(out_path, "w"), indent=1)
    print("wrote", out_path)


if __name__ == "__main__":
    ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    md.detail = True
    main(sys.argv)
