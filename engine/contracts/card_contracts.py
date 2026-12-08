"""Target coordinates supported by the original MoonlightCR action contract."""

from enum import Enum

class TargetKind(str, Enum):
    NONE = "none"
    GRID = "grid"
    FRIENDLY_ENTITY = "friendly_entity"
    ENEMY_ENTITY = "enemy_entity"
    DIRECTION = "direction"
    AREA_CENTER = "area_center"
