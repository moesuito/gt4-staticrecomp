"""Readable listing of VU1 microcode, for the CPU references of TASK-090 (native/coregs3).

usage: vu1_disasm.py <vu1 image, 16 KiB> FROM-TO [FROM-TO ...]     byte addresses in hex, TO included

One instruction pair per line: address, upper half, lower half. [E] ends the program after the next pair. Branch targets are byte
addresses. The listing is game code: write it only under build/ or another ignored directory.
"""
import struct
import sys

LANES = "xyzw"
OPERATIONS = {0x00: "ADD", 0x04: "SUB", 0x08: "MADD", 0x0C: "MSUB", 0x10: "MAX", 0x14: "MINI", 0x18: "MUL"}
VECTOR = {0x28: "ADD", 0x29: "MADD", 0x2A: "MUL", 0x2B: "MAX", 0x2C: "SUB", 0x2D: "MSUB", 0x2E: "OPMSUB", 0x2F: "MINI"}
SCALAR = {0x1C: ("MUL", "Q"), 0x1D: ("MAX", "I"), 0x1E: ("MUL", "I"), 0x1F: ("MINI", "I"), 0x20: ("ADD", "Q"), 0x21: ("MADD", "Q"),
          0x22: ("ADD", "I"), 0x23: ("MADD", "I"), 0x24: ("SUB", "Q"), 0x25: ("MSUB", "Q"), 0x26: ("SUB", "I"), 0x27: ("MSUB", "I")}
EFU = {0x70: "ESADD", 0x71: "ERSADD", 0x72: "ELENG", 0x73: "ERLENG", 0x74: "EATANxy", 0x75: "EATANxz", 0x76: "ESUM", 0x78: "ESQRT",
       0x79: "ERSQRT", 0x7A: "ERCPR", 0x7C: "ESIN", 0x7D: "EATAN", 0x7E: "EEXP"}


def signed(value, bits):
    return value - (1 << bits) if value >> (bits - 1) & 1 else value


def lanes(word):
    return "".join(LANES[i] for i in range(4) if word >> (24 - i) & 1)


def upper(word):
    dest, ft, fs, fd, code = lanes(word), word >> 16 & 31, word >> 11 & 31, word >> 6 & 31, word & 63
    target = f"vf{fd}"
    if code >= 0x3C:
        code, target = (word >> 4 & 0x7C) | (word & 3), "ACC"
        if code in (0x2F, 0x30):
            return ""
        if 0x10 <= code <= 0x17:
            return f"{'ITOF' if code < 0x14 else 'FTOI'}{(0, 4, 12, 15)[code & 3]}.{dest} vf{ft}, vf{fs}"
        if code == 0x1D:
            return f"ABS.{dest} vf{ft}, vf{fs}"
        if code == 0x1F:
            return f"CLIP vf{fs}, vf{ft}w"
        if code == 0x2E:
            return f"OPMULA ACC, vf{fs}, vf{ft}"
    if code < 0x1C:
        return f"{OPERATIONS[code & 0x3C]}.{dest} {target}, vf{fs}, vf{ft}{LANES[word & 3]}"
    if code in SCALAR:
        name, other = SCALAR[code]
        return f"{name}.{dest} {target}, vf{fs}, {other}"
    return f"{VECTOR.get(code, f'?{code:02X}')}.{dest} {target}, vf{fs}, vf{ft}"


def lower(word, pc):
    dest, it, is_, id_, ft, fs = lanes(word), word >> 16 & 15, word >> 11 & 15, word >> 6 & 15, word >> 16 & 31, word >> 11 & 31
    offset, imm15 = signed(word & 0x7FF, 11), (word >> 10 & 0x7800) | (word & 0x7FF)
    target, code = f"{pc + 8 + offset * 8 & 0x3FFF:04X}", word >> 25
    plain = {0x00: f"LQ.{dest} vf{ft}, {offset}(vi{is_})", 0x01: f"SQ.{dest} vf{fs}, {offset}(vi{it})",
             0x04: f"ILW.{dest} vi{it}, {offset}(vi{is_})", 0x05: f"ISW.{dest} vi{it}, {offset}(vi{is_})",
             0x08: f"IADDIU vi{it}, vi{is_}, 0x{imm15:X}", 0x09: f"ISUBIU vi{it}, vi{is_}, 0x{imm15:X}",
             0x10: f"FCEQ vi1, 0x{word & 0xFFFFFF:06X}", 0x11: f"FCSET 0x{word & 0xFFFFFF:06X}", 0x12: f"FCAND vi1, 0x{word & 0xFFFFFF:06X}",
             0x13: f"FCOR vi1, 0x{word & 0xFFFFFF:06X}", 0x18: f"FMEQ vi{it}, vi{is_}", 0x1A: f"FMAND vi{it}, vi{is_}", 0x1B: f"FMOR vi{it}, vi{is_}",
             0x16: f"FSAND vi{it}, 0x{(word >> 10 & 0x800) | (word & 0x7FF):X}", 0x1C: f"FCGET vi{it}", 0x20: f"B {target}", 0x21: f"BAL vi{it}, {target}", 0x24: f"JR vi{is_}",
             0x25: f"JALR vi{it}, vi{is_}", 0x28: f"IBEQ vi{it}, vi{is_}, {target}", 0x29: f"IBNE vi{it}, vi{is_}, {target}",
             0x2C: f"IBLTZ vi{is_}, {target}", 0x2D: f"IBGTZ vi{is_}, {target}", 0x2E: f"IBLEZ vi{is_}, {target}", 0x2F: f"IBGEZ vi{is_}, {target}"}
    if code != 0x40:
        return plain.get(code, f"?{word:08X}")
    code = word & 63
    if code in (0x30, 0x31, 0x34, 0x35):
        return f"{ {0x30: 'IADD', 0x31: 'ISUB', 0x34: 'IAND', 0x35: 'IOR'}[code]} vi{id_}, vi{is_}, vi{it}"
    if code == 0x32:
        return f"IADDI vi{it}, vi{is_}, {signed(word >> 6 & 31, 5)}"
    code, fsf, ftf = (word >> 4 & 0x7C) | (word & 3), LANES[word >> 21 & 3], LANES[word >> 23 & 3]
    if code == 0x30 and dest == "":
        return ""
    if code in EFU:
        return f"{EFU[code]} P, vf{fs}{fsf if code >= 0x78 else ''}"
    return {0x30: f"MOVE.{dest} vf{ft}, vf{fs}", 0x31: f"MR32.{dest} vf{ft}, vf{fs}", 0x34: f"LQI.{dest} vf{ft}, (vi{is_}++)",
            0x35: f"SQI.{dest} vf{fs}, (vi{it}++)", 0x36: f"LQD.{dest} vf{ft}, (--vi{is_})", 0x37: f"SQD.{dest} vf{fs}, (--vi{it})",
            0x38: f"DIV Q, vf{fs}{fsf}, vf{ft}{ftf}", 0x39: f"SQRT Q, vf{ft}{ftf}", 0x3A: f"RSQRT Q, vf{fs}{fsf}, vf{ft}{ftf}", 0x3B: "WAITQ",
            0x3C: f"MTIR vi{it}, vf{fs}{fsf}", 0x3D: f"MFIR.{dest} vf{ft}, vi{is_}", 0x3E: f"ILWR.{dest} vi{it}, (vi{is_})",
            0x3F: f"ISWR.{dest} vi{it}, (vi{is_})", 0x64: f"MFP.{dest} vf{ft}, P", 0x68: f"XTOP vi{it}", 0x69: f"XITOP vi{it}",
            0x6C: f"XGKICK vi{is_}", 0x7B: "WAITP"}.get(code, f"?{word:08X}")


def listing(image, first, last):
    for pc in range(first, last + 1, 8):
        low, high = struct.unpack_from("<II", image, pc)
        end = "[E]" if high >> 30 & 1 else "   "
        right = f"LOI {struct.unpack('<f', struct.pack('<I', low))[0]:.9g}" if high >> 31 else lower(low, pc)
        yield f"{pc:04X} {end} {upper(high & 0x7FFFFFF):34s} {right}".rstrip()


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    code = open(sys.argv[1], "rb").read()
    for span in sys.argv[2:]:
        first, _, last = span.partition("-")
        print("\n".join(listing(code, int(first, 16), int(last or first, 16))), end="\n\n")
