"""Build the standalone x64 Windows application using LLVM-MinGW and Python 3."""
import concurrent.futures, os, shutil, subprocess, sys
from pathlib import Path

os.chdir(Path(__file__).resolve().parent)
build = Path("build")
build.mkdir(exist_ok=True)
cc = os.getenv("CXX") or "clang++"
flags = [cc, "--target=x86_64-w64-windows-gnu", "-std=c++20", "-Oz", "-municode",
         "-D_WIN32_WINNT=0x0A00", "-DWINVER=0x0A00", "-ffunction-sections", "-fdata-sections"]
sources = sorted(Path("src").rglob("*.cpp"))
stamp = max(p.stat().st_mtime_ns for p in [Path(__file__), *Path("src").rglob("*.h")])

def compile_one(p):
    obj = build / (str(p.with_suffix("")).replace(os.sep, "_") + ".o")
    newest = max(stamp, p.stat().st_mtime_ns)
    if p.name == "main.cpp": newest = max(newest, *(file.stat().st_mtime_ns for file in Path("src").glob("*.inc")))
    if not obj.exists() or obj.stat().st_mtime_ns < newest:
        print(p, flush=True)
        subprocess.run(flags + ["-c", str(p), "-o", str(obj)], check=True)
    return str(obj)

with concurrent.futures.ThreadPoolExecutor(min(os.cpu_count() or 2, 8)) as pool:
    objects = list(pool.map(compile_one, sources))
from resources import write_resources
write_resources(build / "app.res")
libs = ["-lbluetoothapis","-lhid","-lsetupapi","-lcfgmgr32","-lole32","-loleaut32",
        "-lcomctl32","-lgdi32","-lruntimeobject","-lws2_32","-ladvapi32"]
if "--test-ui" in sys.argv:
    # The harness owns an invisible dialog and uses an in-memory demo catalog.
    inputs = [obj for obj in objects if Path(obj).name != "src_main.o"]
    target = "build/manager_smoke.exe"
    subprocess.run([arg for arg in flags if arg != "-municode"] + ["-static","tests/manager_smoke.cpp",
                   *inputs,"build/app.res",*libs,"-o",target],check=True)
    subprocess.run([target],check=True,timeout=15)
else:
    subprocess.run(flags + ["-static","-mwindows","-s","-Wl,--gc-sections",*objects,"build/app.res",
                   *libs,"-o",os.getenv("BH_OUTPUT","battery-hub-Lite.exe")],check=True)
