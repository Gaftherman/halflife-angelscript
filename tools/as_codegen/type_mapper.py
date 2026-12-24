import fnmatch
import re
from dataclasses import dataclass
from typing import Dict, Optional


def normalize_canonical_type(raw: str) -> str:
    s = raw.strip()
    s = re.sub(r"\b(struct|class|enum)\s+", "", s)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"\s*\*\s*", " *", s)
    s = re.sub(r"\s*&\s*", " &", s)
    s = re.sub(r"\s*,\s*", ", ", s)
    return s.strip()


@dataclass(frozen=True)
class MappedType:
    as_type: str
    cpp_kind: str
    cpp_type: str
    raw_type: str


class TypeMapper:
    def __init__(self, types_config: Dict):
        self._mappings: Dict[str, Dict] = types_config.get("type_mappings", {})
        self._excluded_patterns = list(types_config.get("excluded_field_patterns", []))

    def is_field_excluded(self, field_name: str) -> bool:
        for pat in self._excluded_patterns:
            if fnmatch.fnmatch(field_name, pat):
                return True
        return False

    def map_type(self, raw_type: str, canonical_type, allow_enum: bool = True) -> Optional[MappedType]:
        raw = raw_type.strip()
        canon_spelling = normalize_canonical_type(canonical_type.spelling)
        kind_name = canonical_type.kind.name

        if raw in self._mappings:
            entry = self._mappings[raw]
            return MappedType(entry["as_type"], entry["cpp_kind"], entry["cpp_type"], raw)

        if canon_spelling in self._mappings:
            entry = self._mappings[canon_spelling]
            return MappedType(entry["as_type"], entry["cpp_kind"], entry["cpp_type"], raw)

        for key, entry in self._mappings.items():
            if raw.endswith(" " + key):
                return MappedType(entry["as_type"], entry["cpp_kind"], entry["cpp_type"], raw)

        if kind_name == "VOID":
            return MappedType("void", "Void", "void", raw)
        if kind_name == "BOOL":
            return MappedType("bool", "Bool", "bool", raw)
        if kind_name == "FLOAT":
            return MappedType("float", "Float", "float", raw)
        if kind_name == "INT":
            return MappedType("int", "Int", canon_spelling, raw)
        if allow_enum and kind_name == "ENUM":
            return MappedType("int", "Enum", canon_spelling, raw)
        return None

    def map_field_cursor(self, field_cursor) -> Optional[MappedType]:
        if field_cursor.is_bitfield():
            return None
        mapped = self.map_type(field_cursor.type.spelling, field_cursor.type.get_canonical(), allow_enum=True)
        if mapped is None or mapped.cpp_kind in ("Void", "EntVarsPtr"):
            return None
        return mapped
