"""Provenance fields for the public seat projection."""

ENTITY_RUNTIME_SEMANTIC_FIELDS = frozenset(
    {
        "shield_state",
        "effect_states",
        "attack_state",
        "projectile_state",
        "visibility_state",
        "ability_states",
        "evolution_state",
        "movement_runtime",
        "deployment_runtime",
        "resource_states",
        "capture_runtime",
        "threshold_relocation_runtime",
        "periodic_attack_modifier",
    }
)


PLAYER_RUNTIME_SEMANTIC_FIELDS = frozenset({"ability_runtime_states", "evolution_runtime_states"})
