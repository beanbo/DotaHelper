"""Run regression checks using disposable resources, credentials, ports and user profiles."""

import argparse
import concurrent.futures
import contextlib
import http.client
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def require(condition, label):
    if not condition:
        raise AssertionError(label)
    print("PASS", label, flush=True)


def call(port, route, payload=None, method=None, **headers):
    with contextlib.closing(
        http.client.HTTPConnection("127.0.0.1", port, timeout=12)
    ) as conn:
        body = None if payload is None else json.dumps(payload)
        if body is not None:
            headers.setdefault("Content-Type", "application/json")
        conn.request(
            method or ("POST" if body is not None else "GET"), route, body, headers
        )
        reply = conn.getresponse()
        data = reply.read()
        return reply.status, json.loads(data) if "application/json" in reply.getheader(
            "Content-Type", ""
        ) else data


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def wait_ready(port, proc):
    for _ in range(150):
        if proc.poll() is not None:
            raise RuntimeError(f"server exited with {proc.returncode}")
        try:
            status, data = call(port, "/api/health")
            if status == 200 and data["vision_ready"]:
                return data
        except OSError:
            pass
        time.sleep(0.1)
    raise RuntimeError("server failed to load vision")


def run_server(fixture, profile, browser, gui=False, sample=None, webkit=None):
    port = free_port()
    home = profile / "DotaHelper"
    home.mkdir(parents=True, exist_ok=True)
    (home / "settings.json").write_text(
        json.dumps(
            {
                "host": "127.0.0.1",
                "auto_check_updates": False,
                "live_watch": False,
                "hotkey": "Ctrl+Alt+Shift+F23",
                "openai_key_protected": "",
            }
        )
    )
    env = dict(os.environ, LOCALAPPDATA=str(profile))
    proc = subprocess.Popen(
        [
            str(fixture / "DotaHelper.exe"),
            "--minimized" if gui else "--headless",
            "--port",
            str(port),
        ],
        env=env,
        creationflags=subprocess.CREATE_NO_WINDOW,
        cwd=fixture,
    )
    try:
        boot = wait_ready(port, proc)
        require(
            boot["db_ready"] and len(call(port, "/api/bootstrap")[1]["heroes"]) == 31,
            "R22 initialized database published before reads",
        )
        if gui:
            require(
                call(port, "/api/settings", {"hotkey": "Ctrl+Alt+Shift+F24"})[0] == 200,
                "remote hotkey update accepted",
            )
            for _ in range(60):
                hk = call(port, "/api/settings")[1]["hotkey"]
                if hk["active"] and hk["hotkey"].endswith("F24"):
                    break
                time.sleep(0.05)
            require(
                hk["active"] and hk["hotkey"].endswith("F24"),
                "R41 actual Win32 re-registration",
            )
        else:
            require(
                not boot["hotkey"]["active"], "R41 headless reports unregistered hotkey"
            )
            require(
                call(port, "/api/update/install", {})[0] == 404,
                "R01 HTTP installer route absent",
            )
            require(
                call(port, "/api/settings", {"openai_api_key": "fixture-only"})[0]
                == 403,
                "R06 secret changes limited to desktop",
            )
            require(
                call(port, "/api/db/rebuild", {})[0] == 404
                and "btnRebuildDb"
                not in (fixture / "web/index.html").read_text(encoding="utf-8"),
                "R36 installer and HUD agree on available actions",
            )
            require(
                call(port, "/api/state", {"hero_id": "axe"})[0] == 200,
                "manual hero selected",
            )
            status, before = call(port, "/api/bootstrap")
            require(
                call(port, "/api/state", {"difficulty": "bad"})[0] == 400
                and call(port, "/api/bootstrap")[1]["state"] == before["state"],
                "R26 invalid field leaves state intact",
            )
            with contextlib.closing(
                http.client.HTTPConnection("127.0.0.1", port, timeout=4)
            ) as conn:
                conn.request(
                    "POST",
                    "/api/state/reset",
                    body="{",
                    headers={"Content-Type": "application/json"},
                )
                require(
                    conn.getresponse().status == 400
                    and call(port, "/api/bootstrap")[1]["state"] == before["state"],
                    "R26 invalid JSON cannot reset state",
                )

            def member(field, item):
                return call(
                    port,
                    "/api/state/member",
                    {"field": field, "id": item, "enabled": True},
                )[0]

            with concurrent.futures.ThreadPoolExecutor(4) as pool:
                codes = list(
                    pool.map(
                        lambda item: member("skill_augment_boosts", item),
                        ("Q", "W", "E", "R"),
                    )
                )
                nodes = list(
                    pool.map(
                        lambda node: call(
                            port,
                            "/api/meta/progress",
                            {"node_id": node, "enabled": True},
                        )[0],
                        ("spell_amp_1", "attack_damage_2"),
                    )
                )
            conflict, _ = call(
                port,
                "/api/meta/progress",
                {"unlocked_nodes": [], "expected_unlocked": []},
            )
            require(conflict == 409, "R32 stale bulk replacement rejected")
            state = call(port, "/api/bootstrap")[1]["state"]
            unlocked = set(call(port, "/api/meta/tree")[1]["unlocked_nodes"])
            require(
                codes == [200] * 4
                and set(state["skill_augment_boosts"]) == set("QWER")
                and nodes == [200, 200]
                and {"spell_amp_1", "attack_damage_2"} <= unlocked,
                "R32 concurrent independent updates preserved",
            )
            member("wishlist_items", "item_ogre_axe")
            target = call(port, "/api/bootstrap")[1]["state"]["target_build"]
            require(
                target[0]["id"] == "item_ogre_axe",
                "R39 wishlist immediately recomputes build",
            )
            strategy = {
                "strategy_name": "fixture",
                "wishlist_items": ["item_heart"],
                "hero_id": "axe",
            }
            require(
                call(port, "/api/state/apply-strategy", strategy)[1]["state"][
                    "target_build"
                ][0]["id"]
                == "item_heart",
                "R39 strategy immediately recomputes build",
            )
            ps = call(port, "/api/desktop/status")[1]["port_status"]
            require(
                ps["listening"]
                and not ps["open"]
                and ps["bind_error"] == 0
                and "firewall_allows" in ps,
                "R42 loopback listener distinguished from firewall state",
            )
            if browser:
                subprocess.run(
                    ["node", str(ROOT / "tests/hud_checks.cjs"), browser, str(port)],
                    check=True,
                    cwd=ROOT,
                    env=dict(os.environ, DH_SAMPLE_FILE=str(sample or "")),
                    timeout=115,
                )
            if webkit:
                subprocess.run(
                    ["node", str(ROOT / "tests/hud_safari_checks.cjs"), webkit, str(port)],
                    check=True,
                    cwd=ROOT,
                    timeout=100,
                )
        # An idle normal client may still be connected while the owner quits.
        with socket.create_connection(("127.0.0.1", port), timeout=4):
            status, _ = call(port, "/api/desktop/quit", {})
            require(
                status == 200 and proc.wait(timeout=18) == 0,
                (
                    "R21 Win32 workers join"
                    if gui
                    else "R20/R53 headless exits with an active client"
                ),
            )
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=10)


def main():
    from tools.prepare_bundle import prepare
    from tools.vpk_kv import read_vpk_files

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--browser", help="path to playwright-core for mobile Chrome UI checks"
    )
    parser.add_argument(
        "--webkit", help="path to playwright-core with WebKit for Safari UI checks"
    )
    parser.add_argument(
        "--scans", type=Path, help="optional directory of saved game JPEGs"
    )
    parser.add_argument("--skip-build", action="store_true")
    args = parser.parse_args()
    checks = ROOT / "build/review-checks/cmake"
    msvc = str(ROOT / "native/tools/msvc.cmd")
    if not args.skip_build:
        subprocess.run(
            [
                msvc,
                "cmake",
                "-S",
                str(ROOT / "native"),
                "-B",
                str(checks),
                "-G",
                "Ninja",
                "-DCMAKE_BUILD_TYPE=Release",
                "-DDH_BUILD_CHECKS=ON",
            ],
            check=True,
        )
        subprocess.run([msvc, "cmake", "--build", str(checks)], check=True)
    bundle = prepare(ensure=True)
    with tempfile.TemporaryDirectory(prefix="dh-check-", dir=checks.parent) as temp:
        fixture = Path(temp)
        for name in ("DotaHelper.exe", "DotaHelperChecks.exe"):
            shutil.copyfile(checks / name, fixture / name)
        shutil.copytree(bundle, fixture / "data")
        shutil.copytree(ROOT / "web", fixture / "web")
        shutil.copytree(ROOT / "assets", fixture / "assets")
        (fixture / ".review-fixture").touch()
        profile = fixture / "native-profile"
        profile.mkdir()
        (profile / "DotaHelper/icons").mkdir(parents=True)
        (profile / "DotaHelper/icons/old.png").write_bytes(b"old")
        (profile / "DotaHelper/dark_carnival_db.json").write_text("{}")
        (profile / "DotaHelper/meta_rules.json").write_text("{}")
        argv = [str(fixture / "DotaHelperChecks.exe"), str(profile)]
        if args.scans:
            argv.append(str(args.scans.resolve()))
        subprocess.run(argv, check=True)
        require(
            (profile / "DotaHelper/dark_carnival_db.json").read_text() == "{}",
            "R33 stale user overrides left intact and ignored",
        )
        payload = b"embedded resource"
        tree = (
            b"txt\0 \0asset\0"
            + struct.pack(
                "<IHHIIH", zlib.crc32(payload), 0, 0x7FFF, 0, len(payload), 0xFFFF
            )
            + b"\0\0\0"
        )
        for version in (1, 2):
            archive = fixture / "example_dir.vpk"
            archive.write_bytes(
                struct.pack("<III", 0x55AA1234, version, len(tree))
                + (bytes(16) if version == 2 else b"")
                + tree
                + payload
            )
            require(
                read_vpk_files(str(archive), ["asset.txt"])["asset.txt"] == payload,
                f"R46 VPK {version} inline data",
            )
        run_server(
            fixture,
            fixture / "server-profile",
            args.browser,
            sample=next(iter(sorted(args.scans.glob("*.jpg"))), None)
            if args.scans
            else None,
            webkit=args.webkit,
        )
        run_server(fixture, fixture / "gui-profile", None, gui=True)
        # The OS reserves an ephemeral port while a second isolated server tries to bind it.
        with socket.socket() as busy:
            busy.bind(("127.0.0.1", 0))
            busy.listen()
            p = subprocess.run(
                [
                    str(fixture / "DotaHelper.exe"),
                    "--headless",
                    "--port",
                    str(busy.getsockname()[1]),
                ],
                env=dict(os.environ, LOCALAPPDATA=str(fixture / "server-profile")),
                timeout=10,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
            require(p.returncode != 0, "R42/R53 occupied listener fails cleanly")
    print("Review checks completed", flush=True)


if __name__ == "__main__":
    main()
