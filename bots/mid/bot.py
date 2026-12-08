"""A lane-based policy that defends intruders and attacks the weaker tower."""

from cr_benchmark import activate_ability, legal_cells, play, serve, wait


def decide(observation):
    owner = observation['owner']
    own = observation['players'][owner]
    mask = observation['action_mask']

    def forward(y):
        return y if owner == 0 else 32000 - y

    intruders = [
        entity for entity in observation['entities']
        if entity['owner'] != owner and entity['entity_kind'] == 'character'
        and forward(entity['position'][1]) < 15500
    ]
    threat = min(intruders, key=lambda unit: forward(unit['position'][1]), default=None)
    if threat:
        for ability in own['ability_runtime_states']:
            if ability['source_entity'] in mask['ability_sources']:
                return activate_ability(ability['source_entity'], ability['ability_id'])

    towers = [tower for tower in observation['towers'] if tower['owner'] != owner
              and tower['active'] and tower['tower_kind'] != 'king']
    if not towers:
        towers = [tower for tower in observation['towers'] if tower['owner'] != owner and tower['active']]
    tower = min(towers, key=lambda item: item['hitpoints'] if item['hitpoints'] is not None else float('inf'),
                default=None)
    if tower is None:
        return wait()
    if not threat and mask['reasons']['effective_elixir'] < 7:
        return wait()

    options = []
    for slot, legal in enumerate(mask['hand_slots']):
        if not legal:
            continue
        card = mask['placement_masks'][str(slot)]
        card_id = card.get('effective_card_id', card['visible_card_id'])
        group = card_id // 1_000_000
        spell = group == 28 and card_id != 28_000_016
        building = group == 27 and card_id != 27_000_013
        if threat:
            x, y = threat['position']
            depth = forward(y) / 1000
            # Defenders deploy between the threat and the tower. Pull with buildings.
            col = x / 1000 if not building else 8.5
            row = depth if spell else max(4, depth - 2)
            score = 3 - 0.3 * card['effective_cost'] + (1 if not spell else -1)
        else:
            col, enemy_depth = tower['position'][0] / 1000, forward(tower['position'][1]) / 1000
            row = enemy_depth if spell or card_id in {26_000_032, 27_000_013} else 12
            score = card['effective_cost'] + (0 if spell else 3) - (6 if building else 0)
        grid_row = row if owner == 0 else 32 - row
        point = min(legal_cells(observation, slot),
                    key=lambda cell: abs(cell[0] + 0.5 - col) + abs(cell[1] + 0.5 - grid_row),
                    default=None)
        if point is not None:
            deviation = abs(point[0] + 0.5 - col) + abs(point[1] + 0.5 - grid_row)
            options.append((score - 0.25 * deviation, slot, point))
    if options:
        score, slot, point = max(options)
        if score > 0:
            return play(slot, *point)
    return wait()


if __name__ == '__main__':
    serve(decide)
