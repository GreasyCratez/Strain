"""The Banks folder on the Bank knob, end to end, on Linux (WSL from Windows): the plugin in an MPC-like folder tree.

    python tools/banks_test.py          (tests/banks_test.cpp says what is checked)
"""
import math, os, random, shutil, struct, subprocess, sys
from pathlib import Path
root = Path(__file__).resolve().parents[1]; sdk = root.parents[1]
sys.path.insert(0, str(sdk / "tools"))
from build import find_zig  # noqa: E402

NAME, KIND, KNOBS = 'Strain', 'instrument', 'Bank'
STEPS = ['open:Browse Line :Browse Pick :Factory Samples', 'open:Browse Line :Browse Pick :Arp Run']      # loads a file from elsewhere
ELSEWHERE_FILES = []

os.chdir(root)
base = Path("build/banks-linux"); shutil.rmtree(base, ignore_errors=True)
folder = "drive/VST2 Plugins/GreasyCratez - VST - " + NAME
plug = base / folder
(plug / "VST").mkdir(parents=True)
if Path("Content").is_dir():
    shutil.copytree("Content", plug / "Content")


def wav(path, f, sec=1.5, rate=44100):
    path.parent.mkdir(parents=True, exist_ok=True)
    out = b"".join(struct.pack("<h", int(max(-1, min(1, f(i / rate))) * 32000)) for i in range(int(rate * sec)))
    path.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(out)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) + b"data" + struct.pack("<I", len(out)) + out)


rnd = random.Random(4)
banks = plug / "Content/Banks"                              # the knob: 1 Alpha, 2 Beta, 3 a broken one, 4 Own
wav(banks / "Alpha.wav", lambda t: 0.8 * math.sin(2 * math.pi * 220 * t))
wav(banks / "More/Beta.wav", lambda t: rnd.uniform(-0.7, 0.7) * math.exp(-t * 2))
(banks / "More/Junk.wav").write_bytes(b"RIFF\x10\0\0\0WAVEjunkjunkjunk")
wav(plug / "Banks/Own.wav", lambda t: 0.6 if int(t * 330) % 2 else -0.6)
for rel in ELSEWHERE_FILES:
    wav(base / "drive" / rel, lambda t: 0.5 * math.sin(2 * math.pi * 500 * t))

zig = find_zig(); inc = "-I" + str(sdk / "framework")
for a in (["-shared", "-fPIC", "-o", str(plug / "VST/plugin.so")] + [str(p) for p in sorted(Path("src").glob("*.cpp"))] + ["-lpthread"],
          ["-o", str(base / "banks_test"), "tests/banks_test.cpp", "-ldl", "-lpthread"]):
    subprocess.check_call(zig + ["c++", "-std=c++17", "-O2", "-target", "x86_64-linux-gnu.2.31", inc] + a)
cmd = ["./banks_test", folder + "/VST/plugin.so", folder, KIND, KNOBS] + STEPS
r = subprocess.run((["wsl", "--"] if os.name == "nt" else []) + cmd, cwd=base).returncode
if r == 0:
    shutil.rmtree(base, ignore_errors=True)
sys.exit(r)
