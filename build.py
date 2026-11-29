#!/usr/bin/env python3
"""Auto-detecting build script for Backrooms.

Usage:
    python build.py                # incremental build
    python build.py --reconfigure  # clean reconfigure + build

No hard-coded dependency paths. Searches for cmake / glfw / MSVC / Windows SDK
automatically, so renaming folders (e.g. "上机准备" -> "prepare") never breaks it.
"""
import os
import sys
import glob
import shutil
import subprocess

ROOT = os.path.dirname(os.path.abspath(__file__))
PARENT = os.path.dirname(ROOT)

# cmake 4.x crashes on non-ASCII build paths -> keep build dir in a pure-ASCII temp path
BUILD = os.path.join(os.environ.get("TEMP", r"C:\Windows\Temp"), "backrooms_build")
EXE = os.path.join(BUILD, "Release", "Backrooms.exe")
LOCAL_EXE = os.path.join(ROOT, "Backrooms.exe")


def find_cmake():
    for base in (PARENT, ROOT, os.getcwd()):
        hits = glob.glob(os.path.join(base, "**", "cmake.exe"), recursive=True)
        hits = [h for h in hits if os.path.normcase("cmake\\bin") in os.path.normcase(h)]
        if hits:
            return os.path.abspath(hits[0])
    found = shutil.which("cmake")
    return found


def find_glfw():
    for base in (PARENT, ROOT, os.getcwd()):
        hits = glob.glob(os.path.join(base, "**", "glfw-3.4", "glfw-3.4",
                                      "CMakeLists.txt"), recursive=True)
        if hits:
            return os.path.dirname(os.path.abspath(hits[0]))
    return None


def find_toolchain():
    cl = glob.glob(r"C:/Program Files/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/"
                   r"bin/Hostx64/x64/cl.exe")
    if not cl:
        cl = glob.glob(r"C:/Program Files/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/"
                       r"bin/HostX64/x64/cl.exe")
    if not cl:
        return None
    msvc = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(cl[0]))))
    sdk = r"C:/Program Files (x86)/Windows Kits/10"
    inc_roots = sorted(glob.glob(os.path.join(sdk, "Include", "*")))
    lib_roots = sorted(glob.glob(os.path.join(sdk, "Lib", "*")))
    if not inc_roots or not lib_roots:
        return None
    sdk_ver = os.path.basename(inc_roots[-1])
    return msvc, sdk, sdk_ver


def make_env(msvc, sdk, sdk_ver):
    env = os.environ.copy()
    env["INCLUDE"] = ";".join([
        os.path.join(msvc, "include"),
        os.path.join(sdk, "Include", sdk_ver, "um"),
        os.path.join(sdk, "Include", sdk_ver, "ucrt"),
        os.path.join(sdk, "Include", sdk_ver, "shared"),
    ])
    env["LIB"] = ";".join([
        os.path.join(msvc, "lib", "x64"),
        os.path.join(sdk, "Lib", sdk_ver, "um", "x64"),
        os.path.join(sdk, "Lib", sdk_ver, "ucrt", "x64"),
    ])
    env["PATH"] = os.path.join(msvc, "bin", "Hostx64", "x64") + ";" + env["PATH"]
    return env


def run(cmd, env):
    print(">", " ".join(cmd))
    r = subprocess.run(cmd, capture_output=True, env=env, cwd=ROOT)
    out = (r.stdout + r.stderr).decode("utf-8", "replace")
    if r.returncode != 0 or "error" in out.lower():
        print(out[-8000:])
    return r.returncode


def main():
    cmake = find_cmake()
    glfw = find_glfw()
    toolchain = find_toolchain()

    print("cmake   :", cmake or "NOT FOUND")
    print("glfw    :", glfw or "NOT FOUND")
    print("toolchain:", toolchain[0] if toolchain else "NOT FOUND")
    if not cmake or not glfw or not toolchain:
        print("\nERROR: dependency auto-detection failed.")
        print("Expected: cmake under the project tree, glfw-3.4/glew-3.4 source, "
              "VS2022 and Windows SDK.")
        return 2

    msvc, sdk, sdk_ver = toolchain
    env = make_env(msvc, sdk, sdk_ver)
    reconfigure = "--reconfigure" in sys.argv
    if reconfigure or not os.path.exists(os.path.join(BUILD, "CMakeCache.txt")):
        # stale cache may point at an old source dir (e.g. after folder rename)
        if os.path.isdir(BUILD):
            shutil.rmtree(BUILD, ignore_errors=True)
        os.makedirs(BUILD, exist_ok=True)
        rc = run([cmake, "-S", ROOT, "-B", BUILD,
                  "-G", "Visual Studio 17 2022", "-A", "x64",
                  "-DGLFW_SRC_DIR=" + glfw], env)
        if rc:
            return rc
    rc = run([cmake, "--build", BUILD, "--config", "Release", "--", "/m", "/v:minimal"], env)
    if rc:
        return rc
    if not os.path.exists(EXE):
        print("ERROR: build finished but exe not found at", EXE)
        return 3
    shutil.copy2(EXE, LOCAL_EXE)
    print("\nBUILD_OK  ->", LOCAL_EXE)
    print("Run it by double-clicking Backrooms.exe (or 运行游戏.bat).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
