"""Windows 로컬 Release 시험용으로 쿠킹 결과를 복사하고 일회용 키로 서명한다."""

import argparse
from pathlib import Path
import re
import secrets
import shutil
import subprocess
import tempfile


def sign_local(commandlet):
    program = Path(__file__).resolve().parents[1]
    saved = program / "Station" / "Saved"
    source = saved / "Cooked" / "Windows"
    manifest = source / "CookedManifest.rman"
    if not manifest.is_file():
        raise FileNotFoundError(manifest)

    def run(*args):
        subprocess.run([commandlet, "content-sign", *args], check=True)

    destination = saved / "Release" / "Windows"
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as keys, tempfile.TemporaryDirectory(
        dir=destination.parent
    ) as staging:
        password = Path(keys) / "password"
        password.write_text(secrets.token_hex(32), encoding="ascii")
        private = Path(keys) / "private"
        public = Path(keys) / "public"
        run("keygen", private, public, "--password-file", password)
        key = public.read_text(encoding="ascii").strip()
        if not re.fullmatch(r"[0-9a-fA-F]{32} [0-9a-fA-F]{64}", key):
            raise ValueError("Invalid public key")

        ready = Path(staging) / "Windows"
        shutil.copytree(source, ready, ignore=shutil.ignore_patterns(".staging", "*.rsig"))
        envelope = ready / "CookedManifest.rsig"
        scope = ["--product", "Breakwater", "--channel", "local"]
        run("sign", ready / manifest.name, envelope, "--key", private,
            "--password-file", password, "--version", "1", *scope)
        run("verify", envelope, "--trust", public, "--minimum-version", "1", *scope)

        header = program / "Private" / "LocalContentKey.h"
        pending = Path(staging) / header.name
        pending.write_text(f'#define BREAKWATER_LOCAL_CONTENT_KEY "{key}"\n', encoding="ascii")
        previous = Path(staging) / "previous"
        if destination.exists():
            destination.rename(previous)
        try:
            ready.rename(destination)
            pending.replace(header)
        except OSError:
            if destination.exists():
                destination.rename(ready)
            if previous.exists():
                previous.rename(destination)
            raise


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("commandlet", type=Path)
    sign_local(parser.parse_args().commandlet.resolve(strict=True))
