"""CRForge action and pending action records extracted from MoonlightCR."""

from __future__ import annotations

from collections.abc import Mapping
from dataclasses import dataclass, field
from enum import Enum
from typing import Any, ClassVar

from .card_contracts import TargetKind
from .contract_base import (
    ContractError, ContractMixin, FrozenMapping, _enum, _pair, _version, frozen_mapping,
)

ACTION_VERSION = "action.v1"


BOARD_WIDTH = 18


BOARD_HEIGHT = 32


class ActionKind(str, Enum):
    WAIT = "wait"
    WAIT_UNTIL_AFFORDABLE = "wait_until_affordable"
    PLAY_CARD = "play_card"
    ACTIVATE_ABILITY = "activate_ability"


@dataclass(frozen=True, slots=True)
class ActionV1(ContractMixin):
    owner: int
    kind: ActionKind
    hand_slot: int | None = None
    card_id: int | None = None
    source_entity: int | None = None
    ability_id: str | None = None
    target_kind: TargetKind = TargetKind.NONE
    target_grid: tuple[int, int] | None = None
    target_entity: int | None = None
    subcell_offset: tuple[float, float] | None = None
    execute_offset_ticks: int = 0
    next_decision_ticks: int = 1
    requested_at_ms: int | None = None
    generated_at_ms: int | None = None
    action_id: str | None = None
    metadata: Mapping[str, Any] = field(default_factory=FrozenMapping)
    version: str = field(default=ACTION_VERSION, init=False)
    VERSION: ClassVar[str] = ACTION_VERSION

    def __post_init__(self) -> None:
        object.__setattr__(self, "kind", _enum(ActionKind, self.kind, "action kind"))
        object.__setattr__(self, "target_kind", _enum(TargetKind, self.target_kind, "target kind"))
        if self.owner not in (0, 1):
            raise ContractError("action owner must be 0 or 1")
        if self.execute_offset_ticks < 0:
            raise ContractError("execute_offset_ticks must be non-negative")
        if self.next_decision_ticks < 1:
            raise ContractError("next_decision_ticks must be positive")
        if self.hand_slot is not None and not 0 <= self.hand_slot < 4:
            raise ContractError("hand_slot must be in 0..3")
        if self.card_id is not None and self.card_id <= 0:
            raise ContractError("card_id must be positive")
        if self.source_entity is not None and self.source_entity < 0:
            raise ContractError("source_entity must be non-negative")
        if self.target_entity is not None and self.target_entity < 0:
            raise ContractError("target_entity must be non-negative")
        grid = _pair(self.target_grid, cast=int)
        offset = _pair(self.subcell_offset, cast=float)
        object.__setattr__(self, "target_grid", grid)
        object.__setattr__(self, "subcell_offset", offset)
        if grid is not None and not (0 <= grid[0] < BOARD_WIDTH and 0 <= grid[1] < BOARD_HEIGHT):
            raise ContractError(f"target_grid must be inside {BOARD_WIDTH}x{BOARD_HEIGHT}")
        if offset is not None and any(not -0.5 <= item <= 0.5 for item in offset):
            raise ContractError("subcell_offset values must be in [-0.5, 0.5]")
        grid_targets = {TargetKind.GRID, TargetKind.AREA_CENTER, TargetKind.DIRECTION}
        entity_targets = {TargetKind.FRIENDLY_ENTITY, TargetKind.ENEMY_ENTITY}
        if self.target_kind in grid_targets and grid is None:
            raise ContractError(f"{self.target_kind.value} actions require target_grid")
        if self.target_kind in entity_targets and self.target_entity is None:
            raise ContractError(f"{self.target_kind.value} actions require target_entity")
        if self.target_kind == TargetKind.NONE and (grid is not None or self.target_entity is not None):
            raise ContractError("target_kind=none cannot carry a target")
        if self.kind == ActionKind.PLAY_CARD and self.hand_slot is None:
            raise ContractError("play_card requires hand_slot")
        if self.kind == ActionKind.WAIT_UNTIL_AFFORDABLE and self.hand_slot is None:
            raise ContractError("wait_until_affordable requires hand_slot")
        if self.kind == ActionKind.ACTIVATE_ABILITY and self.source_entity is None:
            raise ContractError("activate_ability requires source_entity")
        if self.kind == ActionKind.WAIT and any(
            item is not None for item in (self.hand_slot, self.card_id, self.source_entity, self.ability_id)
        ):
            raise ContractError("wait actions cannot carry a source")
        object.__setattr__(self, "metadata", frozen_mapping(self.metadata))

    @classmethod
    def wait(cls, owner: int, ticks: int = 1, **kwargs: Any) -> "ActionV1":
        return cls(owner=owner, kind=ActionKind.WAIT, next_decision_ticks=ticks, **kwargs)

    @classmethod
    def play(cls, owner: int, hand_slot: int, grid: tuple[int, int], **kwargs: Any) -> "ActionV1":
        return cls(
            owner=owner,
            kind=ActionKind.PLAY_CARD,
            hand_slot=hand_slot,
            target_kind=TargetKind.GRID,
            target_grid=grid,
            **kwargs,
        )

    @classmethod
    def from_mapping(cls, value: Mapping[str, Any]) -> "ActionV1":
        _version(value, ACTION_VERSION)
        target = value.get("target")
        target_grid = value.get("target_grid")
        target_entity = value.get("target_entity", value.get("target_entity_id"))
        if isinstance(target, Mapping):
            target_grid = target_grid if target_grid is not None else target.get("grid")
            target_entity = target_entity if target_entity is not None else target.get("entity")
        return cls(
            owner=int(value["owner"]),
            kind=value.get("kind", value.get("candidate", ActionKind.WAIT.value)),
            hand_slot=value.get("hand_slot"),
            card_id=value.get("card_id"),
            source_entity=value.get("source_entity", value.get("source_entity_id")),
            ability_id=value.get("ability_id"),
            target_kind=value.get("target_kind", TargetKind.NONE.value),
            target_grid=target_grid,
            target_entity=target_entity,
            subcell_offset=value.get("subcell_offset", value.get("target_offset")),
            execute_offset_ticks=int(value.get("execute_offset_ticks", 0)),
            next_decision_ticks=int(value.get("next_decision_ticks", 1)),
            requested_at_ms=value.get("requested_at_ms"),
            generated_at_ms=value.get("generated_at_ms"),
            action_id=value.get("action_id"),
            metadata=value.get("metadata", {}),
        )


@dataclass(frozen=True, slots=True)
class PendingActionV1(ContractMixin):
    action: ActionV1
    requested_tick: int
    expected_execution_tick: int
    generated_at_ms: int | None = None
    requested_at_ms: int | None = None
    inference_end_ms: int | None = None
    server_apply_ms: int | None = None
    status: str = "queued"
    VERSION: ClassVar[str] = "pending-action.v1"

    def __post_init__(self) -> None:
        if not isinstance(self.action, ActionV1):
            object.__setattr__(self, "action", ActionV1.from_mapping(self.action))
        if self.requested_tick < 0 or self.expected_execution_tick < self.requested_tick:
            raise ContractError("pending action execution precedes request")

    @classmethod
    def from_mapping(cls, value: Mapping[str, Any]) -> "PendingActionV1":
        return cls(
            action=ActionV1.from_mapping(value["action"]),
            requested_tick=int(value["requested_tick"]),
            expected_execution_tick=int(value["expected_execution_tick"]),
            generated_at_ms=value.get("generated_at_ms"),
            requested_at_ms=value.get("requested_at_ms"),
            inference_end_ms=value.get("inference_end_ms"),
            server_apply_ms=value.get("server_apply_ms"),
            status=str(value.get("status", "queued")),
        )
