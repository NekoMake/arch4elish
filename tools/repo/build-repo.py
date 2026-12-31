#!/usr/bin/env python3
"""Check, sign, and publish the arch4elish [elish] pacman repository.

Subcommands:
  check    Verify every allowlisted package exists in the kupfer package cache
           at the version declared by its PKGBUILD.
  build    Sign packages, run repo-add --sign --include-sigs, and create an
           upload/ directory with regular elish.db/elish.files files,
           elish-migrate.sh and SHA256SUMS. Nothing is published to GitHub by
           this subcommand.
  publish  Create an immutable GitHub Release (elish-repo-*) from upload/.
           Refuses to overwrite an existing release/tag.

The signing key fingerprint is read from the trusted keyring file shipped by
elish-keyring, so the repo signer and device trust root cannot drift apart.
"""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
PKGBUILDS = ROOT / "pkgbuilds"
ALLOWLIST = Path(__file__).with_name("packages.txt")
CACHE_PACKAGES = Path.home() / ".cache/kupfer/packages/aarch64"
TRUSTED = ROOT / "pkgbuilds/main/elish-keyring/elish-trusted"
DEFAULT_OUT = ROOT / "artifacts/elish-repo"
TAG_RE = re.compile(r"^elish-repo-[A-Za-z0-9._-]+$")


def run(cmd: list[str], *, cwd: Path | None = None, env: dict | None = None,
        check: bool = True, capture: bool = False) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        env=env,
        check=check,
        text=True,
        capture_output=capture,
    )


def read_allowlist() -> list[str]:
    result = []
    for raw in ALLOWLIST.read_text().splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        path = PKGBUILDS / line
        if not (path / "PKGBUILD").is_file():
            raise SystemExit(f"allowlist entry has no PKGBUILD: {line}")
        result.append(line)
    if not result:
        raise SystemExit("package allowlist is empty")
    return result


def srcinfo(path: str) -> dict:
    pkgdir = PKGBUILDS / path
    result = run(
        ["makepkg", "--printsrcinfo"],
        cwd=pkgdir,
        env={**os.environ, "LC_ALL": "C"},
        capture=True,
    )
    info: dict = {"pkgname": [], "arch": []}
    for line in result.stdout.splitlines():
        line = line.strip()
        if " = " not in line:
            continue
        key, value = line.split(" = ", 1)
        if key in ("pkgname", "arch"):
            info[key].append(value)
        elif key in ("pkgbase", "pkgver", "pkgrel", "epoch"):
            info[key] = value
    if not info.get("pkgname"):
        raise SystemExit(f"could not parse pkgname from {path}/PKGBUILD")
    return info


def expected_packages() -> list[dict]:
    packages = []
    for path in read_allowlist():
        info = srcinfo(path)
        epoch = info.get("epoch")
        fullver = f"{epoch}:{info['pkgver']}-{info['pkgrel']}" if epoch else f"{info['pkgver']}-{info['pkgrel']}"
        for name in info["pkgname"]:
            packages.append({
                "pkgbase": info.get("pkgbase", info["pkgname"][0]),
                "path": path,
                "name": name,
                "version": fullver,
            })
    return packages


def package_cache_dir(entry: dict) -> Path:
    return CACHE_PACKAGES / entry["path"].split("/", 1)[0]


def find_package(entry: dict) -> Path | None:
    repo_dir = package_cache_dir(entry)
    if not repo_dir.is_dir():
        return None
    matches = []
    for candidate in repo_dir.iterdir():
        if not candidate.is_file():
            continue
        if candidate.name.startswith(f"{entry['name']}-{entry['version']}-") and ".pkg.tar." in candidate.name:
            matches.append(candidate)
    if not matches:
        return None
    return sorted(matches)[-1]


def cmd_check(_args) -> int:
    missing = []
    rows = []
    for entry in expected_packages():
        pkg = find_package(entry)
        if pkg is None:
            missing.append(entry)
            rows.append((entry["name"], entry["version"], "MISSING"))
        else:
            rows.append((entry["name"], entry["version"], pkg.name))
    width = max(len(r[0]) for r in rows)
    for name, version, status in rows:
        print(f"{name:<{width}}  {version:<28}  {status}")
    if missing:
        print("\nmissing cached packages; build them first:", file=sys.stderr)
        for entry in missing:
            print(f"  {entry['path']}  ({entry['name']} {entry['version']})", file=sys.stderr)
        return 1
    print(f"\n{len(rows)} allowlisted packages present in cache")
    return 0


def signing_key() -> str:
    if not TRUSTED.is_file():
        raise SystemExit(f"missing trusted keyring file: {TRUSTED}")
    lines = [line.strip() for line in TRUSTED.read_text().splitlines() if line.strip()]
    if not lines:
        raise SystemExit(f"empty trusted keyring file: {TRUSTED}")
    fpr = lines[0].split(":", 1)[0]
    result = run(["gpg", "--batch", "--list-secret-keys", fpr], check=False, capture=True)
    if result.returncode != 0:
        raise SystemExit(
            f"secret signing key {fpr} is not available in the local GnuPG keyring"
        )
    return fpr


def sha256sums(directory: Path) -> None:
    lines = []
    for path in sorted(directory.iterdir()):
        if not path.is_file() or path.name == "SHA256SUMS":
            continue
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        lines.append(f"{digest}  {path.name}\n")
    (directory / "SHA256SUMS").write_text("".join(lines))


def cmd_build(args) -> int:
    entries = expected_packages()
    key = args.key or signing_key()
    out = Path(args.out).resolve()
    if out.exists():
        if not args.force:
            raise SystemExit(f"{out} exists; pass --force to rebuild it")
        shutil.rmtree(out)
    repo_dir = out / "repo"
    upload_dir = out / "upload"
    repo_dir.mkdir(parents=True)
    upload_dir.mkdir(parents=True)

    package_files: list[Path] = []
    for entry in entries:
        pkg = find_package(entry)
        if pkg is None:
            raise SystemExit(
                f"missing cached package {entry['name']} {entry['version']} "
                f"(pkgbase {entry['path']})"
            )
        dst = repo_dir / pkg.name
        shutil.copy2(pkg, dst)
        sig = repo_dir / f"{pkg.name}.sig"
        run([
            "gpg", "--batch", "--yes", "--local-user", key,
            "--detach-sign", "--output", str(sig), str(dst),
        ])
        run(["gpg", "--batch", "--verify", str(sig), str(dst)])
        package_files.append(dst)

    run([
        "repo-add", "--sign", "--include-sigs", "--key", key,
        "elish.db.tar.gz", *[p.name for p in package_files],
    ], cwd=repo_dir)

    run(["gpg", "--batch", "--verify", "elish.db.tar.gz.sig", "elish.db.tar.gz"], cwd=repo_dir)
    run(["gpg", "--batch", "--verify", "elish.files.tar.gz.sig", "elish.files.tar.gz"], cwd=repo_dir)

    for src, name in (
        ("elish.db.tar.gz", "elish.db"),
        ("elish.db.tar.gz.sig", "elish.db.sig"),
        ("elish.files.tar.gz", "elish.files"),
        ("elish.files.tar.gz.sig", "elish.files.sig"),
    ):
        shutil.copyfile(repo_dir / src, upload_dir / name)

    for pkg in package_files:
        shutil.copyfile(pkg, upload_dir / pkg.name)
        shutil.copyfile(repo_dir / f"{pkg.name}.sig", upload_dir / f"{pkg.name}.sig")

    migration_script = ROOT / "tools/repo/elish-migrate.sh"
    if not migration_script.is_file():
        raise SystemExit(f"missing migration script: {migration_script}")
    migration_dst = upload_dir / migration_script.name
    shutil.copy2(migration_script, migration_dst)
    os.chmod(migration_dst, 0o755)

    sha256sums(upload_dir)
    tag = args.tag or "elish-repo-YYYY.MM.DD"
    print(f"signed repository built at {out}")
    print(f"  packages: {len(package_files)}")
    print(f"  upload:   {upload_dir}")
    print(f"  tag:      {tag}")
    print("verify locally with: sha256sum -c SHA256SUMS")
    return 0


def cmd_publish(args) -> int:
    if not TAG_RE.match(args.tag):
        raise SystemExit(f"invalid immutable release tag: {args.tag}")
    out = Path(args.dir).resolve()
    upload_dir = out / "upload"
    if not upload_dir.is_dir():
        raise SystemExit(f"missing upload directory: {upload_dir}")
    if not (upload_dir / "elish.db").is_file():
        raise SystemExit(f"missing elish.db in {upload_dir}")
    run(["sha256sum", "-c", "SHA256SUMS"], cwd=upload_dir)
    existing = run(["gh", "release", "view", args.tag], check=False, capture=True)
    if existing.returncode == 0:
        raise SystemExit(f"release {args.tag} already exists; release tags are immutable")
    assets = sorted(
        str(path) for path in upload_dir.iterdir() if path.is_file()
    )
    cmd = [
        "gh", "release", "create", args.tag, *assets,
        "--title", args.tag,
        "--notes", f"Signed arch4elish package repository snapshot ({args.tag}).",
        "--latest",
    ]
    if args.dry_run:
        print(" ".join(cmd))
        return 0
    run(cmd)
    print(f"published {args.tag}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check").set_defaults(func=cmd_check)
    build = sub.add_parser("build")
    build.add_argument("--out", default=str(DEFAULT_OUT))
    build.add_argument("--tag", default="")
    build.add_argument("--key", default="")
    build.add_argument("--force", action="store_true")
    build.set_defaults(func=cmd_build)
    publish = sub.add_parser("publish")
    publish.add_argument("--dir", default=str(DEFAULT_OUT))
    publish.add_argument("--tag", required=True)
    publish.add_argument("--dry-run", action="store_true")
    publish.set_defaults(func=cmd_publish)
    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
