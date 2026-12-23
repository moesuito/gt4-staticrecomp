"""Collects the recompiled VU1 functions the item programs can reach into one file for oracle.cpp and lighting_oracle.cpp.

usage: extract.py <generated VU1 dir> <output.cpp>
The output holds translated game code: write it only under build/ or another ignored directory.
"""
import json
import pathlib
import re
import sys

source, output = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
stubs = [0x1B08 + 0x28 * i + part for i in range(24) for part in (0, 8, 16)]  # entry, second entry, after the BAL
outputs = [0x1EC8, 0x2058, 0x2070, 0x2300, 0x27A8, 0x2AD8]
returns = [i * 8 for i in (1160, 1193, 1235, 1313, 1327, 1415, 1429, 1519)]  # where the clippers jump back to
routines = [0x00B0, 0x0118, 0x0290, 0x0418, 0x05B0, 0x0788, 0x0960, 0x0B48, 0x0CA8, 0x0EA0, 0x10A8, 0x12C8, 0x1508, 0x1608]
lighting = [routine - back for routine in routines for back in range(0, 0x51, 0x10)]  # decode_item_program
wanted = [0x0080, 0x00B0, *stubs, *outputs, *returns, *lighting]

programs = {p["entry"]: p["function"] for p in json.loads((source / "manifest.json").read_text())["programs"]}
missing = {programs[entry] for entry in wanted}
bodies = []
for path in sorted(source.glob("vu1_generated_*.cpp")):
    text = path.read_text()
    for match in re.finditer(r"^RunStatus (vu1_\w+)\([^;{]*\) \{\n", text, re.M):
        if match.group(1) in missing:
            missing.remove(match.group(1))
            bodies.append(text[match.start() : text.index("\n}\n", match.start()) + 3])
if missing:
    sys.exit(f"not found: {sorted(missing)}")
table = "".join(f"    case 0x{e:04X}u: return &{programs[e]};\n" for e in dict.fromkeys(wanted))
output.write_text(
    '#include "vu_recomp_contract.hpp"\nusing gt4::vugen::RunStatus;\nusing gt4::vugen::RunContext;\n'
    "using namespace gt4::vugen;\nusing namespace ps2;\nusing namespace ps2::vuops;\n\n"
    + "\n".join(bodies)
    + "\nusing Program = RunStatus (*)(Vu0Regs &, std::uint8_t *, RunContext &);\n"
    "Program program_at(std::uint32_t pc) {\n    switch (pc) {\n" + table + "    default: return nullptr;\n    }\n}\n"
)
