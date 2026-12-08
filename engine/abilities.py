"""Bridge the acting player's CRForge champion slots to checkpoint inputs."""

from .catalog import public_identities

# Pinned CRForge controller button enum has the same range as the native button table.
_BUTTON_RANGE = range(15)


def ability_runtime(boundary, owner):
    """Read observed controls and bind active buttons only to live own units."""
    match = boundary.match
    names = ('ability_champion', 'ability_unit', 'ability_state', 'ability_charges', 'ability_cooldown_ms')
    rows = zip(*(match.field(owner, name) for name in names), strict=True)
    states, controllers = [], []
    for slot, values in enumerate(rows, 1):
        champion, source, button, charges, remaining = map(int, values)
        selected = champion >= 0
        if button not in _BUTTON_RANGE or charges < -1 or remaining < 0 or not selected and source >= 0:
            return tuple(states), None
        row = dict(slot=slot, button=button, selected=selected, charges=charges,
                   cooldown_ms=0, remaining_ms=remaining, members=())
        controllers.append(row)
        if not selected:
            continue
        controller = match.battle.getWorld().kingTower(owner).championSlot(slot)
        selected_data = controller.getChampion()
        if selected_data is None or str(selected_data.name()) != match.vector.vocabulary[champion]:
            return tuple(states), None
        cooldown = int(controller.getCooldownFullMs())
        if not 0 <= remaining <= cooldown:
            return tuple(states), None
        row['cooldown_ms'] = cooldown
        if source < 0:
            continue
        unit = boundary.observed_entities(owner).get(source)
        issued = match.environment.commands().championUnit(owner, slot - 1)
        if (unit is None or issued is None or unit.getId() != issued.getId()
                or not unit.getView().isAlive() or int(unit.side()) != owner):
            return tuple(states), None
        ability = selected_data.ability()
        unit_ability = unit.getData().ability()
        if ability is None or unit_ability is None or ability.name() != unit_ability.name():
            return tuple(states), None
        ability_id = str(ability.name())
        global_id = public_identities()['ability'].get(ability_id)
        # The live champion can be spawned by an action, separately from the direct play.
        # A matching controller and deploy ordinal bind it to the acting seat's own play.
        deploy_index = int(unit.getDeployIndex())
        card_id = (match.own_deployments[owner].get(deploy_index)
                   if deploy_index >= 0 and deploy_index == controller.getDeployIndex() else None)
        maximum = int(ability.maxCharges())
        if (global_id is None or card_id is None
                or maximum > 0 and not 0 <= charges <= maximum or maximum == 0 and charges != -1):
            return tuple(states), None
        action = match.schema.ability(slot - 1)
        available = bool(match.vector.masks[match.index, owner, action]) and remaining == 0 and charges != 0
        phase = 'ready' if available else 'cooldown' if remaining else 'exhausted' if charges == 0 else 'unavailable'
        evidence = ('source_entity', 'charges', 'cooldown_ms', 'remaining_cooldown_ms')
        states.append(dict(
            source_entity=source, ability_id=ability_id, elixir_cost=float(ability.manaCost()),
            cooldown_ms=cooldown, remaining_cooldown_ms=remaining, charges=None if charges == -1 else charges,
            available=available, phase=phase,
            attributes=dict(controller_slot=slot, source_card_id=card_id, native_ability_global_id=global_id,
                            native_button_state_raw=button),
            provenance=dict(observed_tick=match.tick, field_evidence=dict.fromkeys(evidence, 'crforge_observed'),
                            source_fields=dict.fromkeys(evidence, ('crforge.ability_state',))),
        ))
        row['members'] = (source,)
    return tuple(states), tuple(controllers)


def ability_sources(match, owner, runtime_states):
    """An already queued tap keeps its source and button unavailable through its execution tick."""
    pending = [evidence for (side, _), evidence in match.pending.items()
               if side == owner and evidence['kind'] == 'activate_ability']
    return tuple(state['source_entity'] for state in runtime_states if state['available'] and not any(
        action.get('source_entity') == state['source_entity']
        or action.get('controller_slot') == state['attributes']['controller_slot'] for action in pending))
