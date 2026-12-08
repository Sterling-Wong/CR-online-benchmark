"""Facts available to a single policy at a decision boundary."""
from collections.abc import Mapping, Sequence
from dataclasses import dataclass

@dataclass(frozen=True, slots=True)
class CardPlacement:
    card_id: int
    elixir_cost: float
    cells: Sequence[Sequence[bool]]


@dataclass(frozen=True, slots=True)
class LegalActions:
    """Seat-local inputs needed to decode a decision into a game action."""
    hand_slots: tuple[bool, ...]
    placements: Mapping[int, CardPlacement]
    ability_sources: tuple[int, ...]


