"""Build a native Windows ZIP from a checkout. Requires Python 3.10+ and Zig 0.13.0."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src/windows"
DATA = ROOT / "data"
TARGETS = {"x64": "x86_64-windows-gnu", "x86": "x86-windows-gnu"}


def windows_resources(out, version, arch):
    parts = version.split(".")
    if len(parts) != 3 or any(not re.fullmatch(r"0|[1-9][0-9]{0,4}", p) or int(p) > 65535 for p in parts):
        raise ValueError("VERSION must be major.minor.patch with each component between 0 and 65535")
    generated = out / "resources"
    generated.mkdir(parents=True, exist_ok=True)
    manifest = (SOURCE / "app.manifest.in").read_text(encoding="utf-8")
    manifest = manifest.replace("@VERSION@", version).replace("@ARCH@", "amd64" if arch == "x64" else "x86")
    (generated / "app.manifest").write_text(manifest, encoding="utf-8")
    script = (SOURCE / "hanjian.rc.in").read_text(encoding="utf-8")
    script = script.replace("@VERSION_FIELDS@", ", ".join([*parts, "0"])).replace("@VERSION@", version)
    resource = generated / "hanjian.rc"
    resource.write_text(script, encoding="utf-8")
    shutil.copyfile(ROOT / "assets" / "hanjian.ico", generated / "hanjian.ico")
    return resource


def verify_packaged_version(exe, version):
    # FileVersionInfo exposes the same text and numeric metadata used by Windows.
    check = r"""
        $ErrorActionPreference = 'Stop'
        $v = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($env:HANJIAN_TEST_EXE)
        $file = [version]::new($v.FileMajorPart, $v.FileMinorPart, $v.FileBuildPart, $v.FilePrivatePart)
        $product = [version]::new($v.ProductMajorPart, $v.ProductMinorPart, $v.ProductBuildPart, $v.ProductPrivatePart)
        if ($v.ProductName -cne 'HanJian' -or $v.OriginalFilename -cne 'HanJian.exe' -or
            $v.InternalName -cne 'HanJian' -or $v.FileVersion -cne $env:HANJIAN_TEST_VERSION -or
            $v.ProductVersion -cne $env:HANJIAN_TEST_VERSION -or
            $file.ToString() -ne ($env:HANJIAN_TEST_VERSION + '.0') -or $file -ne $product) {
            throw "Incorrect Windows version resource in $env:HANJIAN_TEST_EXE"
        }
    """
    env = {**os.environ, "HANJIAN_TEST_EXE": str(exe), "HANJIAN_TEST_VERSION": version}
    subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", check], check=True, env=env)


def build(arch, zig, test):
    if sys.platform != "win32":
        raise SystemExit("Run the Windows build on Windows so the packaged executable can be tested.")
    compiler = [zig] if zig else [sys.executable, "-m", "ziglang"]
    version = (ROOT / "VERSION").read_text().strip()
    out = ROOT / "build" / f"windows-{arch}"
    package = out / "HanJian"
    package.mkdir(parents=True, exist_ok=True)
    flags = ["cc", "-target", TARGETS[arch], "-std=c11", "-Os", "-s", "-DUNICODE", "-D_UNICODE",
             "-I" + str(SOURCE), "-I" + str(ROOT / "assets")]
    libs = ["-luser32", "-lgdi32", "-lole32"]

    def compile_to(output, *args):
        subprocess.run([*compiler, *flags, *args, "-o", output], cwd=ROOT, check=True)

    exe = package / "HanJian.exe"
    sources = [SOURCE / name for name in ("main.c", "settings.c", "transaction.c", "convert.c")]
    sources.append(windows_resources(out, version, arch))
    compile_to(exe, "-municode", "-Wl,--subsystem,windows", *sources, "-lshell32", *libs)
    files = {"HanJian.dat": DATA / "HanJian.dat", "settings.json": DATA / "settings.default.json",
             "使用说明.txt": ROOT / "docs/windows.txt", "LICENSE": ROOT / "LICENSE", "NOTICE": ROOT / "NOTICE"}
    for license_file in sorted((ROOT / "licenses").glob("*.txt")):
        if license_file.is_file():
            files["licenses/" + license_file.name] = license_file
    for name, src in files.items():
        dst = package / name
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
    subprocess.run([exe, "--self-test"], check=True, timeout=20)

    if test:
        tests = ROOT / "tests/windows"
        test_dir = out / "tests"
        test_dir.mkdir(exist_ok=True)
        shutil.copyfile(DATA / "HanJian.dat", test_dir / "HanJian.dat")
        compile_to(test_dir / "transaction.exe", "-DBENCH_ENGINE", "-UNDEBUG",
                   tests / "transaction_test.c", SOURCE / "convert.c", *libs)
        compile_to(test_dir / "settings.exe", "-UNDEBUG", tests / "settings_verify.c", *libs)
        compile_to(test_dir / "binding.exe", "-DHJ_VERIFY_BINDING", "-UNDEBUG",
                   tests / "settings_verify.c", SOURCE / "settings.c", SOURCE / "transaction.c",
                   SOURCE / "convert.c", "-lshell32", *libs)
        for name in ("transaction", "settings", "binding"):
            subprocess.run([test_dir / (name + ".exe")], cwd=test_dir, check=True, timeout=120)

    dest = ROOT / "dist" / f"HanJian-{version}-Windows-{arch}.zip"
    dest.parent.mkdir(exist_ok=True)
    temp = dest.with_suffix(".tmp")
    with ZipFile(temp, "w", ZIP_DEFLATED, compresslevel=9) as archive:
        for name in sorted(["HanJian.exe", *files]):
            archive.write(package / name, "HanJian/" + name)
    with ZipFile(temp) as archive:
        if archive.testzip() is not None:
            raise RuntimeError("Failed archive integrity check")
        if test:
            with tempfile.TemporaryDirectory(dir=out) as extracted:
                archive.extractall(extracted)
                packed_exe = Path(extracted) / "HanJian" / "HanJian.exe"
                verify_packaged_version(packed_exe, version)
                subprocess.run([packed_exe, "--self-test"], check=True, timeout=20)
    os.replace(temp, dest)
    print(dest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arch", choices=TARGETS, default="x64")
    parser.add_argument("--zig", help="Zig executable (defaults to zig on PATH or the installed ziglang module)")
    parser.add_argument("--test", action="store_true", help="Run clipboard and shortcut regression tests")
    args = parser.parse_args()
    build(args.arch, args.zig or shutil.which("zig"), args.test)
