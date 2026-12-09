"""GitHub Releases auto-updater for DotaHelper (checks latest release & silently runs Inno Setup installer)."""

from __future__ import annotations

import logging
import os
import re
import subprocess
import tempfile
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import httpx

from .config import APP_NAME, APP_VERSION, GITHUB_REPO, IS_FROZEN

log = logging.getLogger("dota_helper.updater")


def _parse_semver(tag: str) -> tuple[int, ...]:
    nums = [int(x) for x in re.findall(r"\d+", str(tag or ""))]
    while len(nums) < 3:
        nums.append(0)
    return tuple(nums[:3])


def check_for_updates(
    repo: str = GITHUB_REPO,
    current_version: str = APP_VERSION,
) -> dict[str, Any]:
    """Query GitHub Releases API for the latest DotaHelper release."""
    url = f"https://api.github.com/repos/{repo}/releases/latest"
    checked_at = datetime.now(timezone.utc).isoformat()
    base = {
        "available": False,
        "current_version": current_version,
        "latest_version": current_version,
        "release_url": f"https://github.com/{repo}/releases",
        "download_url": None,
        "asset_name": None,
        "asset_size_mb": None,
        "notes": "",
        "is_frozen": IS_FROZEN,
        "checked_at": checked_at,
        "error": None,
    }
    try:
        headers = {
            "Accept": "application/vnd.github+json",
            "User-Agent": f"{APP_NAME}/{current_version}",
        }
        with httpx.Client(timeout=8.0, follow_redirects=True) as client:
            resp = client.get(url, headers=headers)
            if resp.status_code == 404:
                base["error"] = "Релизы на GitHub ещё не опубликованы."
                return base
            resp.raise_for_status()
            data = resp.json()

        tag = str(data.get("tag_name") or "").strip()
        latest_ver = tag.lstrip("vV") or current_version
        available = _parse_semver(latest_ver) > _parse_semver(current_version)

        download_url = None
        asset_name = None
        asset_size_mb = None
        for asset in data.get("assets") or []:
            name = str(asset.get("name") or "")
            if name.lower().endswith(".exe") and ("setup" in name.lower() or "dotahelper" in name.lower()):
                download_url = asset.get("browser_download_url")
                asset_name = name
                sz = int(asset.get("size") or 0)
                asset_size_mb = round(sz / (1024 * 1024), 1) if sz else None
                break

        base.update(
            {
                "available": available,
                "latest_version": latest_ver,
                "release_url": data.get("html_url") or base["release_url"],
                "download_url": download_url,
                "asset_name": asset_name,
                "asset_size_mb": asset_size_mb,
                "notes": (data.get("body") or "").strip()[:1200],
            }
        )
        return base
    except Exception as exc:
        log.warning("Update check failed: %s", exc)
        base["error"] = f"Не удалось проверить обновления: {exc}"
        return base


def download_and_launch_installer(download_url: str, asset_name: str = "DotaHelperSetup.exe") -> Path:
    """Download the verified GitHub Release installer and start silent upgrade."""
    if not download_url or not download_url.startswith("https://github.com/"):
        raise ValueError("Некорректная ссылка на установочник (ожидается https://github.com/...)")

    upd_dir = Path(tempfile.gettempdir()) / "DotaHelperUpdate"
    upd_dir.mkdir(parents=True, exist_ok=True)
    safe_name = re.sub(r"[^a-zA-Z0-9._-]", "_", asset_name or "DotaHelperSetup.exe")
    target = upd_dir / safe_name

    headers = {"User-Agent": f"{APP_NAME}/{APP_VERSION}"}
    with httpx.Client(timeout=180.0, follow_redirects=True) as client:
        with client.stream("GET", download_url, headers=headers) as resp:
            resp.raise_for_status()
            with open(target, "wb") as f:
                for chunk in resp.iter_bytes(chunk_size=131072):
                    if chunk:
                        f.write(chunk)

    if not target.exists() or target.stat().st_size < 1_000_000:
        raise RuntimeError("Загруженный установочник повреждён или неполный.")

    # Launch Inno Setup installer silently to replace files & auto-relaunch DotaHelper
    if os.name == "nt":
        subprocess.Popen(
            [
                str(target),
                "/VERYSILENT",
                "/SUPPRESSMSGBOXES",
                "/NORESTART",
                "/CLOSEAPPLICATIONS",
                "/RESTARTAPPLICATIONS",
            ],
            close_fds=True,
        )
    return target
