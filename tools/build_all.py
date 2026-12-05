#!/usr/bin/env python3
"""Strain: test, build and check everything with Akai's MPC Plugin SDK.

    python tools/build_all.py          DSP tests, factory samples, native build, skin + previews,
                                       native + arm32 + arm64, host_sim, zip
    python tools/build_all.py test     DSP tests only

Run it with a Python that has numpy and Pillow (the samples and the skin are made from code). The project lives in
<sdk>/plugins/Strain; set MPC_SDK=/path/to/mpc-plugin-builder-sdk to build it from anywhere else.
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
SDK = os.path.abspath(os.environ.get("MPC_SDK") or os.path.join(PROJ, "..", ".."))
NAME = "Strain"
SLUG = "strain"


def step(title, cmd, cwd=None):
    print("== " + title, flush=True)
    r = subprocess.call(cmd, cwd=cwd)
    if r != 0:
        sys.exit("FAILED: " + title)


def main():
    if not os.path.isfile(os.path.join(SDK, "tools", "build.py")):
        sys.exit("No MPC Plugin SDK at %s: put this folder in <sdk>/plugins/ or set MPC_SDK." % SDK)
    step("DSP tests", [sys.executable, os.path.join(HERE, "run_tests.py")])
    if len(sys.argv) > 1 and sys.argv[1] == "test":
        return
    if not os.path.isfile(os.path.join(PROJ, "Content", "Samples", "Dusty Chords.wav")):
        step("factory samples (Content/Samples)", [sys.executable, os.path.join(HERE, "make_content.py")])
    build = [sys.executable, os.path.join(SDK, "tools", "build.py"), PROJ]
    shutil.rmtree(os.path.join(PROJ, "skins"), ignore_errors=True)
    step("native build (parameter list for the skin)", build + ["--target", "native"])
    step("skin: main, spectral, mixers, free filter, play, sample",
         [sys.executable, os.path.join(HERE, "make_skin.py"), os.path.join(PROJ, "build", "params.json"),
          os.path.join(PROJ, "skins"), "--preview", os.path.join(PROJ, "docs", "skin-preview"),
          "--screenshot", os.path.join(PROJ, "docs", "screenshots", "strain.png")])
    step("native + arm32 + arm64, validate", build)
    ext = ".dll" if os.name == "nt" else (".dylib" if sys.platform == "darwin" else ".so")
    host = os.path.join(SDK, ".sdk-tools", "host_sim" + (".exe" if os.name == "nt" else ""))
    native = os.path.join(PROJ, "build", "native", SLUG + ext)
    step("host_sim (the MPC host's load sequence and quirks)",
         [host, native, "test", "--wav", os.path.join(PROJ, "build", "test.wav")])
    step("host_sim: a chord, 4 s at 48 kHz in 512-frame blocks",
         [host, native, "test", "--notes", "48,55,60,64", "--seconds", "4", "--sr", "48000", "--block", "512",
          "--wav", os.path.join(PROJ, "build", "test_chord.wav")])
    shutil.rmtree(os.path.join(PROJ, "dist"), ignore_errors=True)
    step("package (dist/)", [sys.executable, os.path.join(SDK, "tools", "package.py"), PROJ,
                             "--out", os.path.join(PROJ, "dist")])
    print("\nOutput: " + os.path.join(PROJ, "build", "GreasyCratez - VST - " + NAME))


if __name__ == "__main__":
    main()
