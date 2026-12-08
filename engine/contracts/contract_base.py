"""Immutable wire serialization, shared contract validation and evidence records."""

from __future__ import annotations

from collections.abc import Iterable, Iterator, Mapping, Sequence
from dataclasses import dataclass, field, fields, is_dataclass
from enum import Enum
from functools import cache
import hashlib
import json
import math
from types import MappingProxyType
from typing import Any, ClassVar, TypeVar


SEMANTIC_PROVENANCE_VERSION = "semantic-provenance.v1"


class SemanticEvidenceLevel(str, Enum):
    """How one runtime field was obtained.

    Only ``native_authoritative`` is strong enough for native golden tests.
    Derived/static values remain useful training features, but callers must opt
    into them explicitly.  ``unknown`` is never coerced to a gameplay value.
    """

    NATIVE_AUTHORITATIVE = "native_authoritative"
    NATIVE_DERIVED = "native_derived"
    STATIC_DECLARED = "static_declared"
    NOT_APPLICABLE = "not_applicable"
    UNKNOWN = "unknown"


class ContractError(ValueError):
    """Raised when a versioned contract is malformed or leaks private state."""


class FrozenMapping(Mapping[str, Any]):
    """Small recursively immutable mapping with deterministic equality/hash."""

    __slots__ = ("_data", "_hash")

    def __init__(self, value: Mapping[str, Any] | None = None) -> None:
        # Inline _freeze's and str()'s identity cases (str keys, scalar values).
        passthrough = _FREEZE_PASSTHROUGH_TYPES
        data = {
            (key if type(key) is str else str(key)): (item if type(item) in passthrough else _freeze(item))
            for key, item in (value or {}).items()
        }
        self._data = MappingProxyType(data)
        self._hash: int | None = None

    def __getitem__(self, key: str) -> Any:
        return self._data[key]

    def __iter__(self) -> Iterator[str]:
        return iter(self._data)

    def __len__(self) -> int:
        return len(self._data)

    # Delegate the read-only Mapping mixins to the backing proxy.  The inherited
    # versions route every key through ``__getitem__`` in Python; results and
    # iteration order are identical (hot in observe/tensorize).
    def __contains__(self, key: object) -> bool:
        return key in self._data

    def get(self, key: str, default: Any = None) -> Any:
        return self._data.get(key, default)

    def keys(self):  # type: ignore[override]
        return self._data.keys()

    def items(self):  # type: ignore[override]
        return self._data.items()

    def values(self):  # type: ignore[override]
        return self._data.values()

    def __repr__(self) -> str:
        return f"FrozenMapping({dict(self._data)!r})"

    def __hash__(self) -> int:
        if self._hash is None:
            self._hash = hash(canonical_json(self))
        return self._hash

    def __copy__(self) -> "FrozenMapping":
        return self

    def __deepcopy__(self, memo: dict[int, Any]) -> "FrozenMapping":
        # FrozenMapping recursively freezes every child at construction time,
        # so sharing it across an in-process snapshot is safe.  Returning the
        # same object also prevents copy.deepcopy from descending into the
        # intentionally non-pickleable MappingProxyType backing store.
        memo[id(self)] = self
        return self


_FREEZE_PASSTHROUGH_TYPES = frozenset({str, int, float, bool, type(None), FrozenMapping})


def _freeze(value: Any) -> Any:
    # Exact-type fast paths skip the ABC isinstance checks below; they return
    # exactly what the general branches would (subclasses still take those).
    value_type = type(value)
    if value_type in _FREEZE_PASSTHROUGH_TYPES:
        return value
    if value_type is dict or value_type is MappingProxyType:
        return FrozenMapping(value)
    if value_type is tuple or value_type is list:
        return tuple([_freeze(item) for item in value])
    if isinstance(value, FrozenMapping):
        return value
    if isinstance(value, Mapping):
        return FrozenMapping(value)
    if isinstance(value, (list, tuple)):
        return tuple(_freeze(item) for item in value)
    if isinstance(value, (set, frozenset)):
        return tuple(sorted((_freeze(item) for item in value), key=repr))
    return value


def frozen_mapping(value: Mapping[str, Any] | None = None) -> FrozenMapping:
    # ``type(...) is`` first: FrozenMapping is an ABC, so isinstance is a Python-level call.
    return value if type(value) is FrozenMapping or isinstance(value, FrozenMapping) else FrozenMapping(value)


@cache
def _serialization_fields(kind: type) -> tuple[str, ...]:
    return tuple(item.name for item in fields(kind))


def to_json_value(value: Any) -> Any:
    """Convert a rule contract or nested field to its persisted JSON value."""
    # Most values in masks and observations are scalar leaves. Handle them
    # before expensive dataclass/Mapping introspection, preserving wire values.
    kind=type(value)
    if kind in (str,int,bool,type(None)):
        return value
    if kind is float:
        if not math.isfinite(value):
            raise ContractError("NaN and infinity are forbidden in persisted contracts")
        return value
    if kind is tuple or kind is list:
        return [to_json_value(item) for item in value]
    if kind is dict or kind is FrozenMapping:
        # Canonical JSON sorts the completed mapping once at the wire boundary.
        return {str(key): to_json_value(item) for key, item in value.items()}
    if kind is SemanticProvenanceV1:
        # __post_init__ already normalizes evidence enums and source strings.
        # These small contracts occur inside every public runtime field.
        return {'field_evidence': {name: level.value for name, level in value.field_evidence.items()},
                'source_fields': {name: list(paths) for name, paths in value.source_fields.items()},
                'observed_tick': to_json_value(value.observed_tick), 'notes': list(value.notes),
                'version': value.version}
    if isinstance(value, Enum):
        return value.value
    if is_dataclass(value) and not isinstance(value, type):
        return {name: to_json_value(getattr(value, name)) for name in _serialization_fields(kind)}
    if isinstance(value, Mapping):
        return {str(key): to_json_value(item) for key, item in value.items()}
    if isinstance(value, (tuple, list)):
        return [to_json_value(item) for item in value]
    if isinstance(value, (set, frozenset)):
        return [to_json_value(item) for item in sorted(value, key=repr)]
    if isinstance(value, float) and not math.isfinite(value):
        raise ContractError("NaN and infinity are forbidden in persisted contracts")
    if value is None or isinstance(value, (str, int, float, bool)):
        return value
    raise ContractError(f"unsupported contract value: {type(value).__name__}")


def canonical_json(value: Any) -> str:
    """Return the byte-stable UTF-8 JSON representation used for hashes."""

    return json.dumps(to_json_value(value), ensure_ascii=False, allow_nan=False, sort_keys=True, separators=(",", ":"))


def content_hash(value: Any) -> str:
    return hashlib.sha256(canonical_json(value).encode("utf-8")).hexdigest()


class ContractMixin:
    """Common stable serialization for all public contracts."""

    VERSION: ClassVar[str]

    def to_dict(self) -> dict[str, Any]:
        return to_json_value(self)

    def to_json(self, *, pretty: bool = False) -> str:
        if not pretty:
            return canonical_json(self)
        return json.dumps(self.to_dict(), ensure_ascii=False, allow_nan=False, sort_keys=True, indent=2)

    def content_hash(self) -> str:
        return content_hash(self)


# A str-valued Enum is neither a Mapping nor a sequence/set, so _freeze returns it
# unchanged; evidence levels are frozen hundreds of times per observation.
_FREEZE_PASSTHROUGH_TYPES = _FREEZE_PASSTHROUGH_TYPES | {SemanticEvidenceLevel}


E = TypeVar("E", bound=Enum)


def _enum(enum_type: type[E], value: E | str, label: str) -> E:
    if isinstance(value, enum_type):
        return value
    try:
        return enum_type(str(value))
    except ValueError as error:
        allowed = ", ".join(item.value for item in enum_type)
        raise ContractError(f"{label} must be one of: {allowed}") from error


def _version(mapping: Mapping[str, Any], expected: str) -> None:
    actual = mapping.get("version")
    if actual != expected:
        raise ContractError(f"expected contract {expected!r}, got {actual!r}")


def _strict_contract_mapping(
    value: Mapping[str, Any], *, expected_version: str, allowed_fields: Iterable[str], label: str
) -> dict[str, Any]:
    """Validate a canonical nested contract without silently dropping fields."""

    _version(value, expected_version)
    allowed = set(allowed_fields)
    unknown = sorted(set(value).difference(allowed))
    if unknown:
        raise ContractError(f"unknown {label} fields: {', '.join(unknown)}")
    data = dict(value)
    data.pop("version", None)
    return data


@cache
def _contract_field_names(cls: type) -> frozenset[str]:
    return frozenset(item.name for item in fields(cls))


class StrictContractMixin(ContractMixin):
    """Use the dataclass declaration as the canonical wire field inventory."""

    STRICT_LABEL: ClassVar[str]

    @classmethod
    def from_mapping(cls, value: Mapping[str, Any]):
        return cls(
            **_strict_contract_mapping(
                value, expected_version=cls.VERSION, allowed_fields=_contract_field_names(cls), label=cls.STRICT_LABEL
            )
        )


def _set_contract(instance: Any, name: str, contract: type) -> None:
    value = getattr(instance, name)
    if value is not None and not isinstance(value, contract):
        object.__setattr__(instance, name, contract.from_mapping(value))


def _set_contracts(instance: Any, name: str, contract: type) -> None:
    object.__setattr__(
        instance,
        name,
        tuple(item if isinstance(item, contract) else contract.from_mapping(item) for item in getattr(instance, name)),
    )


def _optional_contract(contract: type, value: Any) -> Any:
    return None if value is None else contract.from_mapping(value)


def _contract_sequence(contract: type, values: Iterable[Any]) -> tuple:
    return tuple(contract.from_mapping(value) for value in values)


def _set_provenance(instance: Any, name: str, required: Iterable[str], label: str) -> None:
    object.__setattr__(instance, name, _semantic_provenance(getattr(instance, name), required, label=label))


@cache
def _split_names(names: str) -> tuple[str, ...]:
    # Field lists are string literals; split each one once.
    return tuple(names.split())


def _nonnegative(instance: Any, names: str, prefix: str = "") -> None:
    for name in _split_names(names):
        value = getattr(instance, name)
        if value is not None and value < 0:
            raise ContractError(f"{prefix}{name} must be non-negative")


def _int_tuple(value: Iterable[Any] | None) -> tuple[int, ...]:
    return tuple(int(item) for item in (value or ()))


def _pair(value: Sequence[Any] | None, *, cast: type = float) -> tuple[Any, Any] | None:
    if value is None:
        return None
    if len(value) != 2:
        raise ContractError("coordinate values must contain exactly two items")
    return (cast(value[0]), cast(value[1]))


@dataclass(frozen=True, slots=True)
class SemanticProvenanceV1(StrictContractMixin):
    """Per-field evidence and completeness for typed runtime state.

    Every enclosing state validates this mapping against its complete field
    universe.  Consequently an omitted native field is persisted as
    ``unknown`` instead of acquiring a dangerous default value.
    """

    field_evidence: Mapping[str, SemanticEvidenceLevel]
    source_fields: Mapping[str, tuple[str, ...]] = field(default_factory=FrozenMapping)
    observed_tick: int | None = None
    notes: tuple[str, ...] = ()
    version: str = field(default=SEMANTIC_PROVENANCE_VERSION, init=False)
    VERSION: ClassVar[str] = SEMANTIC_PROVENANCE_VERSION

    def __post_init__(self) -> None:
        # Exact-type check first: same result as _enum without formatting its label.
        evidence = {
            str(name): (
                value
                if type(value) is SemanticEvidenceLevel
                else _enum(SemanticEvidenceLevel, value, f"semantic evidence for {name}")
            )
            for name, value in self.field_evidence.items()
        }
        if not evidence or any(not name for name in evidence):
            raise ContractError("semantic provenance requires named fields")
        sources = {str(name): tuple(map(str, values)) for name, values in self.source_fields.items()}
        if not set(sources).issubset(evidence):
            raise ContractError("semantic provenance source_fields reference unknown fields")
        if self.observed_tick is not None and self.observed_tick < 0:
            raise ContractError("semantic provenance observed_tick must be non-negative")
        object.__setattr__(self, "field_evidence", frozen_mapping(evidence))
        object.__setattr__(self, "source_fields", frozen_mapping(sources))
        object.__setattr__(self, "notes", tuple(map(str, self.notes)))

    @property
    def unknown_fields(self) -> tuple[str, ...]:
        return tuple(
            sorted(name for name, evidence in self.field_evidence.items() if evidence == SemanticEvidenceLevel.UNKNOWN)
        )

    def validate_fields(self, expected: Iterable[str], *, label: str) -> None:
        # Field universes are module-level frozensets of str: already normalized.
        expected_set = _str_frozenset(expected) if type(expected) is frozenset else None
        if expected_set is None:
            expected_set = {str(item) for item in expected}
        actual = self.field_evidence.keys()
        if actual != expected_set:
            actual = set(actual)
            missing = sorted(expected_set.difference(actual))
            extra = sorted(actual.difference(expected_set))
            raise ContractError(f"{label} provenance must cover every field exactly; missing={missing}, extra={extra}")

    def assert_known(
        self,
        fields_required: Iterable[str],
        *,
        label: str,
        require_native: bool = False,
        require_authoritative: bool = False,
    ) -> None:
        required = tuple(str(item) for item in fields_required)
        allowed = {
            SemanticEvidenceLevel.NATIVE_AUTHORITATIVE,
            SemanticEvidenceLevel.NATIVE_DERIVED,
            SemanticEvidenceLevel.STATIC_DECLARED,
        }
        if require_native:
            allowed.discard(SemanticEvidenceLevel.STATIC_DECLARED)
        if require_authoritative:
            allowed = {SemanticEvidenceLevel.NATIVE_AUTHORITATIVE}
        unavailable = sorted(
            name for name in required if self.field_evidence.get(name, SemanticEvidenceLevel.UNKNOWN) not in allowed
        )
        if unavailable:
            raise ContractError(
                f"{label} fails closed; required semantic fields unavailable: " + ", ".join(unavailable)
            )

    @classmethod
    def unknown_all(cls, fields_required: Iterable[str]) -> "SemanticProvenanceV1":
        return _unknown_provenance(cls, tuple(str(name) for name in sorted(fields_required)))

    STRICT_LABEL: ClassVar[str] = "semantic provenance"


@cache
def _unknown_provenance(kind, names):
    # This contract and all nested values are immutable; defaults can be shared.
    return kind({name: SemanticEvidenceLevel.UNKNOWN for name in names})


@cache
def _str_frozenset(values: frozenset) -> frozenset[str] | None:
    return values if all(type(item) is str for item in values) else None


def _semantic_provenance(
    value: SemanticProvenanceV1 | Mapping[str, Any], expected: Iterable[str], *, label: str
) -> SemanticProvenanceV1:
    result = value if isinstance(value, SemanticProvenanceV1) else SemanticProvenanceV1.from_mapping(value)
    result.validate_fields(expected, label=label)
    return result


def _mapping_provenance(value: Any, expected: Iterable[str]) -> SemanticProvenanceV1:
    return SemanticProvenanceV1.unknown_all(expected) if value is None else SemanticProvenanceV1.from_mapping(value)


_ABSENT_EVIDENCE = frozenset({SemanticEvidenceLevel.UNKNOWN, SemanticEvidenceLevel.NOT_APPLICABLE})
_POSITIVE_EVIDENCE = frozenset(
    {
        SemanticEvidenceLevel.NATIVE_AUTHORITATIVE,
        SemanticEvidenceLevel.NATIVE_DERIVED,
        SemanticEvidenceLevel.STATIC_DECLARED,
    }
)


def _require_presence_evidence(
    present: bool, evidence: SemanticEvidenceLevel, present_error: str, absent_error: str | None = None
) -> None:
    if present and evidence in _ABSENT_EVIDENCE:
        raise ContractError(present_error)
    if not present and absent_error and evidence in _POSITIVE_EVIDENCE:
        raise ContractError(absent_error)
