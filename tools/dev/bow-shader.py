"""Compiles src/gfx/Bow.hlsl into src/gfx/BowShader.inc (both shaders as byte arrays). Needs fxc from the Windows SDK."""
import pathlib
import re
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = root / "src/gfx/Bow.hlsl"
found = sorted(pathlib.Path(r"C:\Program Files (x86)\Windows Kits\10\bin").glob("10.*/x64/fxc.exe"))
if not found:
    sys.exit("fxc.exe not found: install the Windows SDK")
out = "// Made from Bow.hlsl by tools/dev/bow-shader.py: edit the source, not this.\n"
with tempfile.TemporaryDirectory() as tmp:
    for entry, name in (("vs", "kBowVs"), ("ps", "kBowPs")):
        header = pathlib.Path(tmp) / f"{entry}.inc"
        run = subprocess.run([str(found[-1]), "/nologo", "/O3", "/Qstrip_reflect", "/T", f"{entry}_4_0", "/E", entry, "/Vn", name,
                              "/Fh", str(header), str(src)], capture_output=True, text=True)
        if run.returncode:
            sys.exit(run.stdout + run.stderr)
        data = [int(x) for x in re.findall(r"\d+", header.read_text().split("{", 1)[1])]
        rows = [", ".join(map(str, data[i:i + 28])) for i in range(0, len(data), 28)]
        out += f"constexpr unsigned char {name}[] = {{\n    " + ",\n    ".join(rows) + "};\n"
        print(name, len(data), "bytes")
(root / "src/gfx/BowShader.inc").write_text(out, "utf-8", newline="\n")
