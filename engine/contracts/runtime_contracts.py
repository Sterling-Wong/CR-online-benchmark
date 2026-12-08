"""CRForge evolution records and public ability provenance fields."""

from __future__ import annotations

from collections.abc import Mapping
from dataclasses import dataclass, field
from enum import Enum
from typing import Any, ClassVar

from .contract_base import (
    ContractError, FrozenMapping, SemanticProvenanceV1, StrictContractMixin,
    _enum, _nonnegative, _set_provenance, frozen_mapping,
)

ABILITY_RUNTIME_STATE_VERSION = "ability-runtime-state.v1"


EVOLUTION_RUNTIME_STATE_VERSION = "evolution-runtime-state.v1"


class EvolutionPhase(str, Enum):
    BASE = "base"
    CYCLING = "cycling"
    READY = "ready"
    TRANSFORMING = "transforming"
    EVOLVED = "evolved"
    UNKNOWN = "unknown"


ABILITY_RUNTIME_STATE_FIELDS = frozenset(
    {
        "source_entity",
        "phase",
        "elixir_cost",
        "cooldown_ms",
        "remaining_cooldown_ms",
        "charges",
        "available",
        "cast_started_tick",
        "active_until_tick",
        "target_entity",
        "target_position",
    }
)


EVOLUTION_RUNTIME_STATE_FIELDS = frozenset(
    {
        "deck_slot",
        "phase",
        "base_form_id",
        "current_form_id",
        "next_form_id",
        "cycle_required",
        "cycle_remaining",
        "ready",
        "active",
        "deployments_in_cycle",
    }
)


@dataclass(frozen=True, slots=True)
class EvolutionRuntimeStateV1(StrictContractMixin):
    card_id: int
    deck_slot: int | None = None
    phase: EvolutionPhase = EvolutionPhase.UNKNOWN
    base_form_id: str | None = None
    current_form_id: str | None = None
    next_form_id: str | None = None
    cycle_required: int | None = None
    cycle_remaining: int | None = None
    ready: bool | None = None
    active: bool | None = None
    deployments_in_cycle: int | None = None
    attributes: Mapping[str, Any] = field(default_factory=FrozenMapping)
    provenance: SemanticProvenanceV1 = field(
        default_factory=lambda: SemanticProvenanceV1.unknown_all(EVOLUTION_RUNTIME_STATE_FIELDS)
    )
    version: str = field(default=EVOLUTION_RUNTIME_STATE_VERSION, init=False)
    VERSION: ClassVar[str] = EVOLUTION_RUNTIME_STATE_VERSION

    def __post_init__(self) -> None:
        if self.card_id <= 0:
            raise ContractError("evolution runtime card_id must be positive")
        object.__setattr__(self, "phase", _enum(EvolutionPhase, self.phase, "evolution phase"))
        _nonnegative(self, "deck_slot cycle_required cycle_remaining deployments_in_cycle", "evolution ")
        if self.deck_slot is not None and self.deck_slot > 7:
            raise ContractError("evolution deck_slot must be in 0..7")
        object.__setattr__(self, "attributes", frozen_mapping(self.attributes))
        _set_provenance(self, "provenance", EVOLUTION_RUNTIME_STATE_FIELDS, "evolution runtime state")

    STRICT_LABEL: ClassVar[str] = "evolution runtime state"
