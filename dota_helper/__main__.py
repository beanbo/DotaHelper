"""Entrypoint: python -m dota_helper"""

from __future__ import annotations

import logging
import sys

import uvicorn

from .config import Settings, detect_lan_addresses


def main() -> None:
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
        datefmt="%H:%M:%S",
    )
    settings = Settings.load()
    addresses = detect_lan_addresses(settings.port)

    print("\n" + "=" * 62)
    print("  Dota 2 — Тёмный карнавал / Балаган безумия (AI Helper)")
    print("=" * 62)
    for addr in addresses:
        tag = "Телефон (Wi-Fi)" if addr["kind"] == "lan" else "ПК"
        print(f"  {tag:16s} -> {addr['url']}  ({addr['label']})")
    print(f"  Горячая клавиша  -> {settings.hotkey}")
    print(f"  Модель OpenAI    -> {settings.openai_model} (ключ: {'OK' if settings.openai_api_key else 'НЕ ЗАДАН — введи в Настройках'})")
    print("=" * 62 + "\n")

    uvicorn.run(
        "dota_helper.server:app",
        host=settings.host,
        port=settings.port,
        log_level="info",
        ws="websockets",
    )


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
