#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Update manifest of a build: update.json and its signature update.json.sig.

Zenolith looks for updates by downloading update.json of the newest release in its channel
(<release repository>/releases/latest/download/update.json) together with update.json.sig, a raw
Ed25519 signature of the exact bytes of update.json. The program accepts the manifest only if the
signature matches one of the public keys in packaging/update-signing-keys.txt; the files it then
downloads must match the size and SHA-256 checksum listed here.

    update_manifest.py create --channel <release|nightly> --version <version> --commit <sha>
                              --repo <owner/name> --tag <tag> --dist <dir>
                                           write update.json (stdout) for the AppImages in <dir>
    update_manifest.py sign <update.json> <private key file>
                                           write <update.json>.sig (needs openssl)
    update_manifest.py verify <update.json> [<signature>]
                                           check the signature against the keys of the program
"""
from __future__ import annotations

import base64
import datetime as dt
import hashlib
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KEYS = ROOT / "packaging" / "update-signing-keys.txt"
FORMAT = 1
CHANNELS = ("release", "nightly")
APPIMAGE = re.compile(r"-(x86_64|aarch64)\.AppImage$")
# DER prefix of an Ed25519 public key (SubjectPublicKeyInfo); the raw 32-byte key follows.
ED25519_SPKI_PREFIX = bytes.fromhex("302a300506032b6570032100")


def public_keys() -> list[bytes]:
    keys = []
    for line in KEYS.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            key = base64.b64decode(line, validate=True)
            if len(key) != 32:
                raise SystemExit(f"{KEYS.name}: not an Ed25519 public key: {line}")
            keys.append(key)
    if not keys:
        raise SystemExit(f"{KEYS.name}: no keys")
    return keys


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def create(channel: str, version: str, commit: str, repo: str, tag: str, dist: Path) -> str:
    if channel not in CHANNELS:
        raise SystemExit(f"channel must be one of {', '.join(CHANNELS)}")
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise SystemExit("commit must be a full commit id")
    downloads = f"https://github.com/{repo}/releases/download/{tag}"
    files = {}
    for path in sorted(dist.iterdir()):
        match = APPIMAGE.search(path.name)
        if path.is_file() and match:
            files[f"appimage-{match.group(1)}"] = {
                "name": path.name,
                "url": f"{downloads}/{path.name}",
                "size": path.stat().st_size,
                "sha256": sha256(path),
            }
    if not files:
        raise SystemExit(f"no AppImages in {dist}")
    manifest = {
        "format": FORMAT,
        "channel": channel,
        "version": version,
        "commit": commit,
        "published": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "page": f"https://github.com/{repo}/releases/tag/{tag}",
        "files": files,
    }
    return json.dumps(manifest, indent=2) + "\n"


def openssl(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(["openssl", *args], capture_output=True, text=True)


def sign(manifest: Path, key: Path) -> None:
    result = openssl("pkeyutl", "-sign", "-rawin", "-inkey", str(key), "-in", str(manifest),
                     "-out", f"{manifest}.sig")
    if result.returncode != 0:
        raise SystemExit(f"signing failed: {result.stderr.strip()}")


def verify(manifest: Path, signature: Path) -> bool:
    """True if one of the program's public keys made the signature."""
    with tempfile.TemporaryDirectory() as tmp:
        for index, key in enumerate(public_keys()):
            pem = Path(tmp) / f"key{index}.pem"
            der = base64.encodebytes(ED25519_SPKI_PREFIX + key).decode().strip()
            pem.write_text(f"-----BEGIN PUBLIC KEY-----\n{der}\n-----END PUBLIC KEY-----\n")
            result = openssl("pkeyutl", "-verify", "-pubin", "-inkey", str(pem), "-rawin",
                             "-in", str(manifest), "-sigfile", str(signature))
            if result.returncode == 0:
                print(f"Signature valid (key {index + 1} of packaging/{KEYS.name}).")
                return True
    return False


def main(argv: list[str]) -> int:
    def opt(name: str) -> str:
        if name not in argv:
            raise SystemExit(f"missing {name}\n\n{__doc__}")
        return argv[argv.index(name) + 1]

    command = argv[0] if argv else ""
    if command == "create":
        sys.stdout.write(create(opt("--channel"), opt("--version"), opt("--commit"), opt("--repo"),
                                opt("--tag"), Path(opt("--dist"))))
        return 0
    if command == "sign" and len(argv) == 3:
        sign(Path(argv[1]), Path(argv[2]))
        return 0
    if command == "verify" and len(argv) in (2, 3):
        manifest = Path(argv[1])
        signature = Path(argv[2]) if len(argv) == 3 else Path(f"{manifest}.sig")
        if verify(manifest, signature):
            return 0
        print(f"Signature of {manifest} does not match any key in packaging/{KEYS.name}.", file=sys.stderr)
        return 1
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
