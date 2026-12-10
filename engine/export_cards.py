"""Export contestant card data from the verified CRForge tables."""

import argparse
import json
import re

from .runtime import DATA_VERSION, LOCK, tables_path
from .season import ROOT, load_season

S1 = ROOT / "seasons/s1-preview"
S2 = ROOT / "seasons/s2-deckbuild"
RANKED_LEVEL = 16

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
             "rarities", "globals", "actions")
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


def _ranked_value(tables, base, source, *, tower_stat=None):
    """CRForge LevelScaling at the season level, using the stat carrier's rarity."""
    if base is None:
        return None
    rarity = _columns(tables, "rarities", source["Rarity"])
    steps = RANKED_LEVEL - 1 - rarity["RelativeLevel"]
    multiplier = 100
    if tower_stat:
        def number(key):
            return _columns(tables, "globals", key)["NumberValue"]

        cap = number("TOWER_SCALING_START_EXP_LEVEL") - rarity["RelativeLevel"]
        key = tower_stat + "_INCREASE_PERCENT_PER_TOWER_LEVEL"
        increases = [number(key)] * (cap - 1) + [number(key + "_AT_TOURNAMENTCAP")]
        increases.extend([number(key + "_AFTER_TOURNAMENTCAP")] * (steps - cap))
        for increase in increases[:steps]:
            multiplier = multiplier * (100 + increase) // 100
    else:
        # For the 16.635.8 rarity curves through level 16 the multiplier is
        # compounded in hundredths, truncating at each step (Common reaches 409).
        for _ in range(steps):
            multiplier = multiplier * rarity["PowerLevelMultiplier"] // 100
    return base * multiplier // 100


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


def _combat_body(tables, unit, listed):
    """Find the deployed body when the card first summons a travel or visual object."""
    if morph := unit.get("SpawnPathfindMorph"):
        return _columns(tables, "buildings", morph) or _columns(tables, "characters", morph)
    if "NO_DAMAGE" in unit.get("GameTagsToSet", "").split(","):
        for name in listed:
            body = _columns(tables, "buildings", name) or _columns(tables, "characters", name)
            if body.get("Hitpoints") and "NO_DAMAGE" not in body.get("GameTagsToSet", "").split(","):
                return body
        return {}
    return unit


def _ranked_damage(tables, unit, damage_sources):
    for source, key in damage_sources:
        value = _damage(source.get(key))
        if isinstance(value, int) and value > 0:
            tower_stat = "DAMAGE" if source.get("DamageScalingMode") == "PrincessTower" else None
            return _ranked_value(tables, value, source, tower_stat=tower_stat)
    # A repeating attack sequence may give every strike the same damage.
    strikes = {entry.get("Damage") for entry in unit.get("AttackSequenceList", [])}
    if len(strikes) == 1:
        return _ranked_value(tables, strikes.pop(), unit)
    return None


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
    chained = _columns(tables, "projectiles", projectile.get("SpawnProjectile"))
    targeting = effect.get("Filter") or projectile.get("Filter")
    description = _columns(tables, "game_object_filters", targeting).get("FilterDescriptionTID")
    all_targets = True if description == "TID_TARGETS_AIR_AND_GROUND" else None
    air = bool(unit.get("AttacksAir")) if unit else _first(projectile.get("AoeToAir"), all_targets)
    ground = bool(unit.get("AttacksGround")) if unit else _first(projectile.get("AoeToGround"), all_targets)
    damage = _damage(_first(unit.get("Damage"), projectile.get("Damage"), card.get("InstantDamage"),
                            effect.get("Damage"), chained.get("Damage")))
    body = _combat_body(tables, unit, listed)
    effect_projectile = _columns(tables, "projectiles", effect.get("Projectile"))
    damage_sources = ((body, "Damage"), (projectile, "Damage"), (card, "InstantDamage"),
                      (effect, "Damage"), (chained, "Damage"), (effect_projectile, "Damage"))
    spell_radius = None if unit else _first(card.get("Radius"), effect.get("Radius"), projectile.get("Radius"))
    return {
        "unit": summon or None,
        "count": (card.get("SummonNumber") or 1) if unit else None,
        "projectile": projectile_name or None,
        "area_effect": effect_name or None,
        "base_hitpoints": unit.get("Hitpoints"),
        "base_damage": damage,
        "ranked_hitpoints": _ranked_value(tables, body.get("Hitpoints"), body,
                                          tower_stat="HITPOINT" if tower_unit else None),
        "ranked_damage": _ranked_damage(tables, body, damage_sources),
        "base_damage_per_second": buff.get("DamagePerSecond"),
        "hit_speed_ms": _first(unit.get("HitSpeed"), effect.get("HitSpeed")),
        "move_speed": unit.get("Speed"),
        "flying": bool(unit.get("FlyingHeight")) if unit else None,
        "crown_damage_percent": _first(projectile.get("CrownTowerDamagePercent"),
                                        chained.get("CrownTowerDamagePercent"),
                                        buff.get("CrownTowerDamagePercent"), effect.get("CrownTowerDamagePercent")),
        "damage_waves": card.get("ProjectileWaves"),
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
    levels = {name: RANKED_LEVEL - 1 - rarity["columns"]["RelativeLevel"]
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
             "level": "base_* are raw values. ranked_hitpoints is the deployed primary body's level-16 HP "
                      "before shields. ranked_damage is level-16 damage per direct hit or projectile "
                      "before modifiers. Null means no direct value is available.",
             "cards": statistics, "towers": tower_stats,
             "airborne_units": sorted(name for name, row in tables["characters"]["rows"].items()
                                      if row["columns"].get("FlyingHeight"))}
    return rules, stats


def _write_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n")


def _header(stats, s1_ids):
    numbers = ("count", "base_hitpoints", "base_damage", "base_damage_per_second", "hit_speed_ms",
               "move_speed", "range", "minimum_range", "spell_radius", "crown_damage_percent",
               "damage_waves")
    flags = ("targets_air", "targets_ground", "targets_buildings", "buildings_only", "splash", "flying")
    constants, names, s1_names, variants = [], [], [], []
    # Single-cast tower loss measured by python -m engine.probe_spells at ranked level 16.
    tower_damage = json.loads((ROOT / "engine/ranked-spell-damage.json").read_bytes())

    def literal(value):
        if value is None:
            return "std::nullopt"
        return json.dumps(value, ensure_ascii=False)

    def attributes(form):
        ability = form["ability"] or {}
        fields = [*(literal(form[k]) for k in (*numbers, *flags)), literal(form["unit"] or ""),
                  literal(ability.get("id", "")), literal(ability.get("cost")),
                  literal(ability.get("cooldown_ms")), literal(form["ranked_hitpoints"]),
                  literal(form["ranked_damage"])]
        return "{" + ", ".join(fields) + "}"

    for row in stats["cards"].values():
        name = row["name"].replace(" ", "")
        value = row["base_cost"] if row["base_cost"] is not None else -1
        fields = f'{row["id"]}, "{row["name"]}", {value}, Kind::{row["kind"]}, {tower_damage.get(row["key"], 0)}'
        constants.append(f'inline constexpr Card {name}{{{fields}, {attributes(row["forms"]["normal"])}}};')
        names.append(name)
        if row["id"] in s1_ids:
            s1_names.append(name)
        for form, code in (("ev1", 1), ("hero", 2)):
            if form in row["forms"]:
                variants.append(f'    Variant{{{name}.id, {code}, {attributes(row["forms"][form])}}},')

    def array(rows):
        return "\n".join("    " + ", ".join(rows[i:i + 4]) + "," for i in range(0, len(rows), 4))

    number_fields = "\n".join(f"    std::optional<int> {key};" for key in numbers)
    flag_fields = "\n".join(f"    std::optional<bool> {key};" for key in flags)
    constants = "\n".join(constants)
    variant_entries = "\n".join(variants)
    air = ", ".join(literal(name) for name in stats["airborne_units"])
    return f"""#ifndef CR_BENCHMARK_CARDS_HPP
#define CR_BENCHMARK_CARDS_HPP

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cr::cards {{

// Generated by python -m engine.export_cards for CRForge {DATA_VERSION}.
// base_* are raw table values. Nullopt denotes an unavailable direct value.
// Range and radius use 1000 units per tile. Use Placement::effective_cost for Mirror.
enum class Kind {{ troop, building, spell }};

struct Stats {{
{number_fields}
{flag_fields}
    std::string_view unit;
    std::string_view ability;
    std::optional<int> ability_cost;
    std::optional<int> ability_cooldown_ms;
    std::optional<int> ranked_hitpoints;  // Level-16 HP of the deployed primary body, before shields.
    std::optional<int> ranked_damage;     // Level-16 direct hit or projectile, before modifiers.
}};

struct Card {{
    std::int64_t id;
    std::string_view name;
    int base_cost;
    Kind kind;
    int ranked_crown_damage;  // Unopposed normal-form direct spell damage at level 16.
    Stats stats;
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

struct Variant {{ std::int64_t base_id; int form; Stats stats; }};
inline constexpr std::array variants{{
{variant_entries}
}};

inline constexpr const Stats* find_stats(std::int64_t base_id, int form = 0) {{
    if (form == 0) {{
        const auto* card = find(base_id);
        return card ? &card->stats : nullptr;
    }}
    for (const auto& entry : variants)
        if (entry.base_id == base_id && entry.form == form)
            return &entry.stats;
    return nullptr;
}}

// Exact primary unit name of one catalog form. Shared names (e.g. Skeleton)
// and unlisted entities return nullptr. The result describes a form, not play history.
inline constexpr const Stats* find_by_unit(std::string_view unit) {{
    if (unit.empty()) return nullptr;
    const Stats* result = nullptr;
    auto scan = [&](const auto& entries) {{
        for (const auto& entry : entries) {{
            if (entry.stats.unit != unit) continue;
            if (result) return false;
            result = &entry.stats;
        }}
        return true;
    }};
    return scan(s2_cards) && scan(variants) ? result : nullptr;
}}

// Includes spawned air units (such as Lava Pups) without standalone cards.
inline constexpr bool airborne(std::string_view unit) {{
    constexpr std::array names{{{air}}};
    for (const auto* name : names)
        if (name == unit) return true;
    return false;
}}

}} // namespace cr::cards

#endif
"""


def _markdown(s1, stats):
    rows = [
        "# S1 卡牌速查", "",
        "S1 固定牌池覆盖 24 套牌。表中的费用为基础圣水，出牌前读取有效费用 effective_cost。", "",
        "血量、伤害各列按「原始值 / 排位 16 级」列出普通形态。排位血量取落地后的主单位本体（护盾另计），",
        "伤害为未加成的一击或一枚投射物。连击、持续伤害和附属单位需按各自机制计算。— 表示缺少直接数值。", "",
        "按卡 ID 查 [cards_stats.json](cards_stats.json) 可取各形态的 ranked_hitpoints、ranked_damage。",
        "攻击间隔和冷却用毫秒，射程用千分之一格。", "",
        "| card_id | 名称 | 费用 | 类型 | S1 觉醒 | 主动技能（圣水） | 血量 | 单次伤害 | 间隔 ms | 移速 | 射程／法术半径 | 目标 | 溅射 |",
        "| --- | --- | ---: | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | --- | --- |",
    ]
    def pair(base, ranked):
        return " / ".join("—" if value is None else str(value) for value in (base, ranked))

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
        values = [pair(normal["base_hitpoints"], normal["ranked_hitpoints"]),
                  pair(normal["base_damage"], normal["ranked_damage"]), normal["hit_speed_ms"],
                  normal["move_speed"], _first(normal["range"], normal["spell_radius"])]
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
