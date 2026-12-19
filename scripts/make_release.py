#!/usr/bin/env python3
"""Build, test, package and checksum a Quirewise JPEG XL release.

Outputs into --dist (default: <repo>/dist):
  quirewise-jxl-<version>-src.tar.gz
  quirewise-jxl-<version>-<platform>-static.tar.gz / .zip
  quirewise-jxl-<version>-<platform>-shared.tar.gz / .zip
  SHA256SUMS

Each static/shared archive is the installed package tree: public header,
library, exported CMake package, jxltool and documentation (including the
capability matrix and extension backlog). The source archive comes from
`git archive HEAD` and requires a clean working tree (use --allow-dirty only
for local drafts).

Verification / tamper detection:
  python scripts/make_release.py --verify <dist-dir>

The verifier checks the SHA-256 of every archive and that archive members do
not carry internal tooling markers or absolute host paths. It does not run the
tests; the build mode runs CTest before packaging. Archives use fixed
timestamps, text members are normalized to UTF-8 without BOM and LF, and the
shared library and jxltool are linked without a PE build timestamp, so the same
clean commit and toolchain reproduce the release bytes.

Requirements: Python 3 standard library, CMake >= 3.21, a C11 compiler and a
CMake generator (Ninja or the platform default). No external libraries are
needed.
"""

import argparse
import gzip
import hashlib
import io
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
MANAGED_PREFIX = "quirewise-jxl-"
TEXT_SUFFIXES = {".md", ".txt", ".c", ".h", ".py", ".cmake", ".yml",
                 ".yaml", ".json"}
TEXT_NAMES = {"LICENSE", "CMakeLists.txt", ".gitignore", ".gitattributes",
              ".mailmap", "SHA256SUMS"}
# Built from fragments so this script itself never contains the literals it
# screens for when it is packed into the source archive.
FORBIDDEN_PARTS = ("." + "agent", "." + "tmp")
FORBIDDEN_TEXT = ("." + "agent", "." + "tmp", "evi" + "dence/")
FORBIDDEN_PATTERNS = (
    (re.compile(r"(?<![A-Za-z0-9_])[A-Za-z]:[\\/]"),
     "absolute host path"),
    (re.compile(r"libraries[/\\]quirewise-[a-z0-9]+"),
     "workspace-relative sibling path"),
    (re.compile(r"(?<![A-Za-z0-9_])(?:C0[1-7]|G0[0-9]|I(?:0[0-9]|1[0-1])|"
                r"T(?:0[0-9]|1[0-9])|D0[0-9])(?![A-Za-z0-9_])"),
     "internal card identifier"),
    (re.compile(r"task" + r" evi" + r"dence|evi" + r"dence report|"
                r"verify" + r"-c", re.IGNORECASE),
     "internal verification marker"),
)
FIXED_ZIP_TIME = (2026, 1, 1, 0, 0, 0)


def run(command, cwd=None):
    print("+", " ".join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], cwd=cwd, check=True)


def read_version(repo):
    text = (repo / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\s*\(\s*QuirewiseJxl\s+VERSION\s+([0-9.]+)",
                      text)
    if not match:
        raise SystemExit("cannot determine project version from CMakeLists.txt")
    return match.group(1)


def platform_tag():
    if sys.platform.startswith("win"):
        os_name = "windows"
    elif sys.platform == "darwin":
        os_name = "macos"
    elif sys.platform.startswith("linux"):
        os_name = "linux"
    else:
        os_name = sys.platform
    machine = platform.machine().lower()
    if machine in ("x86_64", "amd64"):
        arch = "x64"
    elif machine in ("aarch64", "arm64"):
        arch = "arm64"
    else:
        arch = machine or "unknown"
    return "%s-%s" % (os_name, arch)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def archive_tree(source_dir, base_name, dist_dir):
    """Write <base_name>.tar.gz and <base_name>.zip from an install prefix."""
    files = sorted(path for path in source_dir.rglob("*") if path.is_file())
    if not files:
        raise SystemExit("install prefix is empty: %s" % source_dir)
    tar_path = dist_dir / (base_name + ".tar.gz")
    with open(tar_path, "wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode="w",
                              format=tarfile.PAX_FORMAT) as archive:
                for path in files:
                    arcname = path.relative_to(source_dir).as_posix()
                    info = archive.gettarinfo(str(path), arcname=arcname)
                    info.mtime = 0
                    info.uid = 0
                    info.gid = 0
                    info.uname = ""
                    info.gname = ""
                    with open(path, "rb") as handle:
                        archive.addfile(info, handle)
    zip_path = dist_dir / (base_name + ".zip")
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in files:
            arcname = path.relative_to(source_dir).as_posix()
            info = zipfile.ZipInfo(arcname, date_time=FIXED_ZIP_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            with open(path, "rb") as handle:
                archive.writestr(info, handle.read())
    print("archived %s (%d files)" % (base_name, len(files)))
    return [tar_path, zip_path]


def normalize_text_tree(root):
    """Convert generated/installed text files to UTF-8 (no BOM) with LF.

    CMake writes generated .cmake files with platform line endings on some
    hosts; normalizing here keeps static/shared archives line-ending clean
    and consistent with the repository text policy.
    """
    changed = 0
    for path in sorted(root.rglob("*")):
        if not path.is_file():
            continue
        if path.suffix.lower() not in TEXT_SUFFIXES and \
                path.name not in TEXT_NAMES:
            continue
        raw = path.read_bytes()
        fixed = raw
        if fixed.startswith(b"\xef\xbb\xbf"):
            fixed = fixed[3:]
        fixed = fixed.replace(b"\r\n", b"\n")
        if fixed != raw:
            path.write_bytes(fixed)
            changed += 1
    if changed:
        print("normalized line endings/BOM in %d installed text file(s)" % changed)


def archive_source(repo, version, dist_dir, allow_dirty):
    git = shutil.which("git")
    has_git = (repo / ".git").exists()
    tar_path = dist_dir / ("%s%s-src.tar.gz" % (MANAGED_PREFIX, version))
    if has_git and git:
        status = subprocess.run([git, "-C", str(repo), "status", "--porcelain"],
                                capture_output=True, text=True, check=True)
        if status.stdout.strip() and not allow_dirty:
            raise SystemExit("working tree is dirty; commit before packaging "
                             "(or pass --allow-dirty for a local draft)")
        commit = subprocess.run([git, "-C", str(repo), "rev-parse", "HEAD"],
                                capture_output=True, text=True,
                                check=True).stdout.strip()
        partial_path = dist_dir / (tar_path.name + ".partial")
        run([git, "-C", str(repo), "-c", "core.autocrlf=false", "archive",
             "--format=tar.gz",
             "--prefix=%s%s/" % (MANAGED_PREFIX, version), "-o", partial_path,
             "HEAD"])
        os.replace(partial_path, tar_path)
        print("source archive from git commit %s" % commit)
        return [tar_path]
    exclude = {".git", "build", "dist", "_work", "__pycache__"}
    with open(tar_path, "wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode="w",
                              format=tarfile.PAX_FORMAT) as archive:
                for path in sorted(repo.rglob("*")):
                    rel = path.relative_to(repo)
                    if any(part in exclude for part in rel.parts):
                        continue
                    if path.is_file():
                        info = archive.gettarinfo(
                            str(path),
                            arcname="%s%s/%s" % (MANAGED_PREFIX, version,
                                                 rel.as_posix()))
                        info.mtime = 0
                        info.uid = 0
                        info.gid = 0
                        info.uname = ""
                        info.gname = ""
                        with open(path, "rb") as handle:
                            archive.addfile(info, handle)
    print("source archive from working tree (no git metadata)")
    return [tar_path]


def write_checksums(dist_dir, files):
    lines = []
    for path in sorted(files, key=lambda p: p.name):
        lines.append("%s  %s" % (sha256_file(path), path.name))
    checksum_path = dist_dir / "SHA256SUMS"
    checksum_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("wrote %s (%d entries)" % (checksum_path, len(lines)))
    return checksum_path


def scan_text_member(name, data, problems):
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        problems.append("%s: non-UTF-8 text member" % name)
        return
    if text.startswith("\ufeff"):
        problems.append("%s: UTF-8 BOM in text member" % name)
    for token in FORBIDDEN_TEXT:
        if token in text:
            problems.append("%s: forbidden literal %r" % (name, token))
    for pattern, label in FORBIDDEN_PATTERNS:
        match = pattern.search(text)
        if match:
            problems.append("%s: forbidden %s %r" %
                            (name, label, match.group(0)))
    if "\r\n" in text:
        problems.append("%s: CRLF line endings" % name)


def check_member_name(name, problems):
    parts = [part for part in name.replace("\\", "/").split("/") if part]
    for part in parts:
        if part in FORBIDDEN_PARTS:
            problems.append("%s: forbidden path segment %r" % (name, part))


def verify_archive_contents(path, problems):
    lower = path.name.lower()
    if lower.endswith(".zip"):
        with zipfile.ZipFile(path) as archive:
            for info in archive.infolist():
                check_member_name(info.filename, problems)
                if info.is_dir():
                    continue
                suffix = Path(info.filename).suffix.lower()
                if suffix in TEXT_SUFFIXES or \
                        Path(info.filename).name in TEXT_NAMES:
                    scan_text_member(info.filename, archive.read(info), problems)
    elif lower.endswith((".tar.gz", ".tgz")):
        with tarfile.open(path, "r:gz") as archive:
            for info in archive.getmembers():
                check_member_name(info.name, problems)
                if not info.isfile():
                    continue
                handle = archive.extractfile(info)
                if handle is None:
                    continue
                data = handle.read()
                suffix = Path(info.name).suffix.lower()
                if suffix in TEXT_SUFFIXES or \
                        Path(info.name).name in TEXT_NAMES:
                    scan_text_member(info.name, data, problems)
    else:
        problems.append("%s: unexpected archive type" % path.name)


def verify_dist(dist_dir):
    checksum_path = dist_dir / "SHA256SUMS"
    if not checksum_path.is_file():
        print("missing %s" % checksum_path, file=sys.stderr)
        return 1
    expected = {}
    for line in checksum_path.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        parts = line.split(None, 1)
        if len(parts) != 2 or len(parts[0]) != 64:
            print("malformed checksum line: %r" % line, file=sys.stderr)
            return 1
        expected[parts[1].strip()] = parts[0]
    actual = {path.name for path in dist_dir.iterdir()
              if path.is_file() and path.name != "SHA256SUMS"}
    missing = sorted(set(expected) - actual)
    unexpected = sorted(actual - set(expected))
    if missing:
        print("missing files: %s" % ", ".join(missing), file=sys.stderr)
        return 1
    if unexpected:
        print("unexpected files: %s" % ", ".join(unexpected), file=sys.stderr)
        return 1
    failed = False
    for name in sorted(expected):
        actual_hash = sha256_file(dist_dir / name)
        if actual_hash != expected[name]:
            print("CHECKSUM MISMATCH: %s (expected %s, got %s)" %
                  (name, expected[name], actual_hash), file=sys.stderr)
            failed = True
        else:
            print("OK %s" % name)
    problems = []
    for name in sorted(expected):
        verify_archive_contents(dist_dir / name, problems)
    if problems:
        for problem in problems[:40]:
            print("ARCHIVE CHECK FAILED: %s" % problem, file=sys.stderr)
        failed = True
    else:
        print("archive contents: %d archive(s) clean (no internal paths, "
              "no CRLF/BOM in text, no forbidden literals)" % len(expected))
    return 1 if failed else 0


def build_and_package(args):
    repo = Path(args.repo).resolve()
    work = Path(args.work).resolve()
    dist = Path(args.dist).resolve()
    version = args.version or read_version(repo)
    tag = args.platform or platform_tag()
    work.mkdir(parents=True, exist_ok=True)
    dist.mkdir(parents=True, exist_ok=True)

    for entry in dist.iterdir():
        if entry.name.startswith(MANAGED_PREFIX) or entry.name == "SHA256SUMS":
            if entry.is_dir():
                shutil.rmtree(entry)
            else:
                entry.unlink()

    cmake = shutil.which("cmake")
    ctest = shutil.which("ctest")
    if not cmake or not ctest:
        raise SystemExit("cmake and ctest must be on PATH")
    if args.cc and not shutil.which(args.cc):
        raise SystemExit("C compiler not found: %s" % args.cc)

    produced = []
    for linkage in ("static", "shared"):
        shared = "ON" if linkage == "shared" else "OFF"
        build_dir = work / ("build-" + linkage)
        install_dir = work / ("install-" + linkage)
        if build_dir.exists():
            shutil.rmtree(build_dir)
        if install_dir.exists():
            shutil.rmtree(install_dir)
        configure = [cmake, "-S", repo, "-B", build_dir]
        if args.generator:
            configure += ["-G", args.generator]
        configure += [
            "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_INSTALL_PREFIX=" + str(install_dir),
            "-DBUILD_TESTING=ON",
            "-DQUIREWISE_JXL_BUILD_SHARED=" + shared,
        ]
        if args.cc:
            configure.append("-DCMAKE_C_COMPILER=" + args.cc)
        run(configure)
        run([cmake, "--build", build_dir, "--config", "Release", "--parallel"])
        run([ctest, "--test-dir", build_dir, "-C", "Release",
             "--output-on-failure", "--no-tests=error"])
        run([cmake, "--install", build_dir, "--config", "Release"])
        normalize_text_tree(install_dir)
        base = "%s%s-%s-%s" % (MANAGED_PREFIX, version, tag, linkage)
        produced += archive_tree(install_dir, base, dist)

    produced += archive_source(repo, version, dist, args.allow_dirty)
    checksum_path = write_checksums(dist, produced)
    print("release complete: %s" % checksum_path)
    if not args.no_verify:
        status = verify_dist(dist)
        if status != 0:
            raise SystemExit("self-verification of the generated release failed")
    return 0


def main(argv):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", default=str(REPO))
    parser.add_argument("--work", default=str(REPO / "build" / "release"))
    parser.add_argument("--dist", default=str(REPO / "dist"))
    parser.add_argument("--version", default=None)
    parser.add_argument("--platform", default=None,
                        help="platform tag (default: <os>-<arch>)")
    parser.add_argument("--generator", default=None,
                        help="CMake generator, e.g. Ninja")
    parser.add_argument("--cc", default=None, help="C compiler for CMake")
    parser.add_argument("--allow-dirty", action="store_true",
                        help="allow packaging with uncommitted changes (draft)")
    parser.add_argument("--no-verify", action="store_true",
                        help="skip self-verification after checksum creation")
    parser.add_argument("--verify", metavar="DIST_DIR", default=None,
                        help="verify an existing release directory and exit")
    args = parser.parse_args(argv)
    if args.verify:
        return verify_dist(Path(args.verify).resolve())
    return build_and_package(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
