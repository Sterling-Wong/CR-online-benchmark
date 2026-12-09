"""Export contestant card data from the verified CRForge tables."""

import argparse
import json
import re

from .runtime import DATA_VERSION, LOCK, tables_path
from .season import ROOT, load_season

S1 = ROOT / "seasons/s1-preview"
S2 = ROOT / "seasons/s2-deckbuild"

# Common English names and existing submission keys for games using internal aliases.
SLUGS = {
    "Archer": "archers", "SkeletonWarriors": "guards", "IceSpirits": "ice-spirit",
    "FireSpirits": "fire-spirit", "ZapMachine": "sparky", "RageBarbarian": "lumberjack",
    "IceGolemite": "ice-golem", "BlowdartGoblin": "dart-goblin", "MiniPekka": "mini-pekka",
    "AngryBarbarians": "elite-barbarians", "AxeMan": "executioner", "Assassin": "bandit",
    "DarkWitch": "night-witch", "Ghost": "royal-ghost", "MiniSparkys": "zappies",
    "MovingCannon": "cannon-cart", "DartBarrell": "flying-machine",
    "SkeletonBalloon": "skeleton-barrel", "Wallbreakers": "wall-breakers",
    "EliteArcher": "magic-archer", "WitchMother": "mother-witch",
    "GiantBuffer": "rune-giant", "Ronin": "spirit-empress",
    "Xbow": "x-bow", "FirespiritHut": "furnace", "Log": "the-log", "BarbLog": "barbarian-barrel",
    "Heal": "heal-spirit", "Snowball": "giant-snowball", "DarkMagic": "voodoo-spell",
}
SIGNATURE_NAMES = {
    "hog-rider": "野猪骑士", "golem": "戈仑石人", "x-bow": "X 连弩", "balloon": "气球兵",
    "goblin-barrel": "哥布林飞桶", "miner": "掘地矿工", "graveyard": "骷髅召唤",
    "pekka": "皮卡超人", "mega-knight": "超级骑士", "sparky": "电磁炮",
}
ABILITY_TEXT = {
    "BalloonHero_Ability": "搜寻附近非飞行单位并空降骷髅兵",
    "ValkyrieHero_Ability": "标记冲锋目标并发起旋转攻击",
    "IceWizardHero_ability": "锁定附近目标并施加寒冰控制",
    "DarkPrinceHero_Ability": "后撤下马，留下坐骑继续作战",
    "BowlerHeroAbility": "施放远程巨石攻击",
    "ElectroWizardHero_Ability": "开启持续电击光环并强化攻击",
    "EliteArcherHero_Ability": "短时开启三重穿透射击",
    "BerserkerHeroAbility": "短时变为熊形态",
    "BarbLogHeroAbility": "将野蛮人装回木桶向前再滚一次",
    "GoblinHero_Ability": "以旗帜为中心召集援军",
    "Tombstone_hero_Ability": "唤醒墓碑中的骷髅怪物",
    "GiantHero_Ability": "发起击退攻击",
    "goblinstein_ability": "激活医生和怪物之间的电击路径",
    "WizardHeroAbility": "发动火焰范围技能",
    "IceGolemiteHero_Ability": "向周围释放冰霜",

    "Knight_hero_Ability": "获得护盾并嘲讽附近敌人",
    "MightyMinerLaneSwitch": "掘地换路并在原处留下炸弹",
    "SkeletonKing": "消耗收集的灵魂召唤骷髅",
    "ArcherQueenRapid": "短时隐身并提升攻速",
    "GoldenKnightChain": "向敌人连锁冲刺",
    "Deflect": "短时减伤并反弹投射物",
    "ChampGuardianAbility": "呼叫守护者冲锋",
    "Musketeer_hero_Ability": "部署一座支援炮塔",
    "MiniPekkHeroAbility": "吃煎饼提升等级",
    "MegaMinion_Teleport_Ability": "传送到技能选中的敌人附近",
    "BossBandit_ability": "向后撤退并留下炸弹",
}


def _slug(name):
    return SLUGS.get(name, re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "-", name).lower().replace(" ", "-"))


def _load_tables(folder):
    names = ("spells_characters", "spells_buildings", "spells_other", "spells_evolved",
             "spells_hero_form", "support_cards", "characters", "buildings", "projectiles",
             "area_effect_objects", "character_abilities", "character_buffs", "game_object_filters",
             "rarities", "actions")
    return {name: json.loads((folder / (name + ".json")).read_bytes()) for name in names}


def _active(row):
    return not (row.get("NotInUse") or row.get("NotVisible"))


def _id(table, row):
    return int(table["id"]) * 1_000_000 + row["index"]


def _columns(tables, table, name):
    return tables[table]["rows"].get(name, {}).get("columns", {})


def _first(*values):
    return next((value for value in values if value is not None), None)


def _damage(value):
    return value.get("BaseDamage") if isinstance(value, dict) else value


def _ability(tables, card, unit, projectile):
    related_units = [card.get("LinkedChampionCharacter"), card.get("SummonCharacterSecond"),
                     *card.get("SummonCharactersList", []), projectile.get("SpawnCharacter")]
    candidates = [*(_columns(tables, "characters", name) for name in related_units), unit]
    ability = card.get("HeroAbility") or next((row["Ability"] for row in candidates if row.get("Ability")), None)
    if not ability:
        return None
    row = _columns(tables, "character_abilities", ability)
    if not row.get("ManaCost"):
        return None
    action = row.get("OnActivationAction")
    if isinstance(action, str):
        action_kind = tables["actions"]["actions"].get(action, {}).get("ClassType")
    else:
        action_kind = action.get("ClassType") if isinstance(action, dict) else None
        action = None
    effect = action or row.get("Buff") or row.get("AreaEffectObject") or row.get("Stats")
    details = [f"{key}={row[key]}" for key in ("ActivationSpawnCharacter", "Buff", "AreaEffectObject",
               "DashRange", "SwitchLanes", "MorphTarget", "MaxCharges") if row.get(key)]
    summary = ABILITY_TEXT.get(ability) or "，".join(details) or f"触发 {effect or ability}"
    return {"id": ability, "cost": row["ManaCost"], "cooldown_ms": row.get("Cooldown"),
            "effect": effect, "action_type": action_kind, "description": summary}


def _stats(tables, card, *, tower_unit=None):
    listed = card.get("SummonCharactersList") or []
    summon = tower_unit or card.get("SummonCharacter") or (listed[0] if listed else None)
    unit = _columns(tables, "characters", summon) or _columns(tables, "buildings", summon)
    projectile_name = (unit.get("CustomFirstProjectile") or unit.get("Projectile")
                       or card.get("CustomFirstProjectile") or card.get("Projectile"))
    projectile = _columns(tables, "projectiles", projectile_name)
    effect_name = card.get("AreaEffectObject") or projectile.get("AreaEffectObject")
    effect = _columns(tables, "area_effect_objects", effect_name)
    buff = _columns(tables, "character_buffs", effect.get("Buff"))
    targeting = effect.get("Filter") or projectile.get("Filter")
    description = _columns(tables, "game_object_filters", targeting).get("FilterDescriptionTID")
    all_targets = True if description == "TID_TARGETS_AIR_AND_GROUND" else None
    air = bool(unit.get("AttacksAir")) if unit else _first(projectile.get("AoeToAir"), all_targets)
    ground = bool(unit.get("AttacksGround")) if unit else _first(projectile.get("AoeToGround"), all_targets)
    damage = _damage(_first(unit.get("Damage"), projectile.get("Damage"), card.get("InstantDamage"),
                            effect.get("Damage")))
    spell_radius = None if unit else _first(card.get("Radius"), effect.get("Radius"), projectile.get("Radius"))
    return {
        "unit": summon or None,
        "count": (card.get("SummonNumber") or 1) if unit else None,
        "projectile": projectile_name or None,
        "area_effect": effect_name or None,
        "base_hitpoints": unit.get("Hitpoints"),
        "base_damage": damage,
        "base_damage_per_second": buff.get("DamagePerSecond"),
        "hit_speed_ms": _first(unit.get("HitSpeed"), effect.get("HitSpeed")),
        "move_speed": unit.get("Speed"),
        "range": unit.get("Range"),
        "minimum_range": unit.get("MinimumRange"),
        "targets_air": air,
        "targets_ground": ground,
        "targets_buildings": not unit.get("TargetOnlyTroops", False) if unit and ground else None,
        "buildings_only": bool(unit.get("TargetOnlyBuildings") or unit.get("TargetOnlyTowers")) if unit else None,
        "target_filter": targeting,
        "splash": (bool(unit.get("AreaDamageRadius") or projectile.get("Radius")) if unit
                   else bool(spell_radius) if damage or buff.get("DamagePerSecond") else None),
        "spell_radius": spell_radius,
        "row_rarity": (unit or card).get("Rarity"),
        "ability": _ability(tables, card, unit, projectile),
    }


def _card_rows(tables):
    kinds = {"spells_characters": "troop", "spells_buildings": "building", "spells_other": "spell"}
    for table_name, kind in kinds.items():
        for name, record in tables[table_name]["rows"].items():
            row = record["columns"]
            if not _active(row):
                continue
            forms = {"normal": (table_name, name, record)}
            for target in row.get("EvolvedSpells", []):
                for code, form_table in (("ev1", "spells_evolved"), ("hero", "spells_hero_form")):
                    variant = tables[form_table]["rows"].get(target)
                    if variant and _active(variant["columns"]):
                        forms.setdefault(code, (form_table, target, variant))
            yield name, "troop" if name in {"FirespiritHut", "Heal", "MergeMaiden"} else kind, forms


def _metadata(folder):
    tables = _load_tables(folder)
    levels = {name: 15 - rarity["columns"]["RelativeLevel"]
              for name, rarity in tables["rarities"]["rows"].items()}
    champions, options, statistics = [], {}, {}
    for name, kind, forms in _card_rows(tables):
        table, _, standard = forms["normal"]
        row = standard["columns"]
        identifier = _id(tables[table], standard)
        key = _slug(name)
        if row["Rarity"] == "Champion":
            champions.append(identifier)
        stat = {"id": identifier, "key": key, "name": name, "kind": kind,
                "rarity": row["Rarity"], "base_cost": row["ManaCost"], "forms": {}}
        for form, (table, form_name, record) in forms.items():
            option = {"d": identifier, "l": levels[row["Rarity"]]}
            option_key = key
            if form != "normal":
                option["el"] = 1 if form == "ev1" else 2
                option_key += "-" + form
            if option_key in options:
                raise ValueError(f"Duplicate card key {option_key}")
            options[option_key] = option
            columns = record["columns"]
            stat["forms"][form] = {"id": _id(tables[table], record), "name": form_name,
                                   "cost": columns["ManaCost"], **_stats(tables, columns)}
        statistics[identifier] = stat

    towers, tower_stats = {}, {}
    table = tables["support_cards"]
    for name, record in table["rows"].items():
        row = record["columns"]
        if _active(row):
            tower_id = str(_id(table, record))
            towers[tower_id] = {"d": int(tower_id), "l": levels[row["Rarity"]]}
            tower_stats[tower_id] = {"name": name, **_stats(tables, {}, tower_unit=row["StatCharacter"])}
    lock = {"data_version": DATA_VERSION, "tables_sha256": LOCK["tables_sha256"]}
    rules = {"schema": "cr.deck-rules.v1", **lock, "card_count": 8, "max_evolutions": 2,
             "max_heroes_or_champions": 2, "max_special_slots": 3, "champions": sorted(champions),
             "towers": towers, "signature_names": SIGNATURE_NAMES, "cards": dict(sorted(options.items()))}
    stats = {"schema": "cr.card-stats.v1", **lock, "distance_units_per_tile": 1000,
             "level": "Raw table values before level scaling. Null means the source has no direct value.",
             "cards": statistics, "towers": tower_stats}
    return rules, stats


def _write_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n")


def _header(stats, s1_ids):
    constants, names, s1_names = [], [], []
    for row in stats["cards"].values():
        name = row["name"].replace(" ", "")
        value = row["base_cost"] if row["base_cost"] is not None else -1
        constants.append(f'inline constexpr Card {name}{{{row["id"]}, "{row["name"]}", {value}, Kind::{row["kind"]}}};')
        names.append(name)
        if row["id"] in s1_ids:
            s1_names.append(name)

    def array(rows):
        return "\n".join("    " + ", ".join(rows[i:i + 4]) + "," for i in range(0, len(rows), 4))

    constants = "\n".join(constants)

    return f"""#ifndef CR_BENCHMARK_CARDS_HPP
#define CR_BENCHMARK_CARDS_HPP

#include <array>
#include <cstdint>
#include <string_view>

namespace cr::cards {{

// Generated by python -m engine.export_cards for CRForge {DATA_VERSION}.
// Use Placement::effective_cost during play, especially for Mirror.
enum class Kind {{ troop, building, spell }};

struct Card {{
    std::int64_t id;
    std::string_view name;
    int base_cost;
    Kind kind;
}};

{constants}

inline constexpr std::array s1_cards{{
{array(s1_names)}
}};

inline constexpr std::array s2_cards{{
{array(names)}
}};

inline constexpr const Card* find(std::int64_t id) {{
    for (const auto& card : s2_cards)
        if (card.id == id)
            return &card;
    return nullptr;
}}

}} // namespace cr::cards

#endif
"""


def _markdown(s1, stats):
    rows = [
        "# S1 卡牌速查", "",
        "S1 固定牌池覆盖 24 套牌。表中的费用为基础圣水，出牌前读取有效费用 effective_cost。", "",
        "普通及开放形态的结构化属性见 [cards_stats.json](cards_stats.json)。血量和伤害为原始表值，",
        "攻击间隔和冷却用毫秒，射程用千分之一格。等级缩放、多段伤害及附属单位的后续行为以引擎为准。", "",
        "| card_id | 名称 | 费用 | 类型 | S1 觉醒 | 主动技能（圣水） | 血量 | 单次伤害 | 间隔 ms | 移速 | 射程／法术半径 | 目标 | 溅射 |",
        "| --- | --- | ---: | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | --- | --- |",
    ]
    kinds = {"troop": "兵种", "building": "建筑", "spell": "法术"}
    included = {}
    for deck in s1["decks"].values():
        for card in deck["sp"]:
            included.setdefault(card["d"], set()).add(card.get("el", 0))
    for identifier, forms in sorted(included.items()):
        row = stats["cards"][identifier]
        mode = "hero" if 2 in forms else "normal"
        ability = row["forms"][mode]["ability"]
        text = "—"
        if ability:
            text = f'{ability["id"]}（{ability["cost"]}）{ability["description"]}'
            if mode == "hero":
                text = "英雄形态 " + text
        evo = "有" if 1 in forms else "—"
        normal = row["forms"]["normal"]
        fields = ("base_hitpoints", "base_damage", "hit_speed_ms", "move_speed", "range")
        values = [normal[field] for field in fields[:-1]]
        values.append(_first(normal["range"], normal["spell_radius"]))
        numbers = " | ".join("—" if value is None else str(value) for value in values)
        targets = "仅建筑" if normal["buildings_only"] else "、".join(
            label for key, label in (("targets_ground", "地面"), ("targets_air", "空中")) if normal[key])
        splash = {None: "—", False: "否", True: "有"}[normal["splash"]]
        rows.append(f'| {identifier} | {row["name"]} | {row["base_cost"]} | {kinds[row["kind"]]} | {evo} | '
                    f'{text} | {numbers} | {targets or "—"} | {splash} |')
    rows.extend(["", "各席 S1 塔兵固定为公主塔（159000000）。具体配置见 [decks.json](decks.json)。"])
    return "\n".join(rows) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    rules, stats = _metadata(tables_path())
    _write_json(S2 / "rules.json", rules)
    season = load_season()
    identifiers = {card["d"] for deck in season["decks"].values() for card in deck["sp"]}
    _write_json(S1 / "cards_stats.json", {**stats, "cards": {
        identifier: row for identifier, row in stats["cards"].items() if identifier in identifiers}})
    _write_json(S2 / "cards_stats.json", stats)
    (S1 / "CARDS.md").write_text(_markdown(season, stats))
    (ROOT / "workspace/cpp/cards.hpp").write_text(_header(stats, identifiers))


if __name__ == "__main__":
    main()
