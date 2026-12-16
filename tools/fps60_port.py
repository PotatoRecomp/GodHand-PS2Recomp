"""Port God Hand: Rearmed's 60 FPS patches (GPL-3, https://github.com/Chizuui/God-Hand-Rearmed) to this recomp.

Rearmed recompiles the same SLUS_215.03 (SHA-256 1742F95B...), so its patch addresses hold here. This reads its
recomp/kamite.toml + recomp/fps60_reference.toml (flag "fps60") and src/kamite/frame_patches.cpp, and writes:

  src/fps60/body.inc   the handlers whose code needs nothing outside frame_patches.cpp's own helpers and the
                       frame-rate module (the step hold, the cloth and the natives stay out: see SKIP)
  src/fps60/hooks.inc  one EE_MID_HOOK per hook name used, gated on the 60 FPS mode
  config/fps60.toml    the [[hook]] entries (replace = true where Rearmed replaces the instruction) and the
                       conditional instruction patches (alt = the 60 FPS word)
  src/fps60/modules.inc the same for the SNR2 room / McPort modules (recomp/modules/*.toml), by offset in the module:
                       Rearmed links each one at a fixed base (build/snr2/out), the game loads them where it likes

    python tools/fps60_port.py E:/Project/God-Hand-Rearmed
"""
import collections
import json
import pathlib
import re
import struct
import sys
import tomllib

ROOT = pathlib.Path(__file__).resolve().parent.parent
# Handlers that touch these are left for a later batch.
SKIP = re.compile(r'game::rate::hold|game::rate::halved|cloth|callGuest|savestate|ps2x::|guest::|pcsampler|hud::'
                  r'|npc_|debug_tools|test_mode|counterfinder|options_screen|bone_tweaks|sprint_traversal'
                  r'|hitbox_overlay|profile|eeScheduler|lookupFunction')
IDENT = re.compile(r'\b[A-Za-z_]\w*\b')
HEX = re.compile(r'\b0x([0-9A-Fa-f]+)u?\b')
MODULE_SPACE = range(0x790000, 0x800000)  # where Rearmed links the modules: a handler that names an address there is tied to it
# Called from src/fps60/fps60.cpp at the start of each game frame, not through a hook.
ROOTS = ('seqFrameStart', 'rateChange')


def items_of(src):
    """frame_patches.cpp's anonymous namespace, split into its top-level declarations (comments kept)."""
    start = next(i for i, l in enumerate(src) if l.strip() == 'namespace' and i > 70) + 2
    end = next(i for i, l in enumerate(src) if 'void installFramePatches' in l) - 2
    items, pending, i = [], [], start
    while i < end:
        line = src[i]
        if not line.strip():
            pending, i = [], i + 1
            continue
        if line.startswith('        //'):
            pending.append(line)
            i += 1
            continue
        body, depth = [line], line.count('{') - line.count('}')
        while not (depth == 0 and body[-1].rstrip().endswith((';', '}'))):
            i += 1
            body.append(src[i])
            depth += src[i].count('{') - src[i].count('}')
        i += 1
        decl = re.sub(r'template\s*<[^>]*>', '', ' '.join(body[:3]))
        names = set(re.findall(r'\b(?:struct|enum class|enum)\s+([A-Za-z_]\w*)', decl))
        m = re.search(r'([A-Za-z_]\w*)\s*(?:\(|\[|=|\{|;)', decl)
        if m:
            names.add(m.group(1))
        text = '\n'.join(pending + body)
        items.append((names, text, re.sub(r'//[^\n]*', '', text)))
        pending = []
    return items


def port_text(text):
    text = re.sub(r'ctx->f\[([^\]]+)\]', r'FPR(ctx, \1)', text)
    text = re.sub(r'ctx->(hi|lo)\b', r'ctx->\1.u64[0]', text)  # ours are 128-bit
    return re.sub(r'ctx->vu0_vf\[([^\]]+)\]', r'VF(ctx, \1)', text)


def main(rearmed):
    rearmed = pathlib.Path(rearmed)
    src = (rearmed / 'src/kamite/frame_patches.cpp').read_text(encoding='utf-8').split('\n')
    items = items_of(src)
    defs = collections.defaultdict(list)
    for idx, (names, _, _) in enumerate(items):
        for n in names:
            defs[n].append(idx)
    deps = [{j for t in set(IDENT.findall(code)) for j in defs.get(t, []) if j != idx}
            for idx, (_, _, code) in enumerate(items)]

    def closure(i, seen):
        if i not in seen:
            seen.add(i)
            for j in deps[i]:
                closure(j, seen)

    reg = {m.group(1): m.group(2).strip()
           for m in re.finditer(r'ps2xRegisterHostHook\("([a-z0-9_]+)",\s*&?([^;]*?)\);', '\n'.join(src))}
    hooks, conds = [], []
    for name in ('kamite.toml', 'fps60_reference.toml'):
        patches = tomllib.loads((rearmed / 'recomp' / name).read_text(encoding='utf-8'))['patches']
        hooks += [h for h in patches.get('hooks', []) if h['flag'] == 'fps60']
        conds += [c for c in patches.get('conditional', []) if c['flag'] == 'fps60']

    modules = []  # (name, end, base, rel, linked, hooks, conds)
    for t in sorted((rearmed / 'recomp/modules').glob('*.toml')):
        patches = tomllib.loads(t.read_text(encoding='utf-8')).get('patches', {})
        mh = [h for h in patches.get('hooks', []) if h['flag'] == 'fps60']
        mc = [c for c in patches.get('conditional', []) if c['flag'] == 'fps60']
        if not (mh or mc):
            continue
        out = rearmed / 'build/snr2/out' / t.stem
        base = int(json.loads((out / f'{t.stem}_link.json').read_text(encoding='utf-8'))['base'], 16)
        linked = (out / f'{t.stem}_linked.bin').read_bytes()
        end = struct.unpack_from('<I', linked, 4)[0]
        modules.append((t.stem, end - base if end >= base else end, base,
                        (rearmed / 'build/snr2/rel' / f'{t.stem}.rel').read_bytes(), linked, mh, mc))

    ported, used, skipped, reads_pc = {}, set(), collections.Counter(), {}
    for h in hooks + [h for m in modules for h in m[5]]:
        name = h['hook']
        if name in ported or name not in reg:
            skipped[name] += name not in reg
            continue
        base = re.match(r'[A-Za-z_]\w*', reg[name]).group(0)
        seen = set()
        for j in defs.get(base, []):
            closure(j, seen)
        if not seen or any(SKIP.search(items[j][2]) or any(int(x, 16) in MODULE_SPACE for x in HEX.findall(items[j][2]))
                           for j in seen):
            continue
        ported[name] = reg[name]
        reads_pc[name] = any('ctx->pc' in items[j][2] for j in seen)
        used |= seen

    for base in ROOTS:
        for j in defs[base]:
            closure(j, used)

    entries, at, variants = [], {}, set()
    for h in hooks:
        if h['hook'] not in ported:
            skipped[h['hook']] += 1
            continue
        a = int(h['address'], 16)
        replace = bool(h.get('replace'))
        # Our generated code does not keep c.pc: a handler that finds its site by it gets one hook per site.
        fn = h['hook'] + (f'_at_0x{a:08X}' if reads_pc[h['hook']] else '') + ('_r' if replace else '')
        variants.add((h['hook'], replace, a if reads_pc[h['hook']] else None))
        at[a] = fn
        entries.append(f'[[hook]]\naddress = 0x{a:08X}\nname = "{fn}"' + ('\nreplace = true' if h.get('replace') else ''))
    for c in conds:
        a = int(c['address'], 16)
        if a in at:
            print(f'conditional at {a:08X} collides with hook {at[a]}, left out')
            continue
        at[a] = 'gh_fps60_alt'
        entries.append(f'[[hook]]\naddress = 0x{a:08X}\nname = "gh_fps60_alt"\nalt = {c["value"]}')

    rows, mod_sites, mod_total = [], 0, 0
    word = lambda b, o: struct.unpack_from('<I', b, o)[0]
    for name, end, base, rel, linked, mh, mc in modules:
        taken = set()
        for h in mh + mc:
            mod_total += 1
            o = int(h['address'], 16) - base
            fixed = word(rel, o) == word(linked, o)  # not relocated: the same word wherever the game loads it
            if 'hook' in h:
                if h['hook'] not in ported or reads_pc[h['hook']]:
                    skipped[h['hook']] += 1
                    continue
                replace = bool(h.get('replace'))
                variants.add((h['hook'], replace, None))
                fn = f'&{h["hook"]}' + ('_r' if replace else '')
                hook, alt = (('nullptr', fn) if replace else (fn, 'nullptr')), 0
            elif not fixed or o in taken:
                print(f'{name} +{o:05X}: conditional left out ({"relocated" if not fixed else "a hook is there"})')
                continue
            else:
                hook, alt = ('nullptr', 'nullptr'), int(str(h['value']), 0)
            taken.add(o)
            mod_sites += 1
            rows.append(f'{{"{name}", 0x{end:X}, 0x{o:05X}, 0x{word(linked, o) if fixed else 0:08X}, 0x{alt:08X}, {hook[0]}, {hook[1]}}},')

    head = '// Generated by tools/fps60_port.py from God Hand: Rearmed (GPL-3). Do not edit.\n'
    body = '\n\n'.join(port_text(items[j][1]) for j in sorted(used))
    for inc in re.findall(r'#include "kamite/([\w.]+)"', body):  # tables the handlers include
        (ROOT / 'src/fps60' / inc).write_text(head + (rearmed / 'src/kamite' / inc).read_text(encoding='utf-8'), encoding='utf-8')
    body = body.replace('#include "kamite/', '#include "')
    (ROOT / 'src/fps60/body.inc').write_text(head + body + '\n', encoding='utf-8')
    regs = [f'FPS60_HOOK{"_R" if r else ""}({n}, {ported[n]})' if a is None else
            f'FPS60_HOOK_AT{"_R" if r else ""}({n}, 0x{a:08X}, {ported[n]})'
            for n, r, a in sorted(variants, key=lambda v: (v[0], v[1], v[2] or 0))]
    (ROOT / 'src/fps60/hooks.inc').write_text(head + '\n'.join(regs) + '\n', encoding='utf-8')
    (ROOT / 'src/fps60/modules.inc').write_text(
        head + '// module, its size, offset, its word there (0: relocated, not checked), 60 FPS word, hook, replacing hook\n' +
        '\n'.join(rows) + '\n', encoding='utf-8')
    (ROOT / 'config/fps60.toml').write_text(
        '# Generated by tools/fps60_port.py from God Hand: Rearmed (GPL-3). Do not edit.\n\n' + '\n\n'.join(entries) + '\n',
        encoding='utf-8')
    total = len(hooks)
    print(f'{len(ported)} hook names, {total - sum(skipped.values())} of {total} hook sites, {len(conds)} patches')
    print(f'modules: {mod_sites} of {mod_total} sites in {len(modules)} modules')
    print('left for later:', ', '.join(f'{n} ({c})' for n, c in skipped.most_common(12)))


if __name__ == '__main__':
    main(sys.argv[1])
