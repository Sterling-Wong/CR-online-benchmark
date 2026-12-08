"""Expose CRForge's admitted tile-center actions to MoonlightCR policy seats."""

from .views import CardPlacement, LegalActions
from .contracts.action_contracts import ActionKind, TargetKind



def seat_tile(schema, owner, col, row):
    """Convert between the game's tile coordinates and CRForge's seat coordinates."""
    return (schema.cols - 1 - col, row) if owner == 0 else (col, schema.rows - 1 - row)


def legal_actions(match, owner, ability_states):
    from .abilities import ability_sources

    schema = match.schema
    moves = match.vector.masks[match.index, owner, 1:schema.first_ability]
    grids = moves.reshape(schema.hand_slots, schema.rows, schema.cols)
    cards = match.field(owner, 'hand_card')
    costs = match.environment.moonlightHandCosts(owner)
    if schema.scales['elixir_scale'] != 10000:
        raise ValueError('CRForge elixir units differ from the MoonlightCR touch contract')
    available = max(0, int(match.field(owner, 'elixir')) - int(match.field(owner, 'elixir_reserved')))
    playable = [False] * schema.hand_slots
    placements = {}
    for slot, (grid, card, cost) in enumerate(zip(grids, cards, costs, strict=True)):
        if int(card) == schema.unknown:
            continue
        playable[slot] = bool(grid.any()) and cost * 10000 <= available
        oriented = grid[:, ::-1] if owner == 0 else grid[::-1]
        cells = oriented.astype(bool)
        if not playable[slot]:
            cells.fill(False)
        placements[slot] = CardPlacement(match.card_ids[int(card)], float(cost),
                                         tuple(map(tuple, cells.tolist())))
    return LegalActions(tuple(playable), placements, ability_sources(match, owner, ability_states))


def action_mask(legal):
    return dict(
        hand_slots=legal.hand_slots,
        ability_sources=legal.ability_sources,
        placement_masks={
            str(slot): dict(visible_card_id=placement.card_id, effective_cost=placement.elixir_cost,
                            source_native_hand_slot=slot, row_major=placement.cells)
            for slot, placement in legal.placements.items()
        },
    )


def encode_action(match, owner, action, legal, *, ability_state=None):
    if action is None or action.owner != owner:
        raise ValueError('CRForge action must come from the acting seat')
    schema = match.schema
    if action.kind == ActionKind.WAIT:
        return owner, schema.wait, action
    offset = action.execute_offset_ticks
    if action.kind == ActionKind.ACTIVATE_ABILITY:
        if (ability_state is None or action.source_entity != ability_state['source_entity']
                or action.source_entity not in legal.ability_sources
                or action.ability_id != ability_state['ability_id'] or action.target_kind != TargetKind.NONE
                or offset != 1):
            raise ValueError('CRForge mask rejects the selected ability')
        return owner, schema.ability(ability_state['attributes']['controller_slot'] - 1), action
    if action.kind != ActionKind.PLAY_CARD or action.target_kind != TargetKind.GRID or offset != 1:
        raise ValueError('CRForge expects an immediate tile-center play')

    col, row = action.target_grid
    slot = action.hand_slot
    placement = legal.placements.get(slot)
    if (placement is None or not legal.hand_slots[slot]
            or action.card_id not in (None, placement.card_id) or not placement.cells[row][col]):
        raise ValueError('CRForge mask rejects the selected card or tile')
    seat_col, seat_row = seat_tile(schema, owner, col, row)
    return owner, schema.play(slot, seat_col, seat_row), action
