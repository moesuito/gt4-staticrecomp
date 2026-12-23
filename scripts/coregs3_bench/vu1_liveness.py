"""What a VU1 program reads before it writes it: the state a skipped program would have to leave behind (TASK-090).

usage: vu1_liveness.py <vu1 image, 16 KiB> [--itop HEX ...] [--detail] ENTRY[:ITOP] ...

Follows every path from an MSCAL entry (byte address) with the VI registers it can prove constant, so that JR through vi1 and
vi15 is resolved, and runs a backward liveness pass per lane. A register is reported when some path reads it before writing it.

Conservative choices: a MAC, STATUS or CLIP write closer than four instructions to its reader does not count as a write (the
flag pipeline still shows the older value), and one CLIP instruction moves only six of the 24 clip bits. A JR whose target is
not constant is reported and treated as reading everything.
"""
import argparse
import struct
import sys

LANES = "xyzw"


class Op:
    """One instruction pair: what it reads and writes, as sets of names such as vf12.x, vi3, acc.w, q, mac."""

    def __init__(self):
        self.reads, self.writes = set(), set()
        self.flow = None      # ('b', target), ('jr', register), ('cond', target)
        self.link = None      # register that receives the return address
        self.constant = None  # (register, function of the known registers)
        self.memory = None    # ('r' | 'w', base register, offset)
        self.kick = None
        self.end = False
        self.text = ""


def vf(register, lanes):
    return set() if register == 0 else {f"vf{register}.{lane}" for lane in lanes}


def vi(register):
    return set() if register == 0 else {f"vi{register}"}


def mask(word):
    return [LANES[i] for i in range(4) if word >> (24 - i) & 1]


def upper(word, op):
    dest, ft, fs, fd, code = mask(word), word >> 16 & 31, word >> 11 & 31, word >> 6 & 31, word & 63
    lane = LANES[word & 3]
    accumulator = {f"acc.{x}" for x in dest}
    flags = {"mac", "status"}
    if code < 0x3C:
        name = "upper%02X" % code
        op.text = f"{name}.{''.join(dest)} vf{fd}, vf{fs}, vf{ft}"
        op.writes |= vf(fd, dest)
        op.reads |= vf(fs, dest)
        if code < 0x1C:
            op.reads |= vf(ft, [lane])
        elif code in (0x1C, 0x20, 0x21, 0x24, 0x25):
            op.reads |= {"q"}
        elif code in (0x1D, 0x1E, 0x1F, 0x22, 0x23, 0x26, 0x27):
            op.reads |= {"i"}
        elif code == 0x2E:  # OPMSUB
            op.reads |= vf(fs, "xyz") | vf(ft, "xyz") | {"acc.x", "acc.y", "acc.z"}
        elif code in (0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2F):
            op.reads |= vf(ft, dest)
        else:
            raise ValueError(f"upper {code:02X}")
        if 0x08 <= code <= 0x0F or code in (0x21, 0x23, 0x25, 0x27, 0x29, 0x2D):
            op.reads |= accumulator
        if not (0x10 <= code <= 0x17 or code in (0x1D, 0x1F, 0x2B, 0x2F)):  # MAX and MINI set no flags
            op.writes |= flags
        return
    code = (word >> 4 & 0x7C) | (word & 3)
    op.text = f"special{code:02X}.{''.join(dest)} vf{fs}, vf{ft}"
    if code == 0x2F or code == 0x30:
        op.text = "nop"
        return
    if 0x10 <= code <= 0x17 or code == 0x1D:  # ITOF, FTOI, ABS
        op.reads |= vf(fs, dest)
        op.writes |= vf(ft, dest)
        return
    if code == 0x1F:  # CLIP
        op.reads |= vf(fs, "xyz") | vf(ft, "w")
        op.writes |= {"clip"}
        return
    op.reads |= vf(fs, dest)
    op.writes |= accumulator | flags
    if code < 0x10 or 0x18 <= code <= 0x1B:
        op.reads |= vf(ft, [lane])
    elif code in (0x1C, 0x20, 0x21, 0x24, 0x25):
        op.reads |= {"q"}
    elif code in (0x1E, 0x22, 0x23, 0x26, 0x27):
        op.reads |= {"i"}
    elif code == 0x2E:  # OPMULA
        op.reads |= vf(fs, "xyz") | vf(ft, "xyz")
    elif code in (0x28, 0x29, 0x2A, 0x2C, 0x2D):
        op.reads |= vf(ft, dest)
    else:
        raise ValueError(f"special {code:02X}")
    if 0x08 <= code <= 0x0F or code in (0x21, 0x23, 0x25, 0x27, 0x29, 0x2D):
        op.reads |= accumulator


def signed(value, bits):
    return value - (1 << bits) if value >> (bits - 1) & 1 else value


def lower(word, pc, op):
    dest, it, is_, id_ = mask(word), word >> 16 & 15, word >> 11 & 15, word >> 6 & 15
    ft, fs = word >> 16 & 31, word >> 11 & 31
    imm11, imm15 = signed(word & 0x7FF, 11), (word >> 10 & 0x7800) | (word & 0x7FF)
    target = (pc + 8 + imm11 * 8) & 0x3FFF
    code = word >> 25
    keep = lambda register, function: (register, function) if register else None
    if code == 0x00:
        op.reads |= vi(is_); op.writes |= vf(ft, dest); op.memory = ("r", is_, imm11)
    elif code == 0x01:
        op.reads |= vi(it) | vf(fs, dest); op.memory = ("w", it, imm11)
    elif code == 0x04:
        op.reads |= vi(is_); op.writes |= vi(it); op.memory = ("r", is_, imm11)
    elif code == 0x05:
        op.reads |= vi(is_) | vi(it); op.memory = ("w", is_, imm11)
    elif code in (0x08, 0x09):
        sign = 1 if code == 0x08 else -1
        op.reads |= vi(is_); op.writes |= vi(it)
        op.constant = keep(it, lambda k: None if k(is_) is None else (k(is_) + sign * imm15) & 0xFFFF)
    elif code in (0x10, 0x12, 0x13):
        op.reads |= {"clip"}; op.writes |= vi(1)
    elif code == 0x11:
        op.writes |= {"clip"}; op.clip_whole = True
    elif code in (0x14, 0x16, 0x17):
        op.reads |= {"status"}; op.writes |= vi(it)
    elif code == 0x15:
        op.writes |= {"status"}
    elif code in (0x18, 0x1A, 0x1B):
        op.reads |= {"mac"} | vi(is_); op.writes |= vi(it)
    elif code == 0x1C:
        op.reads |= {"clip"}; op.writes |= vi(it)
    elif code == 0x20:
        op.flow = ("b", target)
    elif code == 0x21:
        op.flow = ("b", target); op.link = it; op.writes |= vi(it)
        op.constant = keep(it, lambda k: (pc + 16) // 8)
    elif code == 0x24:
        op.reads |= vi(is_); op.flow = ("jr", is_)
    elif code == 0x25:
        op.reads |= vi(is_); op.flow = ("jr", is_); op.writes |= vi(it)
        op.constant = keep(it, lambda k: (pc + 16) // 8)
    elif code in (0x28, 0x29):
        op.reads |= vi(is_) | vi(it); op.flow = ("cond", target)
    elif code in (0x2C, 0x2D, 0x2E, 0x2F):
        op.reads |= vi(is_); op.flow = ("cond", target)
    elif code == 0x40:
        lower_special(word, op, dest, it, is_, id_, ft, fs, keep)
    else:
        raise ValueError(f"lower {code:02X} at {pc:04X}")


def lower_special(word, op, dest, it, is_, id_, ft, fs, keep):
    code = word & 63
    if code in (0x30, 0x31, 0x34, 0x35):
        op.reads |= vi(is_) | vi(it); op.writes |= vi(id_)
        compute = {0x30: lambda a, b: a + b, 0x31: lambda a, b: a - b, 0x34: lambda a, b: a & b, 0x35: lambda a, b: a | b}[code]
        op.constant = keep(id_, lambda k: None if k(is_) is None or k(it) is None else compute(k(is_), k(it)) & 0xFFFF)
        return
    if code == 0x32:
        imm5 = signed(word >> 6 & 31, 5)
        op.reads |= vi(is_); op.writes |= vi(it)
        op.constant = keep(it, lambda k: None if k(is_) is None else (k(is_) + imm5) & 0xFFFF)
        return
    code = (word >> 4 & 0x7C) | (word & 3)
    fsf, ftf = LANES[word >> 21 & 3], LANES[word >> 23 & 3]
    if code == 0x30:
        op.reads |= vf(fs, dest); op.writes |= vf(ft, dest)
    elif code == 0x31:
        op.reads |= vf(fs, [LANES[(LANES.index(x) + 1) % 4] for x in dest]); op.writes |= vf(ft, dest)
    elif code in (0x34, 0x36):
        op.reads |= vi(is_); op.writes |= vf(ft, dest) | vi(is_); op.memory = ("r", is_, 0)
    elif code in (0x35, 0x37):
        op.reads |= vi(it) | vf(fs, dest); op.writes |= vi(it); op.memory = ("w", it, 0)
    elif code == 0x38:
        op.reads |= vf(fs, [fsf]) | vf(ft, [ftf]); op.writes |= {"q", "status"}
    elif code == 0x39:
        op.reads |= vf(ft, [ftf]); op.writes |= {"q", "status"}
    elif code == 0x3A:
        op.reads |= vf(fs, [fsf]) | vf(ft, [ftf]); op.writes |= {"q", "status"}
    elif code in (0x3B, 0x7B):
        pass
    elif code == 0x3C:
        op.reads |= vf(fs, [fsf]); op.writes |= vi(it)
    elif code == 0x3D:
        op.reads |= vi(is_); op.writes |= vf(ft, dest)
    elif code == 0x3E:
        op.reads |= vi(is_); op.writes |= vi(it); op.memory = ("r", is_, 0)
    elif code == 0x3F:
        op.reads |= vi(is_) | vi(it); op.memory = ("w", is_, 0)
    elif code in (0x40, 0x41):
        op.reads |= {"r"}; op.writes |= vf(ft, dest) | ({"r"} if code == 0x40 else set())
    elif code in (0x42, 0x43):
        op.reads |= vf(fs, [fsf]) | ({"r"} if code == 0x43 else set()); op.writes |= {"r"}
    elif code == 0x64:
        op.reads |= {"p"}; op.writes |= vf(ft, dest)
    elif code == 0x68:
        op.writes |= vi(it)
    elif code == 0x69:
        op.writes |= vi(it); op.constant = keep(it, lambda k: k("itop"))
    elif code == 0x6C:
        op.reads |= vi(is_); op.kick = is_
    elif 0x70 <= code <= 0x7E:
        op.reads |= vf(fs, "xyzw" if code < 0x78 else [fsf]); op.writes |= {"p"}
    else:
        raise ValueError(f"lower special {code:02X}")


def decode(image, pc):
    low, high = struct.unpack_from("<II", image, pc)
    op = Op()
    op.clip_whole = False
    upper(high & 0x7FFFFFF | 0, op)
    if high >> 31:
        op.writes |= {"i"}
        op.text += " | loi"
    else:
        # The upper and the lower half read their operands together; the lower half's writes do not feed the upper half.
        lower(low, pc, op)
        op.text += f" | {low:08X}"
    op.end = bool(high >> 30 & 1)
    return op


def is_register_jump(image, pc):
    low, high = struct.unpack_from("<II", image, pc)
    return not high >> 31 and low >> 25 in (0x24, 0x25)


class Program:
    def __init__(self, image, entry, itop):
        self.image, self.entry, self.itop = image, entry, itop
        self.nodes, self.edges, self.unresolved = {}, {}, set()
        self.walk()

    def walk(self):
        # A node: (pc, known VI constants, pending jump, the program ends after this one).
        # Only registers a JR reads are followed, and a place seen with many values stops following them (a loop counter).
        followed = {decode(self.image, pc).flow[1] for pc in range(0, len(self.image), 8) if is_register_jump(self.image, pc)}
        start = (self.entry, (), None, False)
        work = [start]
        self.start = start
        variants = {}
        while work:
            node = work.pop()
            if node in self.edges:
                continue
            pc, known, pending, ending = node
            op = decode(self.image, pc)
            self.nodes[node] = op
            constants = dict(known)
            value = lambda register: self.itop if register == "itop" else 0 if register == 0 else constants.get(register)
            after = dict(constants)
            for name in op.writes:
                if name.startswith("vi"):
                    after.pop(int(name[2:]), None)
            if op.constant:
                result = op.constant[1](value)
                if result is not None:
                    after[op.constant[0]] = result
            next_known = tuple(sorted((r, v) for r, v in after.items() if r in followed))
            jumps = [None]
            if op.flow:
                kind, where = op.flow
                if kind == "jr":
                    target = value(where)
                    if target is None:
                        self.unresolved.add((pc, where))
                        self.edges[node] = [None]
                        continue
                    jumps = [target * 8 & 0x3FFF]
                elif kind == "b":
                    jumps = [where]
                else:
                    jumps = [where, None]
            following = []
            if not ending:
                for jump in jumps:
                    where = pending if pending is not None else (pc + 8 & 0x3FFF)
                    seen = variants.setdefault(where, set())
                    seen.add(next_known)
                    following.append((where, next_known if len(seen) <= 32 else (), jump, op.end))
            self.edges[node] = following
            work += following

    def live_in(self):
        before = {}
        for node, following in self.edges.items():
            for n in following:
                if n is not None:
                    before.setdefault(n, []).append(node)
        # Flag writes a reader is too close to: they do not hide an older value.
        weak = set()
        for node, op in self.nodes.items():
            for flag in ("mac", "status", "clip"):
                if flag not in op.reads:
                    continue
                frontier = {node}
                for _ in range(3):
                    frontier = {p for n in frontier for p in before.get(n, ())}
                    weak |= {(n, flag) for n in frontier}
        everything = {f"vf{r}.{l}" for r in range(1, 32) for l in LANES} | {f"vi{r}" for r in range(1, 16)}
        # CLIP: count how many CLIPs a path has seen, through names clip0..clip3 (clip0 = the newest six bits).
        def transfer(node, out):
            op = self.nodes[node]
            live = set(out)
            if "clip" in op.writes and (node, "clip") not in weak:
                if op.clip_whole:
                    live -= {"clip0", "clip1", "clip2", "clip3"}
                else:
                    live = {x for x in live if not x.startswith("clip")} | {f"clip{int(x[4:]) - 1}" for x in live if x.startswith("clip") and x != "clip0"}
            for name in op.writes:
                if name != "clip" and (node, name) not in weak:
                    live.discard(name)
            for name in op.reads:
                live |= {"clip0", "clip1", "clip2", "clip3"} if name == "clip" else {name}
            return live
        live = {node: set() for node in self.nodes}
        work = list(self.nodes)
        while work:
            node = work.pop()
            out = set()
            for n in self.edges[node]:
                out |= everything if n is None else live[n]
            new = transfer(node, out)
            if new != live[node]:
                live[node] = new
                work += before.get(node, [])
        self.live = live
        return live[self.start]

    def written(self):
        names = set()
        for op in self.nodes.values():
            names |= op.writes
        return names


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("image")
    parser.add_argument("entries", nargs="+")
    parser.add_argument("--written", action="store_true", help="also print what the program changes")
    arguments = parser.parse_args()
    image = open(arguments.image, "rb").read()
    union = set()
    for text in arguments.entries:
        entry, _, itop = text.partition(":")
        program = Program(image, int(entry, 16), int(itop, 16) // 8 if itop else None)
        live = program.live_in()
        union |= live
        show = lambda names: " ".join(sorted(names, key=lambda n: (n.rstrip("0123456789.xyzw"), [int(d) for d in "".join(c if c.isdigit() else " " for c in n).split()], n)))
        print(f"{text}: {len({n[0] for n in program.nodes})} instructions; reads first: {show(live) or 'nothing'}")
        if arguments.written:
            print(f"   writes: {show(program.written())}")
        for pc, register in sorted(program.unresolved):
            print(f"   UNRESOLVED JR vi{register} at {pc:04X}")
    print("all entries:", " ".join(sorted(union)))


if __name__ == "__main__":
    sys.exit(main())
