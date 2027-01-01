"""bofdq_vu1_gen.py <SLUS_204.99> <out.cpp>: Breath of Fire: Dragon Quarter's VU1 microprograms as native C++.

(From Onimusha_Recomp's tools/oni_vu1_gen.py: the same translation, with BoF's images, entries and the VU1 lower
instructions Onimusha's programs never use.)

The game draws its 3D with VU1. Its microprograms are in the resident program's .vutext (0x26e700): DMA packets whose
VIF codes upload a program with MPG (Micro_program00, Vu1mp_obj00..0d, Vu1_scr00 in three MPGs at micro addresses 0,
256 and 512, Vu1mp_mvscr00, the effects' MP_efc00..05, ...), then start it with MSCAL and feed it vertices with UNPACK
and MSCNT. Each program builds GIF packets in VU1's data memory and sends them with XGKICK.

Natively each image becomes a function bofdq_vu1_<name>(ctx, io, pc) run on a VU1 state (an R5900Context holding VU1's
registers: BozoEngine's VU operations take one) from pc to the pair after the next E bit; it returns where an MSCNT
continues. Its entries are micro address 0, every pair after an E bit, and every label the ELF names inside the image
(`_$Start`, `_$Main_loop`, ...: where an MSCAL may start it). XGKICK calls io.kick with the packet's address
(runtime/bofdq_vu1.cpp turns the packet into draws). A program is recognised at run time by the hash of its words.

The pair model is tools/bofdq_vu0_pairs.py's: in a pair the lower instruction reads its operands before the upper
writes, Q lands 7 cycles after DIV (13 after RSQRT), FMAND sees the MAC flags 4 pairs back, a branch's next pair is its
delay slot. VU1's lower instructions are added here: LQ / LQI / LQD / SQ / SQI / SQD / ILW / ILWR / ISW / ISWR on its
16 KB data memory, MTIR, XTOP / XITOP, XGKICK, the clip flag tests, and the EFU (ESADD ... EEXP) writing P with its
latency, read by MFP and waited for by WAITP. Anything else is refused, so a different image cannot be translated
silently.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bofdq_vu0_pairs as vu0  # noqa: E402

CODE = (0x26e700, 0x27c000)  # .vutext: the VU1 packets and their microprograms
MAIN_SECTION = 4

# The EFU: sub-op -> (name, latency in cycles, C++ expression of P's new bits from the source register).
EFU = {
    0x70: ("ESADD", 11, "efuSadd({s})"), 0x71: ("ERSADD", 18, "efuRsadd({s})"),
    0x72: ("ELENG", 18, "efuLeng({s})"), 0x73: ("ERLENG", 24, "efuRleng({s})"),
    0x74: ("EATANxy", 54, "efuAtanXy({s})"), 0x75: ("EATANxz", 54, "efuAtanXz({s})"),
    0x76: ("ESUM", 12, "efuSum({s})"),
    0x78: ("ESQRT", 12, "efuSqrt({f})"), 0x79: ("ERSQRT", 18, "efuRsqrt({f})"), 0x7A: ("ERCPR", 12, "efuRcpr({f})"),
    0x7C: ("ESIN", 29, "efuSin({f})"), 0x7D: ("EATAN", 54, "efuAtan({f})"), 0x7E: ("EEXP", 44, "efuExp({f})"),
}


def elf(path):
    d = open(path, "rb").read()
    shoff, shnum, si = struct.unpack_from("<I", d, 0x20)[0], *struct.unpack_from("<HH", d, 0x30)
    sections = [struct.unpack_from("<10I", d, shoff + 40 * i) for i in range(shnum)]
    main = sections[MAIN_SECTION]
    word = lambda a: struct.unpack_from("<I", d, main[4] + a - main[3])[0]
    symtab = next(s for s in sections if s[1] == 2)
    strtab = sections[symtab[6]]
    labels = []
    for off in range(symtab[4], symtab[4] + symtab[5], 16):
        name, value, _size, _info, _other, shndx = struct.unpack_from("<IIIBBH", d, off)
        if shndx == MAIN_SECTION and CODE[0] <= value < CODE[1]:
            labels.append((value, d[strtab[4] + name:d.index(b"\0", strtab[4] + name)].decode("latin-1")))
    return word, sorted(labels)


def images(word, labels):
    """The MPG uploads in .vutext, consecutive ones (one to the micro address where the last ended) as one image:
    [(name, {pair index: (lower, upper)}, {micro byte address: label})]."""
    found, a = [], CODE[0]
    while a < CODE[1]:
        code = word(a)
        if (code >> 24) & 0x7F == 0x4A and (a + 4) % 8 == 0:
            num, addr = (code >> 16) & 0xFF or 256, code & 0xFFFF
            # (Vu1_scr00's three MPGs, 0, 256 and 512, with a VIF NOP between them)
            joined = found and addr and found[-1]["end"] == addr and found[-1]["next"] <= a <= found[-1]["next"] + 12                 and all(word(g) == 0 for g in range(found[-1]["next"], a, 4))
            if joined:
                img = found[-1]
            else:
                img = {"at": a, "mem": {}, "entries": {}, "end": 0}
                found.append(img)
            data = a + 4
            for k in range(num):
                img["mem"][addr + k] = (word(data + 8 * k), word(data + 8 * k + 4))
            for value, name in labels:
                if data <= value < data + 8 * num and (value - data) % 8 == 0 and name.startswith("_$"):
                    img["entries"][(addr + (value - data) // 8) * 8] = name
            img["end"] = addr + num
            a = data + 8 * num
            img["next"] = a
            continue
        a += 4
    named = []
    for img in found:
        owner = max((v, n) for v, n in labels if v <= img["at"] and not n.startswith("_$") and not n.startswith("."))[1]
        named.append((re.sub(r"\W", "_", owner), img["mem"], img["entries"]))
    return named


def program_hash(mem):
    """FNV-1a 64 over the program's words (lower, upper per pair, from micro address 0 up to its last pair)."""
    h = 0xCBF29CE484222325
    for k in range(max(mem) + 1):
        for w in mem.get(k, (0, 0)):
            for b in struct.pack("<I", w):
                h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def lower_vu1(p):
    """VU1's lower instructions besides the VU0 translator's; False when it is not one of them."""
    w = p.lo
    if p.up >> 31 & 1:
        return False
    op = (w >> 25) & 0x7F
    it, is_, imm11 = (w >> 16) & 31, (w >> 11) & 31, w & 0x7FF
    simm11 = imm11 - 0x800 if imm11 & 0x400 else imm11
    dest = vu0.dest_of(w)
    if op == 0x00:  # LQ.dest ft, imm(is)
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; vu1Lq(io, l, vi[{is_}] + {simm11}, {dest});")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        return True
    if op == 0x01:  # SQ.dest fs, imm(it)
        p.lbody.append(f"vu1Sq(io, vf[{is_}], vi[{it}] + {simm11}, {dest});")
        return True
    if op == 0x04:  # ILW.dest it, imm(is): the field's low 16 bits
        if it:
            p.lbody.append(f"const uint32_t iNext = vu1Ilw(io, vi[{is_}] + {simm11}, {dest});")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if op == 0x05:  # ISW.dest it, imm(is)
        p.lbody.append(f"vu1Isw(io, vi[{it}], vi[{is_}] + {simm11}, {dest});")
        return True
    if op == 0x10:  # FCEQ: vi1 = 1 when the clip flags equal the 24-bit value
        p.lbody.append(f"const uint32_t iNext = ((ctx->vu0_clip_flags & 0xFFFFFFu) == 0x{w & 0xFFFFFF:06x}u) ? 1u : 0u;")
        p.commit.insert(0, "vi[1] = iNext;")
        return True
    if op == 0x13:  # FCOR: vi1 = 1 when the clip flags or'ed with the value are all set
        p.lbody.append(f"const uint32_t iNext = (((ctx->vu0_clip_flags | 0x{w & 0xFFFFFF:06x}u) & 0xFFFFFFu) == 0xFFFFFFu) ? 1u : 0u;")
        p.commit.insert(0, "vi[1] = iNext;")
        return True
    if op == 0x11:  # FCSET: the clip flags set to the value
        p.commit.append(f"ctx->vu0_clip_flags = 0x{w & 0xFFFFFF:06x}u;")
        return True
    if op == 0x1C:  # FCGET it: the last two clip judgements (12 bits)
        if it:
            p.lbody.append("const uint32_t iNext = ctx->vu0_clip_flags & 0xFFFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if op in (0x2C, 0x2D, 0x2E, 0x2F):  # IBLTZ, IBGTZ, IBLEZ, IBGEZ: vi[is] as a signed 16-bit value
        rel = {0x2C: "<", 0x2D: ">", 0x2E: "<=", 0x2F: ">="}[op]
        p.branch = (f"static_cast<int16_t>(vi[{is_}]) {rel} 0", p.pc + 8 + simm11 * 8)
        return True
    if op in (0x24, 0x25):  # JR is / JALR it, is: to vi[is] (in pairs); JALR's return address past the delay slot
        if op == 0x25 and it:
            p.lbody.append(f"const uint32_t iNext = 0x{(p.pc + 16) // 8:x}u;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        p.lbody.append(f"const uint32_t jumpTo = (vi[{is_}] * 8u) & 0x3FFFu;")
        p.branch = ("true", "jumpTo")
        p.returns = op == 0x25
        return True
    if op == 0x21:  # BAL it, target: the return address (in pairs) past the delay slot
        if it:
            p.lbody.append(f"const uint32_t iNext = 0x{(p.pc + 16) // 8:x}u;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        p.branch = ("true", p.pc + 8 + simm11 * 8)
        p.returns = True
        return True
    if op != 0x40 or (w & 0x3F) < 0x3C:
        return False
    sp = ((w >> 4) & 0x7C) | (w & 3)
    fsf = (w >> 21) & 3
    if sp == 0x34:  # LQI.dest ft, (is++)
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; vu1Lq(io, l, vi[{is_}], {dest});")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        if is_:
            p.lbody.append(f"const uint32_t incNext = (vi[{is_}] + 1u) & 0xFFFFu;")
            p.commit.insert(0, f"vi[{is_}] = incNext;")
        return True
    if sp == 0x35:  # SQI.dest fs, (it++)
        p.lbody.append(f"vu1Sq(io, vf[{is_}], vi[{it}], {dest});")
        if it:
            p.lbody.append(f"const uint32_t incNext = (vi[{it}] + 1u) & 0xFFFFu;")
            p.commit.insert(0, f"vi[{it}] = incNext;")
        return True
    if sp == 0x36:  # LQD.dest ft, (--is)
        p.lbody.append(f"const uint32_t decNext = (vi[{is_}] - 1u) & 0xFFFFu;")
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; vu1Lq(io, l, decNext, {dest});")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        if is_:
            p.commit.insert(0, f"vi[{is_}] = decNext;")
        return True
    if sp == 0x37:  # SQD.dest fs, (--it)
        p.lbody.append(f"const uint32_t decNext = (vi[{it}] - 1u) & 0xFFFFu;")
        p.lbody.append(f"vu1Sq(io, vf[{is_}], decNext, {dest});")
        if it:
            p.commit.insert(0, f"vi[{it}] = decNext;")
        return True
    if sp == 0x3C:  # MTIR it, fs.fsf: the field's low 16 bits
        if it:
            p.lbody.append(f"const uint32_t iNext = vf[{is_}].u[{fsf}] & 0xFFFFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x3E:  # ILWR.dest it, (is)
        if it:
            p.lbody.append(f"const uint32_t iNext = vu1Ilw(io, vi[{is_}], {dest});")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x3F:  # ISWR.dest it, (is)
        p.lbody.append(f"vu1Isw(io, vi[{it}], vi[{is_}], {dest});")
        return True
    if sp == 0x64:  # MFP.dest ft, P
        p.reads_p = True
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; for (int k = 0; k < 4; ++k) if (fieldOn({dest}, k)) l.u[k] = pBits;")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        return True
    if sp == 0x68:  # XTOP it
        if it:
            p.lbody.append("const uint32_t iNext = io.top & 0x3FFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x69:  # XITOP it
        if it:
            p.lbody.append("const uint32_t iNext = io.itop & 0x3FFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x6C:  # XGKICK is: the GIF packet at that address (sent now: the program has written it)
        p.lbody.append(f"io.kick(io, vi[{is_}] & 0x3FFu);")
        return True
    if sp == 0x7B:  # WAITP
        p.waitp = True
        return True
    if sp in EFU:
        _name, latency, expr = EFU[sp]
        p.lbody.append(f"const uint32_t pNext = {expr.format(s=f'vf[{is_}]', f=f'vf[{is_}].u[{fsf}]')};")
        p.p_issue = latency
        return True
    return False


def translate(mem, entries):
    """Every pair reachable from the entries (byte addresses)."""
    pairs, todo = {}, list(entries)
    finals = {idx * 8 + 8 for idx, (lo, up) in mem.items() if up >> 30 & 1}
    while todo:
        pc = todo.pop()
        stop_at = None  # an unconditional branch's delay slot: the last pair of this run
        while pc not in pairs:
            idx = pc // 8
            if idx not in mem:
                if idx > max(mem):
                    break  # the padding after a program's last E bit runs off its end (Vu1mp_drawtris): a fault there
                raise ValueError(f"pc 0x{pc:x} outside the image")
            lo, up = mem[idx]
            p = vu0.Pair(pc, lo, up)
            vu0.upper_insn(p)
            if not lower_vu1(p):
                vu0.lower_insn(p)
            if p.uwrites & p.lwrites:
                raise ValueError(f"pair 0x{pc:x}: upper and lower write the same register")
            pairs[pc] = p
            if p.branch:
                if isinstance(p.branch[1], int):
                    todo.append(p.branch[1])
                if getattr(p, "returns", False):
                    todo.append(pc + 16)  # where the subroutine returns (JR)
                if p.branch[0] == "true":
                    stop_at = pc + 8
                else:
                    todo.append(pc + 16)
            if p.end:
                todo.append(pc + 8)
                break
            if pc in finals or pc == stop_at:
                break
            pc += 8
    return pairs


def flag_writers(pairs, entries):
    """The MAC flags are read only by FMAND / FMEQ, as they were after the pair 4 cycles back (a pair a cycle). Walking
    back from the reads over every way there: the pairs whose flags may be the ones read (they need the exact,
    flag-setting arithmetic; the rest take the fast path), and the pairs 4 back (the only ones to note the flags).
    A way that gets to the program's start without such a pair sees another program's flags: refused (none does)."""
    sets = re.compile(r"\b(add|sub|mul|madd|msub|opmula|opmsub)\(ctx, ")
    before = {pc: set() for pc in pairs}
    returns = {pc + 16 for pc, p in pairs.items() if getattr(p, "returns", False)}  # (where a JR goes: vi1, set by BAL)
    for pc, p in pairs.items():
        if pc - 8 in pairs and pairs[pc - 8].end:
            continue  # the program's last pair
        turn = pairs[pc - 8].branch if pc - 8 in pairs else None  # this pair is its delay slot
        after = set() if turn and turn[0] == "true" else {pc + 8}
        if turn:
            after |= returns if isinstance(turn[1], str) else {turn[1]}
        for to in after & set(pairs):
            before[to].add(pc)
    exact, seen = set(), set()
    for read in (pc for pc, p in pairs.items() if p.reads_mac):
        at = {read}
        for _ in range(4):
            if at & set(entries):
                raise ValueError(f"pair 0x{read:x} reads the MAC flags of before the program's start")
            at = set().union(*(before[pc] for pc in at))
        seen |= at
        todo, done = list(at), set()
        while todo:
            pc = todo.pop()
            if pc in done:
                continue
            done.add(pc)
            if any(sets.search(b) for b in pairs[pc].ubody):
                exact.add(pc)
            elif pc in entries:
                raise ValueError(f"pair 0x{read:x} reads the MAC flags of before the program's start")
            else:
                todo += before[pc]
    return exact, seen


def in_locals(body):
    """The program's statements with VU1's registers in locals (bofdq_vu1.h, Reg): (lines, those that read them from the
    context, those that write them back)."""
    text = "\n".join(body)
    text = re.sub(r"for \(int k = 0; k < 4; \+\+k\) if \(fieldOn\((\d+), k\)\) l\.u\[k\] = (.*);", r"fastStore(l, fastBroadcast(\2).m, \1);", text)
    written = {(k, int(n)) for k, n in re.findall(r"\b(vf|vi)\[(\d+)\] = ", text)}
    used = {(k, int(n)) for k, n in re.findall(r"\b(vf|vi)\[(\d+)\]", text)}
    text = re.sub(r"\bvf\[(\d+)\]\.u\[(\d)\]", r"field(v\1, \2)", text)
    text = re.sub(r"\bvf\[(\d+)\]", r"v\1", text)
    text = re.sub(r"\bvi\[(\d+)\]", r"i\1", text)
    text = re.sub(r"\b(vu1(?:Lq|Sq|Ilw|Isw))\(io, ", r"\1(mem, ", text)
    text = re.sub(r"\bVec ([ula])\b", r"Reg \1", text)
    text = text.replace("ctx->vu0_i_bits", "iBits").replace("ctx->vu0_clip_flags", "clipFlags")
    left = re.search(r"\bv[fi]\[|\.u\[|\bVec\b", text)
    if left:
        raise ValueError(f"a register not in a local: {text[left.start() - 40:left.end() + 40]!r}")
    start = ["        uint8_t *const mem = io.mem;", "        Reg acc = reg(ctx->vu0_acc);",
             "        uint32_t iBits = ctx->vu0_i_bits, clipFlags = ctx->vu0_clip_flags;"]
    for kind, n in sorted(used):
        if kind == "vf":
            start.append(f"        Reg v{n} = reg(ctx->vu0_vf[{n}]);" if n else
                         "        const Reg v0{_mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f)};")
        else:
            start.append(f"        uint32_t i{n} = ctx->vi[{n}];" if n else "        constexpr uint32_t i0 = 0;")
    end = ["        store(ctx->vu0_acc, acc);", "        ctx->vu0_i_bits = iBits;", "        ctx->vu0_clip_flags = clipFlags;"]
    end += [f"        store(ctx->vu0_vf[{n}], v{n});" if kind == "vf" else f"        ctx->vi[{n}] = i{n};" for kind, n in sorted(written)]
    return text.split("\n"), start, end


def emit_program(name, mem, labels, lines):
    """One program as straight-line C++: a label per pair, jumps only at branches (after their delay slot), Q's and P's
    latencies checked where they are read. Programs that never read the MAC flags use the flag-free arithmetic
    (bofdq_vu1.h, fast_*)."""
    size = (max(mem) + 1) * 8
    entries = sorted({0} | {idx * 8 + 16 for idx, (lo, up) in mem.items() if up >> 30 & 1 and idx * 8 + 16 < size}
                     | {pc for pc in labels if pc < size})
    pairs = translate(mem, entries)
    uses_mac = any(p.reads_mac for p in pairs.values())
    uses_p = any(getattr(p, "reads_p", False) or getattr(p, "p_issue", None) or getattr(p, "waitp", False)
                 for p in pairs.values())
    dynamic = any(p.branch and isinstance(p.branch[1], str) for p in pairs.values())
    finals = {pc + 8 for pc, p in pairs.items() if p.end}
    fast = re.compile(r"\b(add|sub|mul|madd|msub)\(ctx, ")
    exact, seen = flag_writers(pairs, entries) if uses_mac else (set(), set())
    # (bofdq_vu1.h's fast_itof / fast_ftoi, and the broadcast operand as a host vector)
    convert = re.compile(r"\b(itof|ftoi)\(")
    operand = re.compile(r"\b(bc|broadcast)\(")
    # The same results (and flags) four fields at once, anywhere: MAX, MINI, MOVE, DIV, CLIP, OPMULA, OPMSUB.
    same = re.compile(r"\b(max|mini|move|div|opmula|opmsub)\((?=[ul], |ctx, )")
    clip = re.compile(r"uint32_t clipNext; \{ const uint32_t w = (vf\[\d+\]\.u\[3\]) .*?const uint32_t v = (vf\[\d+\])\.u\[k\];.*\}$")

    def vectors(b, whole):
        """A pair's statement with bofdq_vu1.h's operations on host vectors; whole: nothing reads its flags."""
        found = clip.match(b)
        if found:
            return f"const uint32_t clipNext = ((ctx->vu0_clip_flags << 6) | fastClip({found[2]}, {found[1]})) & 0xFFFFFFu;"
        if same.search(b):
            b = same.sub(lambda m: f"fast_{m.group(1)}(", b)
            if whole:  # (OPMULA / OPMSUB without the flags)
                b = re.sub(r"\bfast_(opmula|opmsub)\(ctx, ", r"fast_\1(", b)
        elif whole:
            b = fast.sub(lambda m: f"fast_{m.group(1)}(", b)
        b = convert.sub(lambda m: f"fast_{m.group(1)}(", b)
        return operand.sub(lambda m: "fastBc(" if m.group(1) == "bc" else "fastBroadcast(", b)
    lines += [f"    uint32_t bofdq_vu1_{name}(R5900Context *ctx, Vu1Io &io, uint32_t pc)", "    {"]
    program, lines = lines, []  # (the registers' locals go before what follows)
    lines += ["        uint32_t q = ctx->vu0_q_bits, qPending = 0, qReadyAt = 0;", "        bool qWaiting = false;",
              "        uint32_t cycle = 0, branchTo = 0, next = 0;", "        bool branchSet = false;"]
    if uses_p:
        lines += ["        uint32_t pBits = ctx->vu0_p_bits, pPending = 0, pReadyAt = 0;", "        bool pWaiting = false;"]
    if uses_mac:
        lines += ["        uint32_t macPipe[4] = {ctx->vu0_mac, ctx->vu0_mac, ctx->vu0_mac, ctx->vu0_mac};"]
    lines += ["        switch (pc)", "        {"]
    for e in entries:
        if e in pairs:
            lines.append(f"        case 0x{e:x}u: goto L_{e:x};")
    lines += ["        default: io.fault = pc; return pc;", "        }"]
    if dynamic:
        lines += ["    dispatch:", "        switch (branchTo)", "        {"]
        for pc in sorted(pairs):
            lines.append(f"        case 0x{pc:x}u: goto L_{pc:x};")
        lines += ["        default: io.fault = branchTo; next = branchTo; goto finish;", "        }"]
    commit_in_upper = lambda c: c.startswith("acc") or "= u;" in c or c.startswith("ctx->vu0_clip_flags")
    order = sorted(pairs)
    for k, pc in enumerate(order):
        p = pairs[pc]
        lines.append(f"    L_{pc:x}:")
        lines.append("    {")
        if p.waitq:
            lines.append("        if (qWaiting) { q = qPending; qWaiting = false; }")
        elif p.reads_q or p.q_issue:
            lines.append("        if (qWaiting && cycle >= qReadyAt) { q = qPending; qWaiting = false; }")
        if getattr(p, "waitp", False):
            lines.append("        if (pWaiting) { pBits = pPending; pWaiting = false; }")
        elif getattr(p, "reads_p", False) or getattr(p, "p_issue", None):
            lines.append("        if (pWaiting && cycle >= pReadyAt) { pBits = pPending; pWaiting = false; }")
        if p.reads_mac:
            lines.append("        const uint32_t macSeen = macPipe[cycle & 3] & 0xFFFFu;")
        for b in p.lbody:
            lines.append("        " + vectors(b, False))
        if p.ubody:
            lines.append("        {")
            for b in p.ubody:
                lines.append("            " + vectors(b, pc not in exact))
            for c in p.commit:
                if commit_in_upper(c):
                    lines.append("            " + c)
            lines.append("        }")
        for c in p.commit:
            if not commit_in_upper(c):
                lines.append("        " + c)
        if p.q_issue:
            lines.append(f"        qPending = qNext; qWaiting = true; qReadyAt = cycle + {p.q_issue};")
        if getattr(p, "p_issue", None):
            lines.append(f"        pPending = pNext; pWaiting = true; pReadyAt = cycle + {p.p_issue};")
        if pc in seen:
            lines.append("        macPipe[cycle & 3] = ctx->vu0_mac;")
        lines.append("        ++cycle;")
        # This pair is the delay slot of the one before: its branch goes now.
        prev = pairs.get(pc - 8)
        if prev is not None and prev.branch:
            target = prev.branch[1]
            go = "goto dispatch;" if isinstance(target, str) else f"goto L_{target:x};"
            lines.append(f"        if (branchSet) {{ branchSet = false; {go} }}")
        if p.branch:
            cond, target = p.branch
            to = target if isinstance(target, str) else f"0x{target:x}u"
            lines.append(f"        branchSet = {cond}; branchTo = {to};" if cond != "true" else f"        branchSet = true; branchTo = {to};")
        if pc in finals:
            lines.append(f"        next = 0x{pc + 8:x}u; goto finish;")
        elif k + 1 >= len(order) or order[k + 1] != pc + 8:
            if pc + 8 in pairs:
                lines.append(f"        goto L_{pc + 8:x};")
            else:
                lines.append(f"        io.fault = 0x{pc + 8:x}u; next = 0x{pc + 8:x}u; goto finish;")
        lines.append("    }")
    body, start, end = in_locals(lines)
    lines = program
    lines += start + body + ["    finish:"] + end
    lines += ["        if (qWaiting) q = qPending;",
              "        ctx->vu0_q_bits = q;"]
    if uses_p:
        lines += ["        if (pWaiting) pBits = pPending;", "        ctx->vu0_p_bits = pBits;"]
    lines += ["        io.cycles += cycle;",
              "        return next & 0x3FFFu;",
              "    }", ""]


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    word, labels = elf(sys.argv[1])
    lines = [
        "// Generated by tools/bofdq_vu1_gen.py from SLUS_204.99 (the player's disc): do not edit, never commit.",
        '#include "bofdq_vu1.h"',
        '#include "bozo/ops_vu0.h"',
        "",
        "namespace bofdq::vu1",
        "{",
        "    using namespace bozo::vu0;",
        "",
    ]
    table, used, refused = [], {}, []
    for name, mem, entries in images(word, labels):
        if name in used:
            used[name] += 1
            name = f"{name}_{used[name]}"
        else:
            used[name] = 0
        try:
            body = []
            emit_program(name, mem, entries, body)
        except ValueError as e:
            refused.append(f"{name}: {e}")
            continue
        lines += body
        table.append(f"        {{{max(mem) + 1}u, 0x{program_hash(mem):016x}ull, \"{name}\", bofdq_vu1_{name}}},")
    for r in refused:
        print(f"bofdq_vu1_gen: not translated: {r}", file=sys.stderr)
    lines += ["    const Program kPrograms[] = {"] + table + ["    };",
              "    const size_t kProgramCount = sizeof(kPrograms) / sizeof(kPrograms[0]);", "}", ""]
    open(sys.argv[2], "w", newline="\n").write("\n".join(lines))
    print(f"bofdq_vu1_gen: {len(table)} programs translated, {len(refused)} refused")
    return 0


if __name__ == "__main__":
    sys.exit(main())
