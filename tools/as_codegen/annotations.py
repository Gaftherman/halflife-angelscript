import re
from dataclasses import dataclass, field
from typing import List, Set


_TAG_RE = re.compile(r"^\s*([a-zA-Z_][a-zA-Z0-9_]*)\s*(?:\((.*)\))?\s*$")


@dataclass
class ReflectionAnnotation:
    kind: str
    args: List[str] = field(default_factory=list)
    flags: Set[str] = field(default_factory=set)

    @property
    def entity_name(self) -> str:
        if self.kind == "as_entity" and self.args:
            return self.args[0].strip().strip('"')
        return ""

    @property
    def expose_all(self) -> bool:
        return "expose_all" in self.flags

    @property
    def hook_virtuals(self) -> bool:
        return "hook_virtuals" in self.flags

    @property
    def replaceable(self) -> bool:
        return "replaceable" in self.flags

    @property
    def is_ignored(self) -> bool:
        return self.kind == "as_ignore"


def parse_annotation_string(raw: str) -> ReflectionAnnotation:
    match = _TAG_RE.match(raw)
    if not match:
        return ReflectionAnnotation(kind="unknown", args=[raw.strip()])
    kind = match.group(1)
    body = match.group(2) or ""
    args = [part.strip() for part in body.split(",") if part.strip()]
    flags: Set[str] = set()
    if kind == "as_entity":
        flags.update(a for a in args[1:])
    else:
        flags.update(args)
    return ReflectionAnnotation(kind=kind, args=args, flags=flags)


def read_cursor_annotations(cursor) -> List[ReflectionAnnotation]:
    out: List[ReflectionAnnotation] = []
    for child in cursor.get_children():
        if child.kind.name == "ANNOTATE_ATTR":
            text = (child.spelling or "").strip()
            if text.startswith("as_"):
                out.append(parse_annotation_string(text))
    return out
