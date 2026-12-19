"""Draws docs/status.svg: which PS2 library functions this port replaces, and how each PS2 part is handled.

Run from the repository root after a build (it reads generated/game and assets/SLUS_215.03):
    python tools/status_map.py
"""
import glob
import re
import struct
from math import ceil, sqrt

# Library address ranges in SLUS_215.03 (first and last function start, inclusive). Read from the original
# source file names that other PS2 builds linking the same code byte for byte record in their debug data
# (god-hand-decomp progress/unit_sources.json), plus the SDK names in config/game.toml. Functions between
# two different libraries are left out.
LIBRARY_RANGES = [
    (0x100008, 0x100008, "libkernel, SIF"),
    (0x30A2B0, 0x30A870, "libvu0"),
    (0x31DB70, 0x3224F8, "C/C++ library (GCC)"),
    (0x3228C0, 0x36E308, "CRI ADX, Sofdec"),
    (0x3874C0, 0x393F10, "C/C++ library (GCC)"),
    (0x394328, 0x394328, "libcdvd"),
    (0x395058, 0x396E48, "libgraph"),
    (0x397028, 0x397590, "libdma"),
    (0x397630, 0x3983F8, "libpad"),
    (0x3984D8, 0x399CB0, "libcdvd"),
    (0x399D70, 0x3A1100, "libmpeg, libipu"),
    (0x3A11F8, 0x3A12B8, "libsdr"),
    (0x3A1648, 0x3AF118, "C/C++ library (GCC)"),
    (0x3AF880, 0x3B0110, "libkernel, SIF"),
    (0x3B0130, 0x3B0450, "C/C++ library (GCC)"),
    (0x3B0468, 0x3B7C18, "libkernel, SIF"),
    (0x3B7FE0, 0x3B9458, "C/C++ library (GCC)"),
    (0x3BA978, 0x3BAD80, "libmpeg, libipu"),
]

# How this port handles each PS2 part: (group, part, weight, status).
HARDWARE = [
    ("EE", "R5900", 5, "ours"), ("EE", "Kernel", 2.5, "ours"), ("EE", "FPU / MMI", 2.5, "ours"),
    ("EE", "VU0", 1.6, "ours"), ("EE", "DMAC", 1.6, "ours"), ("EE", "INTC", 1, "ours"), ("EE", "Timers", 1, "ours"),
    ("GS / VU1", "GS", 4, "problems"), ("GS / VU1", "VU1", 3, "ours"), ("GS / VU1", "VIF", 2, "ours"),
    ("GS / VU1", "GIF", 1.5, "ours"), ("GS / VU1", "IPU", 1.5, "ours"),
    ("IOP", "IOP", 2, "ours"), ("IOP", "SPU2", 2, "ours"), ("IOP", "CDVD", 2, "ours"),
    ("IOP", "Pads", 1.5, "ours"), ("IOP", "Cards", 1.2, "ours"),
]

COLORS = {"ours": "#2ea043", "dead": "#196c2e", "compiled": "#3a74d0", "problems": "#d29922", "unused": "#3d434b"}
LEGEND = [("ours", "Our own code"), ("dead", "No longer needed (behind our code)"),
          ("compiled", "Original code, compiled for x64 / arm64"), ("problems", "Ours, open problems"),
          ("unused", "Never called")]
FONT = "font-family='Segoe UI, Helvetica, Arial, sans-serif'"
CELL = 8  # one function: a 7 px square and a 1 px gap


def library_of(addr):
    for lo, hi, name in LIBRARY_RANGES:
        if lo <= addr <= hi:
            return name
    return None


def read_functions():
    src = open("generated/game/ee_func_mapping.cpp", encoding="utf-8").read()
    return {int(a, 16): n for a, n in re.findall(r'\{ 0x([0-9a-f]{8})u, &\w+, "([^"]*)"[^}]*\}', src)}


def read_replaced(funcs):
    """Functions whose work the port's own code does: HLE bindings, EE_FUNC overrides and kernel syscall stubs."""
    hle = open("sdk/runtime/kernel/hle_install.cpp", encoding="utf-8").read()
    bound = set(re.findall(r'bind(?:_cri)?\([^"\n]*"(\w+)"', hle))
    toml = open("config/game.toml", encoding="utf-8").read().split("[symbols]", 1)[1]
    replaced = {int(a, 16) for n, a in re.findall(r"^(\w+) = (0x[0-9a-fA-F]+)", toml, re.M) if n in bound}
    for line in open("generated/game/overrides.txt", encoding="utf-8"):
        if line.strip():
            replaced.add(int(line.split()[0], 16))
    return replaced & set(funcs)


def read_code(funcs):
    """Call edges, and addresses each function builds with lui/addiu, from the generated C++."""
    edges, stubs = {}, set()
    body_re = re.compile(r"EE_IMPL\(sub_([0-9A-F]{8})\) \{(.*?)\n\}", re.S)
    tok_re = re.compile(r"__imp__sub_([0-9A-F]{8})|gpr\[(\d+)\]\.s64\[0\] = ps2::ops::sext32\(\(uint32_t\)\((\d+)u\)\)"
                        r"|gpr\[(\d+)\]\.s64\[0\] = ps2::ops::sext32\(\(uint32_t\)\(c\.gpr\[(\d+)\]\.u32\[0\] \+ "
                        r"\(uint32_t\)\((-?\d+)\)\)\)")
    for path in glob.glob("generated/game/ee_recomp.*.cpp"):
        for name, body in body_re.findall(open(path, encoding="utf-8").read()):
            body = re.sub(r"\n\s*if \(c\.mod_mask .*", "", body, count=1)  # the mod-ELF guard every function opens with
            f, out, hi = int(name, 16), set(), {}
            for call, lui_reg, lui_val, add_dst, add_src, add_imm in tok_re.findall(body):
                if call:
                    out.add(int(call, 16))
                elif lui_reg:
                    hi[lui_reg] = int(lui_val)
                elif add_src in hi:
                    target = (hi[add_src] + int(add_imm)) & 0xFFFFFFFF
                    if target in funcs:
                        out.add(target)
            edges[f] = out - {f}
            if "ps2::kernel::syscall(" in body and body.count(";") <= 4:
                stubs.add(f)
    return edges, stubs


def read_data_refs(funcs):
    """Function addresses stored in the ELF's data sections: vtables, callback tables."""
    elf = open("assets/SLUS_215.03", "rb").read()
    shoff, = struct.unpack_from("<I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", elf, 0x2E)
    sections = [struct.unpack_from("<IIIIII", elf, shoff + i * shentsize) for i in range(shnum)]
    strtab = sections[shstrndx][4]
    refs = set()
    for name, _, _, _, off, size in sections:
        sec = elf[strtab + name:elf.index(b"\0", strtab + name)].decode()
        if sec in (".data", ".sndata", ".rodata"):
            refs.update(w for w, in struct.iter_unpack("<I", elf[off:off + size - size % 4]) if w in funcs)
    return refs


def reach(roots, edges, stop):
    seen, todo = set(roots), list(roots)
    while todo:
        f = todo.pop()
        if f in stop:
            continue
        for g in edges.get(f, ()):
            if g not in seen:
                seen.add(g)
                todo.append(g)
    return seen


def squarify(items, x, y, w, h):
    """Squarified treemap: items are (weight, key); returns key -> (x, y, w, h)."""
    total = sum(v for v, _ in items)
    rest = sorted(((v * w * h / total, k) for v, k in items), key=lambda t: -t[0])
    out = {}
    while rest:
        short = min(w, h)

        def worst(row):
            s = sum(a for a, _ in row)
            return max(max(short * short * a / (s * s), s * s / (short * short * a)) for a, _ in row)

        row = [rest.pop(0)]
        while rest and worst(row + rest[:1]) <= worst(row):
            row.append(rest.pop(0))
        s = sum(a for a, _ in row)
        if w >= h:
            rw, yy = s / h, y
            for a, k in row:
                out[k] = (x, yy, rw, a / rw)
                yy += a / rw
            x, w = x + rw, w - rw
        else:
            rh, xx = s / w, x
            for a, k in row:
                out[k] = (xx, y, a / rh, rh)
                xx += a / rh
            y, h = y + rh, h - rh
    return out


def layout_libraries(libs, cols):
    """Boxes on a grid of function cells; each gets a 2-row label and a 1-cell gap, and must hold its functions."""
    weight = {k: len(v) + 3 * sqrt(len(v)) + 2 for k, v in libs.items()}
    while True:
        rows = ceil(sum(weight.values()) / cols)
        boxes = {}
        for k, (x, y, w, h) in squarify([(v, k) for k, v in weight.items()], 0, 0, cols, rows).items():
            x0, y0, x1, y1 = round(x), round(y), round(x + w), round(y + h)
            boxes[k] = (x0, y0, x1 - x0 - 1, y1 - y0 - 1)
        small = [k for k, (_, _, w, h) in boxes.items() if w * CELL < len(k) * 6 or w * (h - 2) < len(libs[k])]
        if not small:
            return boxes, rows
        for k in small:
            weight[k] *= 1.1


def badge(x, y, label, value, color):
    lw, vw = 7 * len(label) + 16, 7 * len(value) + 14
    return (f"<rect x='{x}' y='{y}' width='{lw + vw}' height='20' rx='4' fill='#30363d'/>"
            f"<rect x='{x + lw}' y='{y}' width='{vw}' height='20' rx='4' fill='{color}'/>"
            f"<rect x='{x + lw}' y='{y}' width='6' height='20' fill='{color}'/>"
            f"<text x='{x + 8}' y='{y + 14}' fill='#e6edf3' font-size='11' {FONT}>{label}</text>"
            f"<text x='{x + lw + 7}' y='{y + 14}' fill='#ffffff' font-size='11' font-weight='600' {FONT}>{value}</text>",
            lw + vw)


def main():
    funcs = read_functions()
    replaced = read_replaced(funcs)
    edges, stubs = read_code(funcs)
    replaced |= stubs
    lib = {f: library_of(f) for f in funcs}
    roots = {f for f in funcs if lib[f] is None} | read_data_refs(funcs)
    used_before = reach(roots, edges, set())
    used_now = reach(roots, edges, replaced)

    libs = {}
    for f in sorted(funcs):
        if lib[f]:
            if f not in used_before:
                kind = "unused"
            elif f in replaced:
                kind = "ours"
            elif f not in used_now:
                kind = "dead"
            else:
                kind = "compiled"
            libs.setdefault(lib[f], []).append(kind)
    order = {k: i for i, k in enumerate(["ours", "dead", "compiled", "unused"])}
    for v in libs.values():
        v.sort(key=order.get)
    count = {k: sum(v.count(k) for v in libs.values()) for k in order}
    in_use = count["ours"] + count["dead"] + count["compiled"]
    rewritten = count["ours"] + count["dead"]
    print(f"{in_use} library functions in use: {count['ours']} ours, {count['dead']} behind ours, "
          f"{count['compiled']} compiled; {count['unused']} never called")

    lib_cols, left, top = 72, 20, 104
    boxes, rows = layout_libraries(libs, lib_cols)
    lib_w, panel_h = lib_cols * CELL, rows * CELL
    hw_x, hw_w = left + lib_w + 24, 340
    width, height = hw_x + hw_w + 20, top + panel_h + 76
    svg = [f"<svg xmlns='http://www.w3.org/2000/svg' width='{width}' height='{height}' viewBox='0 0 {width} {height}'>",
           f"<rect width='{width}' height='{height}' rx='8' fill='#0d1117'/>"]

    x = left
    for label, value, color in [("libraries rewritten", f"{round(100 * rewritten / in_use)}%", COLORS["ours"]),
                                ("compiled ahead of time", f"{round(100 * count['compiled'] / in_use)}%", COLORS["compiled"]),
                                ("interpreted", "stage overlays", COLORS["unused"])]:
        part, w = badge(x, 16, label, value, color)
        svg.append(part)
        x += w + 10

    def heading(x, title, sub):
        svg.append(f"<text x='{x}' y='{top - 30}' fill='#e6edf3' font-size='13' font-weight='600' {FONT}>{title}</text>"
                   f"<text x='{x}' y='{top - 15}' fill='#8b949e' font-size='10' {FONT}>{sub}</text>")

    heading(left, f"PS2 libraries: {rewritten} of the {in_use} functions in use are replaced",
            f"one square = one function; {count['unused']} more are on the disc but never called")
    for name, (bx, by, bw, bh) in boxes.items():
        px, py, kinds = left + bx * CELL, top + by * CELL, libs[name]
        used = len(kinds) - kinds.count("unused")
        svg.append(f"<text x='{px}' y='{py + 11}' fill='#e6edf3' font-size='10' font-weight='600' {FONT}>{name}</text>")
        if used and bw >= len(name) * 0.65 + 4:
            pct = round(100 * (kinds.count("ours") + kinds.count("dead")) / used)
            svg.append(f"<text x='{px + bw * CELL - 1}' y='{py + 11}' fill='#8b949e' font-size='9' text-anchor='end' "
                       f"{FONT}>{pct}%</text>")
        for i, kind in enumerate(kinds):
            cx, cy = px + (i % bw) * CELL, py + 2 * CELL + (i // bw) * CELL
            svg.append(f"<rect x='{cx}' y='{cy}' width='7' height='7' fill='{COLORS[kind]}'/>")

    parts = [p for p in HARDWARE]
    working = sum(1 for p in parts if p[3] != "problems")
    heading(hw_x, f"PS2 hardware: {working} of {len(parts)} parts work without known problems",
            "sizes are only for reading, not a measure")
    groups = {}
    for g, name, weight, status in parts:
        groups.setdefault(g, []).append((weight, (name, status)))
    for g, (gx, gy, gw, gh) in squarify([(sum(w for w, _ in v), g) for g, v in groups.items()],
                                        hw_x, top, hw_w, panel_h).items():
        svg.append(f"<text x='{gx + 2:.1f}' y='{gy + 11:.1f}' fill='#e6edf3' font-size='10' font-weight='600' "
                   f"{FONT}>{g}</text>")
        for (name, status), (x, y, w, h) in squarify(groups[g], gx, gy + 16, gw - 3, gh - 19).items():
            svg.append(f"<rect x='{x + 1.5:.1f}' y='{y + 1.5:.1f}' width='{w - 3:.1f}' height='{h - 3:.1f}' "
                       f"fill='{COLORS[status]}'/><text x='{x + w / 2:.1f}' y='{y + h / 2 + 4:.1f}' fill='#ffffff' "
                       f"font-size='11' font-weight='600' text-anchor='middle' {FONT}>{name}</text>")

    y = top + panel_h + 22
    x = left
    for kind, text in LEGEND:
        svg.append(f"<rect x='{x}' y='{y - 9}' width='10' height='10' fill='{COLORS[kind]}'/>"
                   f"<text x='{x + 15}' y='{y}' fill='#c9d1d9' font-size='10' {FONT}>{text}</text>")
        x += 15 + int(len(text) * 5.2) + 22
    notes = ["The main executable is compiled ahead of time to x64 (Windows) and arm64 (Android). Stage code loaded from "
             "the disc (overlay modules), and functions a modded disc changes, run in an interpreter.",
             "Percentages count functions in use only. From tools/status_map.py on SLUS_215.03; borders between "
             "libraries are our reading, the game has no symbols."]
    for i, note in enumerate(notes):
        svg.append(f"<text x='{left}' y='{y + 22 + i * 14}' fill='#8b949e' font-size='10' {FONT}>{note}</text>")
    svg.append("</svg>")
    open("docs/status.svg", "w", encoding="utf-8", newline="\n").write("\n".join(svg) + "\n")


if __name__ == "__main__":
    main()
