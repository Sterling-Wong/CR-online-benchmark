"""Placement footprint facts shared with MoonlightCR's public observation."""

from dataclasses import dataclass

from .building_placement_profiles import BUILDING_PLACEMENT_PROFILES


@dataclass(frozen=True, slots=True)
class Footprint:
    width_tiles: int
    height_tiles: int

    @property
    def model_subcell_offset(self):
        return (
            0.5 if self.width_tiles % 2 == 0 else 0.0,
            0.5 if self.height_tiles % 2 == 0 else 0.0,
        )


FOOTPRINTS = {
    card_id: Footprint(profile.footprint_width_tiles, profile.footprint_height_tiles)
    for card_id, profile in BUILDING_PLACEMENT_PROFILES.items()
    if profile.exact_rectangle
}


def native_building_footprint(card):
    return FOOTPRINTS.get(card["card_id"])
