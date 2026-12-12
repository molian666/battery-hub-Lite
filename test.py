"""Compile native unit tests with mock device I/O and run them on Windows."""
import concurrent.futures, os, shutil, subprocess
from pathlib import Path

os.chdir(Path(__file__).resolve().parent)
cc = os.getenv("CXX") or "clang++"
Path("build").mkdir(exist_ok=True)
def run(row):
    inputs = row.split()
    target = "build/" + Path(inputs[0]).stem + ".exe"
    subprocess.run([cc, "--target=x86_64-w64-windows-gnu", "-std=c++20", "-static", "-Isrc",
                    "-D_WIN32_WINNT=0x0A00", "-DWINVER=0x0A00", *inputs, "-o",target],check=True)
    subprocess.run([target],check=True,timeout=30)
    print("PASS", inputs[0], flush=True)

rows = Path("tests/sources.txt").read_text().splitlines()
with concurrent.futures.ThreadPoolExecutor(5) as pool:
    list(pool.map(run, rows))
print(len(rows), "test executables passed")
