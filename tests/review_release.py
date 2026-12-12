"""Verify the documented clean-checkout build and staged data publication."""

import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def main():
    from tools import prepare_bundle as bundles
    from tools._paths import DEFAULT_DOTA_PATH
    from tools.extract_db import steam_build_id

    scratch = ROOT / "build/review-checks"
    scratch.mkdir(parents=True, exist_ok=True)
    names = subprocess.check_output(
        ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
        cwd=ROOT,
    ).split(b"\0")
    with tempfile.TemporaryDirectory(dir=scratch, prefix="release-") as directory:
        clean = Path(directory)
        for raw in names:
            if not raw:
                continue
            name = raw.decode()
            dest = clean / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, dest)
        assert (
            not (clean / "data/icons").exists()
            and not (clean / "native/build").exists()
            and not (clean / ".env").exists()
        )
        subprocess.run(
            ["pwsh", "-NoProfile", "-File", "packaging/build.ps1"],
            cwd=clean,
            check=True,
        )
        setup = clean / "dist/installer/DotaHelperSetup.exe"
        assert setup.is_file() and setup.stat().st_size > 1000000
        print(
            "PASS R34 clean native build, validated game data and Inno package",
            flush=True,
        )
        store = clean / "build/game-bundles"
        pointer = store / "current.txt"
        previous = pointer.read_bytes()
        active = store / previous.decode().strip()
        db = bundles.validate(active)
        atlas = (active / "splashy_stats.bin").read_bytes()
        assert len(atlas) == 4 * 12 * 156 * 16 * 4
        bank = len(atlas) // 4
        assert (
            len(
                {
                    hashlib.sha256(atlas[i : i + bank]).digest()
                    for i in range(0, len(atlas), bank)
                }
            )
            == 4
        )
        assert db["meta"]["splashy"] == {
            "plunge": {"gain": 30, "loss": 20},
            "splash": {"gain": 10, "loss": 5},
        }
        print(
            "PASS R19 four distinct complete OCR language banks and signed stat amounts",
            flush=True,
        )
        snapshot = json.loads(
            (ROOT / "data/dark_carnival_db.json").read_text(encoding="utf-8")
        )
        assert db["meta"]["steam_build_id"] == steam_build_id(Path(DEFAULT_DOTA_PATH))
        for key in ("heroes", "items", "souvenirs", "blessings", "tarots"):
            assert snapshot[key] == db[key], key
        print(
            "PASS R47 fresh game contents match checked-in snapshot, Steam build",
            db["meta"]["steam_build_id"],
            flush=True,
        )
        manifest = (active / "manifest.json").read_bytes()
        try:
            with (
                patch.object(bundles, "BUNDLES", store),
                patch.object(
                    bundles,
                    "extract_all_icons",
                    side_effect=OSError("interrupted export"),
                ),
            ):
                bundles.prepare()
        except OSError as err:
            assert str(err) == "interrupted export"
        else:
            raise AssertionError("fault injection did not run")
        assert (
            pointer.read_bytes() == previous
            and (active / "manifest.json").read_bytes() == manifest
        )
        assert all(
            bundles.digest(active / name) == value
            for name, value in json.loads(manifest)["files"].items()
        )
        assert not list(store.glob("stage-*"))
        print(
            "PASS R45 interrupted extraction preserves the previous pointer and every file checksum",
            flush=True,
        )
        program = clean / "native/build/Release/DotaHelper.exe"
        print(
            "Release EXE bytes:",
            program.stat().st_size,
            "Installer bytes:",
            setup.stat().st_size,
            flush=True,
        )
        for file in ("README.md", "README.ru.md", "README.zh-CN.md", "README.zh-TW.md"):
            text = (clean / file).read_text(encoding="utf-8")
            assert (
                "packaging/build.ps1" in text
                and "1280" in text
                and "DwmFlush" in text
                and "DPAPI" in text
                and "100%25%20Safe" not in text
            )
        print(
            "PASS R48 four editions describe benchmark boundaries, capture and actual packaging command",
            flush=True,
        )
        subprocess.run(
            ["pwsh", "-NoProfile", "-File", "native/build.ps1", "-Config", "Debug"],
            cwd=clean,
            check=True,
        )
        shutil.copyfile(setup, scratch / "DotaHelperSetup.exe")
        print(
            "Package SHA256:",
            bundles.digest(scratch / "DotaHelperSetup.exe"),
            flush=True,
        )


if __name__ == "__main__":
    main()
