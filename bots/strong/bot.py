"""A pressure policy that scores counter-deployments, lane pushes, and spell targets."""

from cr_benchmark import activate_ability, legal_cells, play, serve, wait


# CRForge 16.635.8 root spell IDs for troops that threaten buildings directly.
WIN_CONDITIONS = {26_000_003, 26_000_006, 26_000_009, 26_000_021, 26_000_024, 26_000_029,
                  26_000_032, 26_000_036, 26_000_051, 26_000_056, 26_000_058, 26_000_059,
                  26_000_060, 26_000_067, 26_000_085, 27_000_013, 28_000_004, 28_000_010}
TANKS = {26_000_003, 26_000_004, 26_000_009, 26_000_020, 26_000_029, 26_000_055, 26_000_085}
PRESSURE = {26_000_016, 26_000_018, 26_000_027, 26_000_035, 26_000_043, 26_000_055, 26_000_103}
RANGED = {26_000_001, 26_000_007, 26_000_013, 26_000_014, 26_000_015, 26_000_017, 26_000_019,
          26_000_023, 26_000_026, 26_000_040, 26_000_042, 26_000_048, 26_000_064, 26_000_072,
          26_000_087, 26_000_093, 26_000_099}
CYCLE = {26_000_010, 26_000_030, 26_000_031, 26_000_084, 28_000_016}
SUPPORT_SPELLS = {28_000_002, 28_000_013, 28_000_019}
# Approximate radii in tiles, enough to distinguish splash opportunities.
SPLASH_RADIUS = {28_000_000: 2.5, 28_000_001: 4.0, 28_000_003: 2.0, 28_000_005: 3.0,
                 28_000_007: 3.5, 28_000_008: 2.5, 28_000_009: 3.5, 28_000_011: 3.2,
                 28_000_012: 3.3, 28_000_014: 3.5, 28_000_015: 2.5, 28_000_017: 2.5,
                 28_000_018: 3.0, 28_000_024: 3.0, 28_000_026: 2.5}


def distance(a, b):
    return abs(a[0] - b[0]) + abs(a[1] - b[1])


def spell_value(entity, cost):
    hp = entity.get('hitpoints')
    if hp is None:
        return 0
    damage = 140 * max(1, cost - 1)
    return 0.45 + min(1, damage / max(1, hp)) * 1.55


def army_value(entity):
    hp = entity.get('hitpoints')
    return 0.8 + min(3.2, (hp if hp is not None else 500) / 530)


def decide(observation):
    side = observation['owner']
    own = observation['players'][side]
    mask = observation['action_mask']
    elixir = mask['reasons']['effective_elixir']

    def point(entity):
        x, y = entity['position']
        return x / 1000, (y if side == 0 else 32000 - y) / 1000

    enemies, allies = [], []
    for entity in observation['entities']:
        if entity['entity_kind'] in ('character', 'building'):
            army = allies if entity['owner'] == side else enemies
            army.append((entity, point(entity), army_value(entity)))
    intruders = [enemy for enemy in enemies if enemy[1][1] < 16 and enemy[0]['entity_kind'] == 'character']
    lanes = [sum(value * (1.7 - location[1] / 15) for _, location, value in intruders
                 if (location[0] >= 9) == right) for right in (False, True)]
    defend = max(lanes) > 0.9
    threatened_lane = lanes[1] > lanes[0]
    threat = max((item for item in intruders if (item[1][0] >= 9) == threatened_lane),
                 key=lambda item: item[2] * (1.8 - item[1][1] / 13), default=None)
    if not defend:
        threat = None
    towers = [(tower, point(tower)) for tower in observation['towers']
              if tower['owner'] != side and tower['active']]
    princesses = [item for item in towers if item[0]['tower_kind'] != 'king']
    targets = princesses or towers
    if not targets:
        return wait()
    target_tower, attack_target = min(targets, key=lambda item: (item[0]['hitpoints'] or 0)
        - 180 * sum(value for _, location, value in allies
                    if location[1] >= 11 and (location[0] >= 9) == (item[1][0] >= 9)))
    lane_right = attack_target[0] >= 9
    push = [location for _, location, _ in allies if (location[0] >= 9) == lane_right and location[1] >= 8]

    for ability in own['ability_runtime_states']:
        if ability['source_entity'] not in mask['ability_sources']:
            continue
        source = next((location for entity, location, _ in allies if entity['entity_id'] == ability['source_entity']), None)
        if source and (any(distance(source, location) <= 5 for _, location, _ in enemies)
                       or distance(source, attack_target) < 7):
            return activate_ability(ability['source_entity'], ability['ability_id'])

    best_score, best_action = 0, wait()
    for slot, playable in enumerate(mask['hand_slots']):
        if not playable:
            continue
        card = mask['placement_masks'][str(slot)]
        card_id = card.get('effective_card_id', card['visible_card_id'])
        cost = card['effective_cost']
        building = card_id // 1_000_000 == 27 and card_id != 27_000_013
        radius = SPLASH_RADIUS.get(card_id)
        if radius is not None:
            # Score meaningful splash and tower chip. Single light units rarely justify a spell.
            def score(location):
                hit = sum(spell_value(entity, cost) for entity, unit, _ in enemies
                          if distance(location, unit) <= 1.2 * radius)
                chip = 0.9 if distance(location, attack_target) <= 1.2 * radius else 0
                finish = target_tower['hitpoints']
                if chip and finish is not None and finish < 80:
                    chip += 4
                return hit + chip - cost * (0.92 if defend else 1.15) - 1.2
        elif card_id in SUPPORT_SPELLS:
            def score(location):
                buff = sum(value for _, unit, value in allies if unit[1] > 11 and distance(location, unit) <= 4)
                return buff - 2 - cost
        else:
            if building:
                if threat is None and card_id not in {27_000_001, 27_000_002, 27_000_007, 27_000_008, 27_000_010}:
                    continue
                center = (8.5, 10) if threat else (attack_target[0], 12 if card_id in {27_000_002, 27_000_008} else 8)
                value = 4.1 if threat else elixir - 8.0
            elif card_id in {26_000_032, 27_000_013, 28_000_004, 28_000_010}:
                center = (attack_target[0], attack_target[1] - 2)
                value = elixir - (5.2 if push else 6.4) - (2 if threat else 0)
            elif threat:
                front = threat[1]
                stand_off = 4.0 if card_id in RANGED else 1.5
                center = (front[0], max(2.8, front[1] - stand_off))
                reinforcements = sum(value for _, unit, value in allies if distance(unit, front) <= 5)
                value = 2.3 + min(3.6, max(lanes) * 0.85) - 0.4 * reinforcements
                if card_id in PRESSURE or card_id in TANKS and card_id not in WIN_CONDITIONS:
                    value += 2
                if card_id in WIN_CONDITIONS:
                    value -= 2.6
                if card_id in CYCLE and not reinforcements:
                    value -= 1.9
            elif card_id in TANKS:
                center = (attack_target[0], 5 if not push and cost >= 7 else 14)
                value = elixir - 6.2 + min(cost * 0.35, 2.3)
            elif card_id in PRESSURE or card_id in WIN_CONDITIONS:
                center = (attack_target[0], 15)
                value = elixir - (4.8 if push else 6.0) + min(cost * 0.24, 1.7)
            else:
                wave = max((location[1] for location in push), default=8)
                center = (attack_target[0], max(6, min(14, wave - 3)))
                value = elixir - (5.3 if push else 7.5)
                if card_id in CYCLE:
                    value -= 1.2

            def score(location):
                return value - cost * 0.22 - 0.36 * distance(location, center)

        for col, row in legal_cells(observation, slot):
            local = col + 0.5, (row + 0.5 if side == 0 else 31.5 - row)
            candidate = score(local)
            if candidate > best_score:
                best_score, best_action = candidate, play(slot, col, row)
    return best_action


if __name__ == '__main__':
    serve(decide)
