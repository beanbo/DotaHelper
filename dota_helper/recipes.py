"""Deterministic recipe tree solver, hero pool validator, and fuzzy item/souvenir matcher."""

from __future__ import annotations

import json
import re
from collections import Counter
from difflib import get_close_matches
from pathlib import Path
from typing import Any

from .config import DB_PATH


def _norm(text: str) -> str:
    return re.sub(r"[^a-z0-9а-яё]+", "", text.lower())


class GameDatabase:
    def __init__(self, path: Path = DB_PATH) -> None:
        self.path = path
        self.data: dict[str, Any] = {}
        self._item_lookup: dict[str, str] = {}
        self._souvenir_lookup: dict[str, str] = {}
        self._hero_lookup: dict[str, str] = {}
        self.reload()

    def reload(self) -> None:
        if not self.path.exists():
            raise FileNotFoundError(
                f"Game database not found at {self.path}. Run `python -m dota_helper.extract_db` first."
            )
        self.data = json.loads(self.path.read_text(encoding="utf-8"))
        self._build_indexes()

    @property
    def heroes(self) -> dict[str, dict[str, Any]]:
        return self.data.get("heroes", {})

    @property
    def items(self) -> dict[str, dict[str, Any]]:
        return self.data.get("items", {})

    @property
    def souvenirs(self) -> dict[str, dict[str, Any]]:
        return self.data.get("souvenirs", {})

    @property
    def tarots(self) -> dict[str, dict[str, Any]]:
        return self.data.get("tarots", {})

    @property
    def blessings(self) -> dict[str, Any]:
        return self.data.get("blessings", {"branches": [], "nodes": {}, "hero_unlocks": []})

    @property
    def meta(self) -> dict[str, Any]:
        return self.data.get("meta", {})

    def _build_indexes(self) -> None:
        self._item_lookup.clear()
        self._souvenir_lookup.clear()
        self._hero_lookup.clear()

        for iid, it in self.items.items():
            for cand in (iid, iid.removeprefix("item_"), iid.removeprefix("item_dc_"), it["name_en"], it["name_ru"]):
                k = _norm(cand)
                if k:
                    self._item_lookup.setdefault(k, iid)
        # Common Dota aliases
        aliases = {
            "bkb": "item_black_king_bar",
            "aghs": "item_ultimate_scepter",
            "aghanim": "item_ultimate_scepter",
            "scepter": "item_ultimate_scepter",
            "shard": "item_aghanims_shard",
            "daedalus": "item_greater_crit",
            "crit": "item_greater_crit",
            "gleipnir": "item_gungir",
            "bookofthedead": "item_necronomicon_4",
            "necro4": "item_necronomicon_4",
            "necronomicon4": "item_necronomicon_4",
            "dagon6": "item_dc_devils_will",
            "devilswill": "item_dc_devils_will",
            "treads": "item_power_treads",
            "pt": "item_power_treads",
            "perseverance": "item_pers",
            "octarine": "item_octarine_core",
            "skadi": "item_skadi",
            "ac": "item_assault",
            "shivas": "item_shivas_guard",
            "hex": "item_sheepstick",
            "scytheofvyse": "item_sheepstick",
            "bots": "item_travel_boots",
            "mkb": "item_monkey_king_bar",
            "sny": "item_sange_and_yasha",
            "knys": "item_kaya_and_sange",
            "kns": "item_kaya_and_sange",
            "ynk": "item_yasha_and_kaya",
        }
        for k, iid in aliases.items():
            if iid in self.items:
                self._item_lookup[k] = iid

        for sid, s in self.souvenirs.items():
            for cand in (sid, sid.removeprefix("item_dark_carnival_relic_"), s["name_en"], s["name_ru"]):
                k = _norm(cand)
                if k:
                    self._souvenir_lookup.setdefault(k, sid)

        for hid, h in self.heroes.items():
            for cand in (hid, h["npc_name"], h["name_en"], h["name_ru"]):
                k = _norm(cand)
                if k:
                    self._hero_lookup.setdefault(k, hid)

    def match_item_id(self, query: str) -> str | None:
        if not query:
            return None
        if query in self.items:
            return query
        k = _norm(query)
        if not k:
            return None
        if k in self._item_lookup:
            return self._item_lookup[k]
        close = get_close_matches(k, self._item_lookup.keys(), n=1, cutoff=0.78)
        return self._item_lookup[close[0]] if close else None

    def match_souvenir_id(self, query: str) -> str | None:
        if not query:
            return None
        if query in self.souvenirs:
            return query
        k = _norm(query)
        if not k:
            return None
        if k in self._souvenir_lookup:
            return self._souvenir_lookup[k]
        close = get_close_matches(k, self._souvenir_lookup.keys(), n=1, cutoff=0.76)
        return self._souvenir_lookup[close[0]] if close else None

    def match_hero_id(self, query: str) -> str | None:
        if not query:
            return None
        if query in self.heroes:
            return query
        k = _norm(query)
        if not k:
            return None
        if k in self._hero_lookup:
            return self._hero_lookup[k]
        close = get_close_matches(k, self._hero_lookup.keys(), n=1, cutoff=0.75)
        return self._hero_lookup[close[0]] if close else None

    def item_name(self, item_id: str, lang: str = "ru") -> str:
        it = self.items.get(item_id)
        if not it:
            return item_id
        return it["name_ru"] if lang == "ru" else it["name_en"]

    def souvenir_name(self, souv_id: str, lang: str = "ru") -> str:
        s = self.souvenirs.get(souv_id)
        if not s:
            return souv_id
        return s["name_ru"] if lang == "ru" else s["name_en"]

    def get_hero_pool_sets(self, hero_id: str | None) -> dict[str, set[str]]:
        if not hero_id or hero_id not in self.heroes:
            return {"items": set(), "antiques": set(), "souvenirs": set(), "flex_souvenirs": set()}
        h = self.heroes[hero_id]
        return {
            "items": set(h.get("pool_items", [])),
            "antiques": set(h.get("pool_antiques", [])),
            "souvenirs": set(h.get("pool_souvenirs", [])),
            "flex_souvenirs": set(h.get("pool_flex_souvenirs", [])),
        }

    def _expand_needed(
        self,
        item_id: str,
        inv_counter: Counter[str],
        depth: int = 0,
    ) -> dict[str, Any]:
        """Recursively compute remaining cost, owned components, and watchlist items for item_id."""
        it = self.items.get(item_id)
        if not it:
            return {
                "owned": False,
                "remaining_cost": 0,
                "total_cost": 0,
                "missing_components": [],
                "watch_ids": set(),
                "direct_steps": [],
            }

        total_cost = max(it.get("total_cost", 0), it.get("cost", 0), 1)
        if inv_counter[item_id] > 0:
            inv_counter[item_id] -= 1
            return {
                "owned": True,
                "remaining_cost": 0,
                "total_cost": total_cost,
                "missing_components": [],
                "watch_ids": set(),
                "direct_steps": [],
            }

        rec = it.get("recipe")
        if not rec or not rec.get("variants") or depth > 6:
            return {
                "owned": False,
                "remaining_cost": it.get("total_cost") or it.get("cost", 0),
                "total_cost": total_cost,
                "missing_components": [item_id],
                "watch_ids": {item_id},
                "direct_steps": [],
            }

        # Pick the variant that requires the least remaining gold given current inventory
        best_res: dict[str, Any] | None = None
        best_counter: Counter[str] | None = None

        for variant in rec["variants"]:
            trial_inv = inv_counter.copy()
            rem_cost = rec.get("recipe_cost", 0)
            missing: list[str] = []
            watch: set[str] = {item_id}
            direct_steps: list[dict[str, Any]] = []
            for comp_id in variant:
                sub = self._expand_needed(comp_id, trial_inv, depth + 1)
                rem_cost += sub["remaining_cost"]
                missing.extend(sub["missing_components"])
                if not sub["owned"]:
                    watch.add(comp_id)
                    watch.update(sub["watch_ids"])
                comp_obj = self.items.get(comp_id, {})
                direct_steps.append(
                    {
                        "id": comp_id,
                        "name_ru": comp_obj.get("name_ru", comp_id),
                        "name_en": comp_obj.get("name_en", comp_id),
                        "cost": comp_obj.get("total_cost", comp_obj.get("cost", 0)),
                        "owned": sub["owned"],
                        "is_antique": comp_obj.get("is_antique", False),
                    }
                )
            cand = {
                "owned": False,
                "remaining_cost": rem_cost,
                "total_cost": total_cost,
                "recipe_cost": rec.get("recipe_cost", 0),
                "missing_components": missing,
                "watch_ids": watch,
                "direct_steps": direct_steps,
            }
            if best_res is None or cand["remaining_cost"] < best_res["remaining_cost"]:
                best_res = cand
                best_counter = trial_inv

        assert best_res is not None and best_counter is not None
        inv_counter.clear()
        inv_counter.update(best_counter)
        return best_res

    def compute_wishlist_plan(
        self,
        wishlist_items: list[str],
        inventory: list[str],
        hero_id: str | None = None,
    ) -> dict[str, Any]:
        """Compute per-target crafting progress and unified component shopping list."""
        pools = self.get_hero_pool_sets(hero_id)
        hero_all_items = pools["items"] | pools["antiques"]
        # Also include all components required by hero's pool items as reachable
        reachable = set(hero_all_items)
        stack = list(hero_all_items)
        while stack:
            cur = stack.pop()
            rec = self.items.get(cur, {}).get("recipe")
            if rec:
                for var in rec.get("variants", []):
                    for comp in var:
                        if comp not in reachable:
                            reachable.add(comp)
                            stack.append(comp)

        inv_counter = Counter(inventory)
        targets: list[dict[str, Any]] = []
        # component_id -> list of target item_ids it contributes to
        watch_map: dict[str, list[str]] = {}
        missing_counter: Counter[str] = Counter()

        for target_id in wishlist_items:
            it = self.items.get(target_id)
            if not it:
                continue
            plan = self._expand_needed(target_id, inv_counter)
            total = max(plan["total_cost"], 1)
            rem = plan["remaining_cost"]
            progress_pct = 100 if plan["owned"] else max(0, min(99, round((1 - rem / total) * 100)))
            in_pool = (not hero_id) or (target_id in reachable)

            targets.append(
                {
                    "id": target_id,
                    "name_ru": it["name_ru"],
                    "name_en": it["name_en"],
                    "is_antique": it["is_antique"],
                    "total_cost": it["total_cost"],
                    "recipe_cost": plan.get("recipe_cost", 0),
                    "remaining_cost": rem,
                    "owned": plan["owned"],
                    "progress_pct": progress_pct,
                    "in_hero_pool": in_pool,
                    "direct_steps": plan["direct_steps"],
                    "missing_components": plan["missing_components"],
                    "cdn_image": it["cdn_image"],
                }
            )
            if not plan["owned"]:
                for wid in plan["watch_ids"]:
                    watch_map.setdefault(wid, [])
                    if target_id not in watch_map[wid]:
                        watch_map[wid].append(target_id)
                for mid in plan["missing_components"]:
                    missing_counter[mid] += 1

        shopping_list: list[dict[str, Any]] = []
        for comp_id, count in missing_counter.most_common():
            comp = self.items.get(comp_id)
            if not comp:
                continue
            for_targets = [
                {"id": tid, "name": self.item_name(tid)}
                for tid in watch_map.get(comp_id, [])
            ]
            shopping_list.append(
                {
                    "id": comp_id,
                    "name_ru": comp["name_ru"],
                    "name_en": comp["name_en"],
                    "cost": comp["total_cost"] or comp["cost"],
                    "count": count,
                    "is_antique": comp["is_antique"],
                    "for_targets": for_targets,
                    "cdn_image": comp["cdn_image"],
                }
            )

        return {
            "targets": targets,
            "shopping_list": shopping_list,
            "watch_map": watch_map,
        }

    def get_item_tree(self, item_id: str, inventory: list[str], hero_id: str | None = None) -> dict[str, Any] | None:
        """Build a full recursive visual crafting tree for any item with owned flags and builds_into links."""
        it = self.items.get(item_id)
        if not it:
            return None

        inv_counter = Counter(inventory)

        def build_node(iid: str, depth: int = 0) -> dict[str, Any]:
            cur = self.items.get(iid)
            if not cur:
                return {
                    "id": iid,
                    "name_ru": iid,
                    "name_en": iid,
                    "cost": 0,
                    "total_cost": 0,
                    "is_antique": False,
                    "owned": False,
                    "cdn_image": None,
                    "recipe_cost": 0,
                    "children": [],
                }
            owned = False
            if inv_counter[iid] > 0:
                inv_counter[iid] -= 1
                owned = True

            children: list[dict[str, Any]] = []
            recipe_cost = 0
            rec = cur.get("recipe")
            if rec and rec.get("variants") and depth < 5:
                # Pick variant that matches most owned items
                best_var = rec["variants"][0]
                if len(rec["variants"]) > 1:
                    best_var = max(
                        rec["variants"],
                        key=lambda v: sum(1 for c in v if inv_counter[c] > 0),
                    )
                recipe_cost = rec.get("recipe_cost", 0)
                if not owned:
                    for cid in best_var:
                        children.append(build_node(cid, depth + 1))
                else:
                    # Show structure even when owned without consuming inventory again
                    for cid in best_var:
                        c_obj = self.items.get(cid, {})
                        children.append(
                            {
                                "id": cid,
                                "name_ru": c_obj.get("name_ru", cid),
                                "name_en": c_obj.get("name_en", cid),
                                "cost": c_obj.get("cost", 0),
                                "total_cost": c_obj.get("total_cost", 0),
                                "is_antique": c_obj.get("is_antique", False),
                                "owned": True,
                                "cdn_image": c_obj.get("cdn_image"),
                                "recipe_cost": 0,
                                "children": [],
                            }
                        )

            return {
                "id": iid,
                "name_ru": cur["name_ru"],
                "name_en": cur["name_en"],
                "cost": cur["cost"],
                "total_cost": cur["total_cost"],
                "is_antique": cur["is_antique"],
                "owned": owned,
                "cdn_image": cur.get("cdn_image"),
                "recipe_cost": recipe_cost,
                "children": children,
            }

        tree = build_node(item_id)
        plan = self.compute_wishlist_plan([item_id], inventory, hero_id)
        t_info = plan["targets"][0] if plan["targets"] else {}

        # Filter builds_into: prefer items in hero's pool (if hero selected)
        pools = self.get_hero_pool_sets(hero_id)
        hero_allowed = pools["items"] | pools["antiques"]
        builds_into = []
        for parent_id in it.get("builds_into", []):
            p_obj = self.items.get(parent_id)
            if not p_obj:
                continue
            in_pool = (not hero_id) or (parent_id in hero_allowed) or bool(p_obj.get("builds_into"))
            builds_into.append(
                {
                    "id": parent_id,
                    "name_ru": p_obj["name_ru"],
                    "total_cost": p_obj["total_cost"],
                    "is_antique": p_obj["is_antique"],
                    "in_hero_pool": in_pool,
                    "cdn_image": p_obj.get("cdn_image"),
                }
            )
        builds_into.sort(key=lambda x: (0 if x["in_hero_pool"] else 1, 0 if x["is_antique"] else 1, -x["total_cost"]))

        return {
            "id": item_id,
            "name_ru": it["name_ru"],
            "name_en": it["name_en"],
            "is_antique": it["is_antique"],
            "total_cost": it["total_cost"],
            "remaining_cost": t_info.get("remaining_cost", it["total_cost"]),
            "progress_pct": t_info.get("progress_pct", 0),
            "owned": t_info.get("owned", False),
            "in_hero_pool": t_info.get("in_hero_pool", True),
            "description_ru": it.get("description_ru", ""),
            "stats": it.get("stats", []),
            "cdn_image": it.get("cdn_image"),
            "tree": tree,
            "builds_into": builds_into[:8],
        }
