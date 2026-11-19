"""Static memory report from a GNU ld map file.

    python tools/map_report.py build/Release/firmware.map

Region totals come from the output-section headers (so linker padding, the
heap/stack reserve and the .data load image in flash are included). The
per-group breakdown comes from the input sections: each one is placed in a
memory region by its address and attributed to a module group by its object
file path.
"""
import re
import sys
from collections import defaultdict

HEX = r"0x[0-9a-fA-F]+"
RE_REGION = re.compile(rf"^(\w+)\s+({HEX})\s+({HEX})\s+\w+\s*$")
RE_OUT_HDR = re.compile(rf"^(\.[\w.]+)\s+({HEX})\s+({HEX})(?:\s+load address\s+({HEX}))?\s*$")
RE_OUT_NAME_ONLY = re.compile(r"^(\.[\w.]+)\s*$")
RE_IN = re.compile(rf"^ (\.[\w.]+|COMMON)\s+({HEX})\s+({HEX})\s+(\S.*)$")
RE_IN_NAME_ONLY = re.compile(r"^ (\.[\w.]+|COMMON)\s*$")
RE_IN_CONT = re.compile(rf"^\s+({HEX})\s+({HEX})\s+(\S.*\.(?:o|obj|o\)))\s*$")

# Output sections that reserve RAM but have no image in flash.
NO_FLASH_IMAGE = {".bss", "._user_heap_stack", ".kwd_arena"}

GROUP_RULES = [
    ("CMSIS-DSP", ("libarm_cortexM4lf_math", "CMSIS/DSP")),
    ("CMSIS-NN", ("CMSIS/NN/", "App/Model/")),
    ("BLE stack", ("App/BLE/",)),
    ("FreeRTOS", ("FreeRTOS",)),
    ("HAL", ("STM32L4xx_HAL_Driver",)),
    ("libc/libm/libgcc", ("libg_nano.a", "libc.a", "libm.a", "libgcc.a", "libc_nano.a",
                          "crti.o", "crtn.o", "crtbegin.o", "crtend.o")),
    ("startup", ("startup_",)),
    ("Core (CubeMX)", ("Core/Src/",)),
]

NOTABLE = [
    ("kwd_fake_weights", lambda sec, obj: "kwd_fake_weights" in sec),
    ("CMSIS FFT tables", lambda sec, obj: ("libarm_cortexM4lf_math" in obj or "CMSIS/DSP" in obj)
     and sec.startswith(".rodata")),
    ("KWD arena", lambda sec, obj: sec == ".kwd_arena"),
]


def group_of(obj):
    p = obj.replace("\\", "/")
    m = re.search(r"App/Src/(\w+)\.c(?:pp)?\.obj$", p)
    if m:
        return "App/" + m.group(1)
    for name, keys in GROUP_RULES:
        if any(k in p for k in keys):
            return name
    return "other"


def kind_of(sec):
    if sec == ".kwd_arena":
        return "arena"
    for k in ("text", "rodata", "data", "bss"):
        if sec == "." + k or sec.startswith("." + k + "."):
            return k
    if sec == "COMMON":
        return "bss"
    if sec.startswith(".isr_vector") or sec.startswith(".glue") or sec.startswith(".vfp11"):
        return "text"
    if sec.startswith(".ARM.ex") or sec.startswith(".init_array") or sec.startswith(".fini_array") \
            or sec.startswith(".preinit_array"):
        return "rodata"
    return "other"


class Report:
    def __init__(self):
        self.regions = {}
        self.region_used = defaultdict(int)
        self.by_group = defaultdict(int)
        self.notable = defaultdict(int)

    def region_at(self, addr):
        for name, (origin, length) in self.regions.items():
            if origin <= addr < origin + length:
                return name
        return None


def parse(text):
    rep = Report()
    lines = text.splitlines()
    i = 0
    # Memory Configuration table
    while i < len(lines) and not lines[i].startswith("Memory Configuration"):
        i += 1
    while i < len(lines) and not lines[i].startswith("Linker script and memory map"):
        m = RE_REGION.match(lines[i])
        if m and m.group(1) != "default":
            rep.regions[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16))
        i += 1

    def add_output(name, addr, size, lma):
        if size == 0:
            return
        reg = rep.region_at(addr)
        if reg is None:
            return
        rep.region_used[reg] += size
        if lma is not None and name not in NO_FLASH_IMAGE:
            lreg = rep.region_at(lma)
            if lreg and lreg != reg:
                rep.region_used[lreg] += size

    def add_input(sec, addr, size, obj):
        if size == 0:
            return
        reg = rep.region_at(addr)
        if reg is None:
            return
        kind = kind_of(sec)
        group = "KWD arena" if kind == "arena" else group_of(obj)
        rep.by_group[(group, reg, kind)] += size
        for label, pred in NOTABLE:
            if pred(sec, obj.replace("\\", "/")):
                rep.notable[label] += size

    in_output = False
    while i < len(lines):
        line = lines[i]
        nxt = lines[i + 1] if i + 1 < len(lines) else ""
        if line and not line[0].isspace():
            in_output = False
            m = RE_OUT_HDR.match(line)
            if m:
                in_output = True
                add_output(m.group(1), int(m.group(2), 16), int(m.group(3), 16),
                           int(m.group(4), 16) if m.group(4) else None)
            elif RE_OUT_NAME_ONLY.match(line):
                m2 = re.match(rf"^\s+({HEX})\s+({HEX})(?:\s+load address\s+({HEX}))?\s*$", nxt)
                if m2:
                    in_output = True
                    add_output(line.strip(), int(m2.group(1), 16), int(m2.group(2), 16),
                               int(m2.group(3), 16) if m2.group(3) else None)
                    i += 1
            i += 1
            continue
        if in_output:
            m = RE_IN.match(line)
            if m:
                add_input(m.group(1), int(m.group(2), 16), int(m.group(3), 16), m.group(4).strip())
            else:
                m = RE_IN_NAME_ONLY.match(line)
                c = RE_IN_CONT.match(nxt) if m else None
                if c:
                    add_input(m.group(1), int(c.group(1), 16), int(c.group(2), 16), c.group(3).strip())
                    i += 1
        i += 1
    return rep


def kb(n):
    return f"{n / 1024:.1f}"


def render(rep):
    out = []
    out.append("## Regions\n")
    out.append("| Region | Size (KB) | Used (KB) | Free (KB) |")
    out.append("|---|---:|---:|---:|")
    for name, (_, length) in rep.regions.items():
        used = rep.region_used.get(name, 0)
        out.append(f"| {name} | {kb(length)} | {kb(used)} | {kb(length - used)} |")

    kinds = ["text", "rodata", "data", "bss", "arena", "other"]
    groups = sorted({g for (g, _, _) in rep.by_group})
    for region in rep.regions:
        rows = []
        for g in groups:
            vals = [rep.by_group.get((g, region, k), 0) for k in kinds]
            if sum(vals):
                rows.append((sum(vals), g, vals))
        if not rows:
            continue
        rows.sort(reverse=True)
        out.append(f"\n## {region} by group (bytes)\n")
        out.append("| Group | " + " | ".join(kinds) + " | total |")
        out.append("|---|" + "---:|" * (len(kinds) + 1))
        for total, g, vals in rows:
            out.append(f"| {g} | " + " | ".join(str(v) for v in vals) + f" | {total} |")

    out.append("\n## Notable items\n")
    out.append("| Item | Bytes | KB |")
    out.append("|---|---:|---:|")
    for label, _ in NOTABLE:
        n = rep.notable.get(label, 0)
        out.append(f"| {label} | {n} | {kb(n)} |")
    return "\n".join(out)


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    with open(argv[1], encoding="utf-8", errors="replace") as f:
        print(render(parse(f.read())))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
