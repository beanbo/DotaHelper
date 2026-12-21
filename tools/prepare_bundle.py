"""Build, validate, and atomically publish a complete Dark Carnival data snapshot."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import tempfile
from uuid import uuid4

from ._paths import DATA_DIR, DEFAULT_DOTA_PATH, ROOT_DIR
from .extract_db import write_database, write_dota_items_database, steam_build_id
from .extract_icons import extract_all_icons, extract_dota_item_icons, build_splashy_stats_atlas

BUNDLES = ROOT_DIR / "build" / "game-bundles"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def replace_bytes(path, data):
    temporary = path.with_name(path.name + "." + uuid4().hex + ".tmp")
    try:
        temporary.write_bytes(data)
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def validate(folder):
    db = json.loads((folder / "dark_carnival_db.json").read_text(encoding="utf-8"))
    counts = db["meta"]["counts"]
    expected = {key: len(db[key]) for key in ("heroes", "items", "souvenirs", "tarots")}
    expected["antiques"] = sum(i["is_antique"] for i in db["items"].values())
    expected["blessings"] = len(db["blessings"]["nodes"])
    if counts != expected or min(counts.values()) <= 0 or expected["blessings"] != 64:
        raise ValueError("Incomplete game database")
    for group in ("items", "heroes", "souvenirs"):
        for record in db[group].values():
            for obj in [record, *record.get("abilities", []), *record.get("augment_abilities", [])]:
                icon = obj["cdn_image"]
                if not icon.startswith("/icons/") or not (folder / icon[1:]).is_file():
                    raise ValueError(f"Missing icon for {obj['id']}")
            for variant in (record.get("recipe") or {}).get("variants", []):
                if any(key not in db["items"] for key in variant):
                    raise ValueError(f"Incomplete recipe for {record['id']}")
    if (folder / "gold_digits.bin").stat().st_size != 7680 or (
        folder / "splashy_stats.bin"
    ).stat().st_size != 4 * 12 * 156 * 16 * 4:
        raise ValueError("Incomplete OCR atlas")
    atlas = json.loads((folder / "shop_affixes.json").read_text(encoding="utf-8"))
    rules = json.loads((folder / "meta_rules.json").read_text(encoding="utf-8"))
    for req_state in ("item_treads_of_ermacor__int.png", "item_power_treads__int.png", "item_dc_vambrace__int.png"):
        if not (folder / "icons" / "item_states" / req_state).is_file():
            raise ValueError(f"Missing toggleable item state icon {req_state}")
    for hid, hero in db["heroes"].items():
        if not (folder / "icons" / "hero_mini" / f"{hid}.png").is_file():
            raise ValueError(f"Missing hero mini-icon for {hid}")
        if not any(a["id"] in atlas for a in hero["abilities"] + hero["augment_abilities"]):
            raise ValueError(f"No shop effect labels for {hid}")
        core = rules["curated_pve_cores"][hid]
        pool = set(hero["pool_items"] + hero["pool_antiques"])
        forbidden = {*rules["default_trash_items"], "item_aghanims_shard"}
        if (len(core) != 6 or len(set(core)) != 6 or not set(core) <= pool - forbidden
                or len(set(core).intersection(rules["boot_items"])) > 1):
            raise ValueError(f"Unusable six-slot build for {hid}")
        picks = rules["hero_s_tier_souvenirs"][hid]
        available = set(hero["pool_souvenirs"] + hero["pool_flex_souvenirs"])
        if not picks or len(picks) != len(set(picks)) or not set(picks) <= available:
            raise ValueError(f"Invalid souvenir priorities for {hid}")
    for group in (
        "tank_priority_items",
        "dps_priority_items",
        "survival_core_items",
        "glass_cannon_early_traps",
        "item_build_axes",
    ):
        invalid = set(rules[group]) - db["items"].keys()
        if invalid:
            raise ValueError(f"{group} references missing items: {sorted(invalid)}")
    if set(rules["meta_recommended_order"]) != db["blessings"]["nodes"].keys():
        raise ValueError("Meta order differs from in-game node IDs")
    dota_items_path = folder / "dota_items.json"
    if not dota_items_path.is_file():
        raise ValueError("Missing dota_items.json")
    dota_items = json.loads(dota_items_path.read_text(encoding="utf-8"))
    if len(dota_items.get("items", {})) < 180 or "item_recipe" not in dota_items.get("items", {}):
        raise ValueError("Incomplete normal Dota 2 item catalog")
    for iid, rec in dota_items["items"].items():
        icon = rec.get("cdn_image", "")
        if not icon.startswith("/icons/") or not (folder / icon[1:]).is_file():
            raise ValueError(f"Missing normal Dota icon for {iid}: {icon}")
    return db


def prepare(dota=DEFAULT_DOTA_PATH, ensure=False, export=False):
    base = Path(dota)
    build = steam_build_id(base)
    inputs = [
        DATA_DIR / n
        for n in ("meta_rules.json", "gold_digits.bin", "ru_translations.json")
    ]
    inputs.extend(sorted((ROOT_DIR / "tools").glob("*.py")))
    fingerprint = hashlib.sha256(
        (build + "".join(digest(p) for p in inputs)).encode()
    ).hexdigest()
    BUNDLES.mkdir(parents=True, exist_ok=True)
    pointer = BUNDLES / "current.txt"
    if ensure and pointer.is_file():
        name = pointer.read_text().strip()
        if len(name) == 64 and all(c in "0123456789abcdef" for c in name):
            previous = BUNDLES / name
            manifest_path = previous / "manifest.json"
            if manifest_path.is_file() and digest(manifest_path) == name:
                manifest = json.loads(manifest_path.read_text())
                if manifest["inputs"] == fingerprint and all(
                    (previous / f).is_file() and digest(previous / f) == h
                    for f, h in manifest["files"].items()
                ):
                    if export:
                        for file in ("dark_carnival_db.json", "dota_items.json", "splashy_stats.bin"):
                            replace_bytes(DATA_DIR / file, (previous / file).read_bytes())
                    return previous
    with tempfile.TemporaryDirectory(dir=BUNDLES, prefix="stage-") as work:
        stage = Path(work) / "data"
        stage.mkdir()
        for name in ("meta_rules.json", "gold_digits.bin"):
            shutil.copyfile(DATA_DIR / name, stage / name)
        db_path = stage / "dark_carnival_db.json"
        write_database(str(base), db_path, shop_atlas=stage / "shop_affixes.json")
        result = extract_all_icons(str(base), db_path, stage / "icons")
        if (
            result["missing_count"]
            or result["decode_errors"]
            or result["counts"]["events"] < 35
            or result["counts"].get("sideshows", 0) < 6
            or result["counts"].get("hero_mini", 0) < len(json.loads(db_path.read_text(encoding="utf-8")).get("heroes", {}))
        ):
            raise ValueError(f"Incomplete icon extraction: {result}")
        dota_items_path = stage / "dota_items.json"
        write_dota_items_database(str(base), dota_items_path)
        dota_ico = extract_dota_item_icons(str(base), dota_items_path, stage / "icons")
        if dota_ico["missing_count"] or dota_ico["decode_errors"]:
            raise ValueError(f"Incomplete normal Dota icon extraction: {dota_ico}")
        if not build_splashy_stats_atlas(str(base), stage / "splashy_stats.bin"):
            raise ValueError("Missing game font for Splashy OCR")
        validate(stage)
        files = {
            f.relative_to(stage).as_posix(): digest(f)
            for f in sorted(stage.rglob("*"))
            if f.is_file()
        }
        manifest = json.dumps(
            {"steam_build_id": build, "inputs": fingerprint, "files": files},
            sort_keys=True,
        ).encode()
        name = hashlib.sha256(manifest).hexdigest()
        (stage / "manifest.json").write_bytes(manifest)
        target = BUNDLES / name
        if not target.exists():
            try:
                os.rename(stage, target)
            except FileExistsError:
                if (target / "manifest.json").read_bytes() != manifest:
                    raise
        if export:
            for file in ("dark_carnival_db.json", "dota_items.json", "splashy_stats.bin"):
                replace_bytes(DATA_DIR / file, (target / file).read_bytes())
        replace_bytes(pointer, (name + "\n").encode())
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ensure", action="store_true")
    parser.add_argument("--export-snapshot", action="store_true")
    args = parser.parse_args()
    print(prepare(ensure=args.ensure, export=args.export_snapshot))


if __name__ == "__main__":
    main()
