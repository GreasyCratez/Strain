#!/usr/bin/env python3
"""Builds and runs tests/dsp_test.cpp with the SDK's zig (native, -O2 like the plugin), from any folder."""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
SDK = os.path.abspath(os.path.join(PROJ, "..", ".."))
ZIGPY = os.path.join(SDK, ".sdk-tools", "zigenv", "Scripts", "python.exe")
if not os.path.isfile(ZIGPY):
    ZIGPY = os.path.join(SDK, ".sdk-tools", "zigenv", "bin", "python")
exe = os.path.join(PROJ, "build", "dsp_test" + (".exe" if os.name == "nt" else ""))
os.makedirs(os.path.dirname(exe), exist_ok=True)
cmd = [ZIGPY, "-m", "ziglang", "c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wshadow", "-Werror",
       "-I", os.path.join(SDK, "framework"), os.path.join(PROJ, "tests", "dsp_test.cpp"), "-o", exe]
subprocess.check_call(cmd)
sys.exit(subprocess.call([exe]))
