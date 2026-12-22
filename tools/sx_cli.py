#!/usr/bin/env python3
"""SxIL2CPP_v2 Unified Offline Zero-Pip CLI (`tools/sx_cli.py`).

Standard-library ONLY (Python 3.10+, zero `pip install`, Windows/Linux/macOS):
  1. diff    -- Semantic obfuscated/renamed class, field & method matcher + Broken Binding Report
  2. sdkgen  -- Warning-free C++20 Sx::Mirror / offsets generator + --matrix cross-platform intersection
  3. export  -- Script exporter for IDA, Ghidra, Binary Ninja, x64dbg, Cheat Engine, and Frida
  4. connect -- Interactive REPL & single-shot HTTP JSON-RPC / streaming dump client for Sx::DevBridge
"""

from __future__ import annotations

import argparse
import collections
import dataclasses
import hashlib
import json
import math
import os
from pathlib import Path
import re
import socket
import sys
import time
from typing import Any
import urllib.error
import urllib.parse
import urllib.request

# =============================================================================
# 1. Shared Schema Loader, Obfuscation Classifier & Type Normalization
# =============================================================================

PRIMITIVE_TYPES = frozenset({
    "Void", "Boolean", "Char", "SByte", "Byte",
    "Int16", "UInt16", "Int32", "UInt32", "Int64", "UInt64",
    "Single", "Double", "String", "TypedReference", "IntPtr", "UIntPtr", "Object",
})

CPP_KEYWORDS = frozenset({
    "alignas", "alignof", "and", "and_eq", "asm", "atomic_cancel", "atomic_commit",
    "atomic_noexcept", "auto", "bitand", "bitor", "bool", "break", "case", "catch",
    "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const",
    "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await",
    "co_return", "co_yield", "decltype", "default", "delete", "do", "double",
    "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false", "float",
    "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace",
    "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq",
    "private", "protected", "public", "reflexpr", "register", "reinterpret_cast",
    "requires", "return", "short", "signed", "sizeof", "static", "static_assert",
    "static_cast", "struct", "switch", "synchronized", "template", "this",
    "thread_local", "throw", "true", "try", "typedef", "typeid", "typename",
    "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t",
    "while", "xor", "xor_eq", "override", "final", "import", "module",
    "min", "max", "near", "far", "interface", "IN", "OUT", "NULL", "TRUE", "FALSE",
    "GetObject", "SendMessage", "CreateWindow", "Yield", "MemoryBarrier",
})

MIRROR_RESERVED_NAMES = frozenset({
    "kIsSxMirror", "MirrorBase", "BaseHandle", "DerivedType", "RawPtrType",
    "ClassBinding", "StaticClass", "Raw", "Valid", "IsAlive", "AsObject", "AsBase",
    "AsUnityObject", "IsInstance", "Is", "As", "Cast", "CastUnchecked", "New",
    "GetTransform", "GetGameObject", "Tag", "Enabled", "SetEnabled", "IsActiveAndEnabled",
})

_CONFUSABLE_CHARS = frozenset("Il1O0o")
_BEEBYTE_RE = re.compile(r"^[A-Z]{9,}$")
_IDENT_CLEAN_RE = re.compile(r"[^A-Za-z0-9_]")


def is_non_ascii(name: str) -> bool:
    return any(ord(ch) < 0x20 or ord(ch) >= 0x7F for ch in name)


def is_likely_obfuscated(name: str) -> bool:
    """Matches Sx::NameClassifier heuristics for non-ASCII, BeeByte, confusable & high-entropy names."""
    if not name:
        return True
    if is_non_ascii(name):
        return True
    if name.startswith("<") or "$" in name:
        return False
    leaf = name.rsplit(".", 1)[-1]
    leaf = re.sub(r"`\d+$", "", leaf)
    if not leaf:
        return True
    if len(leaf) >= 6 and all(ch in _CONFUSABLE_CHARS for ch in leaf):
        return True
    if _BEEBYTE_RE.match(leaf):
        vowels = sum(1 for ch in leaf if ch in "AEIOU")
        if vowels <= 1 or len(leaf) == 11:
            return True
    if len(leaf) >= 12 and leaf.isalpha() and leaf.isupper():
        counts = collections.Counter(leaf)
        entropy = -sum((c / len(leaf)) * math.log2(c / len(leaf)) for c in counts.values())
        if entropy >= 3.1:
            return True
    return False


def is_compiler_generated(name: str) -> bool:
    return bool(name) and (name.startswith("<") or "__BackingField" in name or name.startswith("$"))


def short_type_name(type_name: str) -> str:
    """Strip namespace from a qualified type name while preserving generics/arrays/pointers."""
    if not type_name:
        return "UnknownType"
    if type_name in PRIMITIVE_TYPES:
        return type_name
    suffix = ""
    base = type_name
    while base.endswith("[]") or base.endswith("*"):
        if base.endswith("[]"):
            suffix = "[]" + suffix
            base = base[:-2]
        else:
            suffix = "*" + suffix
            base = base[:-1]
    lt = base.find("<")
    if lt != -1 and base.endswith(">"):
        head = base[:lt].rsplit(".", 1)[-1]
        args = _split_generic_args(base[lt + 1 : -1])
        return f"{head}<{', '.join(short_type_name(a) for a in args)}>{suffix}"
    return f"{base.rsplit('.', 1)[-1]}{suffix}"


def _split_generic_args(text: str) -> list[str]:
    args: list[str] = []
    depth = 0
    start = 0
    for idx, ch in enumerate(text):
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        elif ch == "," and depth == 0:
            args.append(text[start:idx].strip())
            start = idx + 1
    tail = text[start:].strip()
    if tail:
        args.append(tail)
    return args


def load_dump(path: str | Path) -> dict[str, Any]:
    p = Path(path)
    with p.open("r", encoding="utf-8") as fh:
        data = json.load(fh)
    if not isinstance(data, dict) or "classes" not in data:
        raise ValueError(f"{p}: not a valid SxIL2CPP dump.json (missing 'classes')")
    return data


def platform_label(dump: dict[str, Any], fallback: str = "dump") -> str:
    meta = dump.get("meta") or {}
    plat = meta.get("platform") or "unknown"
    arch = meta.get("arch") or "unknown"
    ver = meta.get("version") or ""
    if ver:
        return f"{plat}/{arch}@{ver}"
    return f"{plat}/{arch}" if plat != "unknown" else fallback


def dump_image_names(dump: dict[str, Any]) -> list[str]:
    out: list[str] = []
    for img in dump.get("images") or []:
        if isinstance(img, dict):
            out.append(str(img.get("name", "")))
        else:
            out.append(str(img))
    return out


class DumpIndex:
    """Fast lookup tables & semantic type normalizer over a loaded dump.json."""

    def __init__(self, dump: dict[str, Any]) -> None:
        self.dump = dump
        self.meta: dict[str, Any] = dump.get("meta") or {}
        self.classes: list[dict[str, Any]] = dump.get("classes") or []
        self.by_fullname: dict[str, dict[str, Any]] = {}
        self.by_image_fullname: dict[tuple[str, str], dict[str, Any]] = {}
        self.by_short_name: dict[str, list[dict[str, Any]]] = collections.defaultdict(list)
        for cls in self.classes:
            fn = cls.get("fullName") or cls.get("name") or ""
            img = cls.get("image") or ""
            if fn and fn not in self.by_fullname:
                self.by_fullname[fn] = cls
            self.by_image_fullname[(img, fn)] = cls
            short = cls.get("name") or ""
            if short:
                self.by_short_name[short].append(cls)

    def semantic_tag(self, cls: dict[str, Any]) -> str:
        if cls.get("isEnum"):
            return "OBF_ENUM"
        if cls.get("isInterface"):
            return "OBF_IFACE"
        parent = cls.get("parent") or ""
        if parent in ("System.Delegate", "System.MulticastDelegate", "Delegate", "MulticastDelegate"):
            return "OBF_DELEGATE"
        if cls.get("isValueType"):
            return "OBF_STRUCT"
        return "OBF_CLASS"

    def normalize_type(self, type_name: str | None, rename_map: dict[str, str] | None = None) -> str:
        if not type_name:
            return "UnknownType"
        if type_name in PRIMITIVE_TYPES:
            return type_name
        suffix = ""
        base = type_name
        while base.endswith("[]") or base.endswith("*"):
            if base.endswith("[]"):
                suffix = "[]" + suffix
                base = base[:-2]
            else:
                suffix = "*" + suffix
                base = base[:-1]
        lt = base.find("<")
        if lt != -1 and base.endswith(">"):
            head = self.normalize_type(base[:lt], rename_map)
            args = [self.normalize_type(a, rename_map) for a in _split_generic_args(base[lt + 1 : -1])]
            return f"{head}<{', '.join(args)}>{suffix}"
        if rename_map and base in rename_map:
            return f"{rename_map[base]}{suffix}"
        cls = self.by_fullname.get(base)
        if cls is not None:
            if is_likely_obfuscated(cls.get("name") or "") or is_likely_obfuscated(base):
                return f"{self.semantic_tag(cls)}{suffix}"
            return f"{base}{suffix}"
        if is_likely_obfuscated(base):
            return f"OBF_TYPE{suffix}"
        return f"{base}{suffix}"


# =============================================================================
# 2. Subcommand: `diff` (Semantic Matcher + Broken Binding Report)
# =============================================================================


def _multiset_jaccard(a: collections.Counter[Any], b: collections.Counter[Any]) -> float:
    if not a and not b:
        return 1.0
    if not a or not b:
        return 0.0
    inter = sum((a & b).values())
    union = sum((a | b).values())
    return inter / union if union else 1.0


def _set_jaccard(a: set[Any], b: set[Any]) -> float:
    if not a and not b:
        return 1.0
    if not a or not b:
        return 0.0
    return len(a & b) / len(a | b)


def _lcs_ratio(seq_a: list[str], seq_b: list[str]) -> float:
    if not seq_a and not seq_b:
        return 1.0
    if not seq_a or not seq_b:
        return 0.0
    # Cap length for fast O(N*M) DP on huge classes
    a = seq_a[:64]
    b = seq_b[:64]
    prev = [0] * (len(b) + 1)
    for x in a:
        curr = [0] * (len(b) + 1)
        for j, y in enumerate(b, 1):
            curr[j] = prev[j - 1] + 1 if x == y else (prev[j] if prev[j] >= curr[j - 1] else curr[j - 1])
        prev = curr
    return (2.0 * prev[-1]) / (len(a) + len(b))


@dataclasses.dataclass
class ClassFingerprint:
    cls: dict[str, Any]
    full_name: str
    image: str
    parent_norm: str
    interfaces_norm: set[str]
    field_multiset: collections.Counter[tuple[bool, str]]
    field_seq: list[str]
    field_offsets: set[int]
    method_multiset: collections.Counter[tuple[bool, bool, str, tuple[str, ...]]]
    enum_values: set[Any]
    enum_pairs: set[tuple[str, Any]]
    declaring_norm: str
    instance_size: int
    token: int


def _build_fingerprint(
    idx: DumpIndex,
    cls: dict[str, Any],
    anchor_map: dict[str, str] | None = None,
) -> ClassFingerprint:
    parent = cls.get("parent") or ""
    parent_norm = idx.normalize_type(parent, anchor_map) if parent else ""
    interfaces_norm = {idx.normalize_type(i, anchor_map) for i in (cls.get("interfaces") or [])}
    decl = cls.get("declaringType") or ""
    decl_norm = idx.normalize_type(decl, anchor_map) if decl else ""

    field_ms: collections.Counter[tuple[bool, str]] = collections.Counter()
    field_seq: list[str] = []
    field_offsets: set[int] = set()
    enum_values: set[Any] = set()
    enum_pairs: set[tuple[str, Any]] = set()
    is_enum = bool(cls.get("isEnum"))

    for f in cls.get("fields") or []:
        t_norm = idx.normalize_type(f.get("type"), anchor_map)
        is_static = bool(f.get("isStatic"))
        is_lit = bool(f.get("isLiteral"))
        field_ms[(is_static, t_norm)] += 1
        if not is_static and not is_lit:
            field_seq.append(t_norm)
            off = f.get("offset")
            if isinstance(off, int) and off >= 0:
                field_offsets.add(off)
        if is_enum and is_lit:
            lv = f.get("literalValue")
            if lv is not None:
                enum_values.add(lv)
                fname = f.get("name") or ""
                if not is_likely_obfuscated(fname):
                    enum_pairs.add((fname, lv))

    method_ms: collections.Counter[tuple[bool, bool, str, tuple[str, ...]]] = collections.Counter()
    for m in cls.get("methods") or []:
        ret_norm = idx.normalize_type(m.get("returnType"), anchor_map)
        p_norm = tuple(idx.normalize_type(p.get("type"), anchor_map) for p in (m.get("params") or []))
        method_ms[(bool(m.get("isStatic")), bool(m.get("isVirtual")), ret_norm, p_norm)] += 1

    return ClassFingerprint(
        cls=cls,
        full_name=cls.get("fullName") or cls.get("name") or "",
        image=cls.get("image") or "",
        parent_norm=parent_norm,
        interfaces_norm=interfaces_norm,
        field_multiset=field_ms,
        field_seq=field_seq,
        field_offsets=field_offsets,
        method_multiset=method_ms,
        enum_values=enum_values,
        enum_pairs=enum_pairs,
        declaring_norm=decl_norm,
        instance_size=int(cls.get("instanceSize") or 0),
        token=int(cls.get("token") or 0),
    )


def _score_class_pair(a: ClassFingerprint, b: ClassFingerprint) -> tuple[float, list[str]]:
    if bool(a.cls.get("isEnum")) != bool(b.cls.get("isEnum")):
        return 0.0, []
    if bool(a.cls.get("isInterface")) != bool(b.cls.get("isInterface")):
        return 0.0, []
    if bool(a.cls.get("isValueType")) != bool(b.cls.get("isValueType")):
        return 0.0, []

    reasons: list[str] = []

    if a.cls.get("isEnum"):
        val_sim = _set_jaccard(a.enum_values, b.enum_values)
        pair_sim = _set_jaccard(a.enum_pairs, b.enum_pairs) if (a.enum_pairs or b.enum_pairs) else val_sim
        img_bonus = 1.0 if a.image == b.image else 0.0
        tok_bonus = 1.0 if (a.token and a.token == b.token) else 0.0
        score = 0.60 * val_sim + 0.25 * pair_sim + 0.10 * img_bonus + 0.05 * tok_bonus
        if val_sim >= 0.8:
            reasons.append(f"enumValues={val_sim:.2f}")
        if a.image == b.image:
            reasons.append("sameImage")
        return min(1.0, score), reasons

    w_sum = 0.0
    w_tot = 0.0

    # Parent match
    if a.parent_norm or b.parent_norm:
        w_tot += 0.16
        if a.parent_norm == b.parent_norm:
            w_sum += 0.16
            if a.parent_norm and a.parent_norm not in ("System.Object", "System.ValueType"):
                reasons.append(f"parent={a.parent_norm}")

    # Interfaces
    if a.interfaces_norm or b.interfaces_norm:
        w_tot += 0.10
        itf_sim = _set_jaccard(a.interfaces_norm, b.interfaces_norm)
        w_sum += 0.10 * itf_sim
        if itf_sim >= 0.5:
            reasons.append(f"interfaces={itf_sim:.2f}")

    # Field type multiset + ordered sequence
    if a.field_multiset or b.field_multiset:
        w_tot += 0.34
        f_ms = _multiset_jaccard(a.field_multiset, b.field_multiset)
        f_seq = _lcs_ratio(a.field_seq, b.field_seq)
        w_sum += 0.26 * f_ms + 0.08 * f_seq
        if f_ms >= 0.6:
            reasons.append(f"fields={f_ms:.2f}")

    # Method signature multiset
    if a.method_multiset or b.method_multiset:
        w_tot += 0.26
        m_ms = _multiset_jaccard(a.method_multiset, b.method_multiset)
        w_sum += 0.26 * m_ms
        if m_ms >= 0.6:
            reasons.append(f"methods={m_ms:.2f}")

    # Instance size & offset & token stability
    w_tot += 0.10
    stab = 0.0
    if a.instance_size and a.instance_size == b.instance_size:
        stab += 0.45
        reasons.append(f"size=0x{a.instance_size:x}")
    if a.field_offsets and b.field_offsets:
        stab += 0.35 * _set_jaccard(a.field_offsets, b.field_offsets)
    elif not a.field_offsets and not b.field_offsets:
        stab += 0.20
    if a.token and b.token:
        if a.token == b.token:
            stab += 0.20
            reasons.append("sameToken")
        elif abs(a.token - b.token) <= 16:
            stab += 0.10
    w_sum += 0.10 * min(1.0, stab)

    # Image & declaring type bonus
    w_tot += 0.04
    ctx = 0.0
    if a.image == b.image:
        ctx += 0.6
    if a.declaring_norm == b.declaring_norm:
        ctx += 0.4
    w_sum += 0.04 * ctx

    score = (w_sum / w_tot) if w_tot > 0 else 0.0
    return min(1.0, score), reasons


def match_classes_semantic(
    old_idx: DumpIndex,
    new_idx: DumpIndex,
    min_confidence: float = 0.55,
) -> tuple[list[dict[str, Any]], dict[str, tuple[dict[str, Any], float, float, list[str]]]]:
    """Returns (class_matches_list, old_full_name -> (new_cls, confidence, margin, reasons))."""
    matched_old: set[str] = set()
    matched_new: set[str] = set()
    mapping: dict[str, tuple[dict[str, Any], float, float, list[str]]] = {}
    anchor_map: dict[str, str] = {}

    # Pass 1: exact name anchors for non-obfuscated classes
    for old_cls in old_idx.classes:
        fn = old_cls.get("fullName") or old_cls.get("name") or ""
        img = old_cls.get("image") or ""
        if not fn or is_likely_obfuscated(old_cls.get("name") or ""):
            continue
        new_cls = new_idx.by_image_fullname.get((img, fn)) or new_idx.by_fullname.get(fn)
        if new_cls is not None:
            new_fn = new_cls.get("fullName") or new_cls.get("name") or ""
            if new_fn not in matched_new:
                if (
                    bool(old_cls.get("isEnum")) == bool(new_cls.get("isEnum"))
                    and bool(old_cls.get("isInterface")) == bool(new_cls.get("isInterface"))
                ):
                    matched_old.add(fn)
                    matched_new.add(new_fn)
                    anchor_map[fn] = new_fn
                    mapping[fn] = (new_cls, 1.0, 1.0, ["exactName"])

    # Pass 2: semantic bipartite matching on remaining classes
    unmatched_old = [
        _build_fingerprint(old_idx, c, anchor_map)
        for c in old_idx.classes
        if (c.get("fullName") or c.get("name") or "") not in matched_old
    ]
    unmatched_new = [
        _build_fingerprint(new_idx, c, None)
        for c in new_idx.classes
        if (c.get("fullName") or c.get("name") or "") not in matched_new
    ]

    # Group candidates by kind tuple for O(N*M_kind) speed
    new_by_kind: dict[tuple[bool, bool, bool], list[ClassFingerprint]] = collections.defaultdict(list)
    for fp in unmatched_new:
        k = (bool(fp.cls.get("isEnum")), bool(fp.cls.get("isInterface")), bool(fp.cls.get("isValueType")))
        new_by_kind[k].append(fp)

    scored_candidates: list[tuple[float, float, ClassFingerprint, ClassFingerprint, list[str]]] = []
    for old_fp in unmatched_old:
        k = (bool(old_fp.cls.get("isEnum")), bool(old_fp.cls.get("isInterface")), bool(old_fp.cls.get("isValueType")))
        pool = new_by_kind.get(k) or []
        if not pool:
            continue
        best_score = -1.0
        second_score = 0.0
        best_fp: ClassFingerprint | None = None
        best_reasons: list[str] = []
        for cand_fp in pool:
            sc, reasons = _score_class_pair(old_fp, cand_fp)
            if sc > best_score:
                second_score = max(0.0, best_score)
                best_score = sc
                best_fp = cand_fp
                best_reasons = reasons
            elif sc > second_score:
                second_score = sc
        if best_fp is not None and best_score >= min_confidence:
            margin = max(0.0, best_score - second_score)
            scored_candidates.append((best_score, margin, old_fp, best_fp, best_reasons))

    # Highest (score + margin) first for greedy global uniqueness
    scored_candidates.sort(key=lambda item: (item[0] + 0.25 * item[1], item[0]), reverse=True)

    for score, margin, old_fp, new_fp, reasons in scored_candidates:
        if old_fp.full_name in matched_old or new_fp.full_name in matched_new:
            continue
        matched_old.add(old_fp.full_name)
        matched_new.add(new_fp.full_name)
        mapping[old_fp.full_name] = (new_fp.cls, round(score, 4), round(margin, 4), reasons)

    records: list[dict[str, Any]] = []
    for old_cls in old_idx.classes:
        fn = old_cls.get("fullName") or old_cls.get("name") or ""
        if fn in mapping:
            new_cls, conf, margin, reasons = mapping[fn]
            records.append({
                "oldFullName": fn,
                "newFullName": new_cls.get("fullName") or new_cls.get("name") or "",
                "image": new_cls.get("image") or old_cls.get("image") or "",
                "renamed": fn != (new_cls.get("fullName") or new_cls.get("name") or ""),
                "confidence": conf,
                "margin": margin,
                "reasons": reasons,
            })
    return records, mapping


def _match_members(
    old_idx: DumpIndex,
    new_idx: DumpIndex,
    old_cls: dict[str, Any],
    new_cls: dict[str, Any],
    class_rename_map: dict[str, str],
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    field_renames: list[dict[str, Any]] = []
    method_renames: list[dict[str, Any]] = []

    old_fields = old_cls.get("fields") or []
    new_fields = new_cls.get("fields") or []
    used_new_f: set[int] = set()
    used_old_f: set[int] = set()
    old_fn = old_cls.get("fullName") or ""
    new_fn = new_cls.get("fullName") or ""

    # 1. Exact non-obfuscated field name matches
    new_f_by_name = {f.get("name"): i for i, f in enumerate(new_fields) if f.get("name")}
    for oi, of in enumerate(old_fields):
        oname = of.get("name") or ""
        if oname and not is_likely_obfuscated(oname) and oname in new_f_by_name:
            ni = new_f_by_name[oname]
            if ni not in used_new_f:
                used_old_f.add(oi)
                used_new_f.add(ni)

    # 2. Exact unique pattern matches
    new_f_by_pat: dict[str, list[int]] = collections.defaultdict(list)
    for ni, nf in enumerate(new_fields):
        if ni not in used_new_f and nf.get("pattern"):
            new_f_by_pat[nf["pattern"]].append(ni)
    for oi, of in enumerate(old_fields):
        if oi in used_old_f:
            continue
        pat = of.get("pattern") or ""
        if pat and len(new_f_by_pat.get(pat, [])) == 1:
            ni = new_f_by_pat[pat][0]
            if ni not in used_new_f:
                used_old_f.add(oi)
                used_new_f.add(ni)
                nf = new_fields[ni]
                if of.get("name") != nf.get("name"):
                    field_renames.append({
                        "class": old_fn,
                        "newClass": new_fn,
                        "oldName": of.get("name"),
                        "newName": nf.get("name"),
                        "oldOffset": of.get("offset"),
                        "newOffset": nf.get("offset"),
                        "type": nf.get("type"),
                        "pattern": pat,
                        "confidence": 0.96,
                    })

    # 3. Structural field matching (same static/literal/type + offset/index/literalValue proximity)
    for oi, of in enumerate(old_fields):
        if oi in used_old_f:
            continue
        ot = old_idx.normalize_type(of.get("type"), class_rename_map)
        o_stat = bool(of.get("isStatic"))
        o_lit = bool(of.get("isLiteral"))
        best_ni = -1
        best_sc = 0.0
        for ni, nf in enumerate(new_fields):
            if ni in used_new_f:
                continue
            if bool(nf.get("isStatic")) != o_stat or bool(nf.get("isLiteral")) != o_lit:
                continue
            nt = new_idx.normalize_type(nf.get("type"), None)
            if nt != ot:
                continue
            sc = 0.55
            if o_lit and of.get("literalValue") is not None and of.get("literalValue") == nf.get("literalValue"):
                sc += 0.40
            elif not o_lit and of.get("offset") == nf.get("offset"):
                sc += 0.30
            idx_diff = abs(oi - ni)
            sc += max(0.0, 0.12 - 0.02 * idx_diff)
            if sc > best_sc:
                best_sc = sc
                best_ni = ni
        if best_ni >= 0 and best_sc >= 0.65:
            used_old_f.add(oi)
            used_new_f.add(best_ni)
            nf = new_fields[best_ni]
            if of.get("name") != nf.get("name"):
                field_renames.append({
                    "class": old_fn,
                    "newClass": new_fn,
                    "oldName": of.get("name"),
                    "newName": nf.get("name"),
                    "oldOffset": of.get("offset"),
                    "newOffset": nf.get("offset"),
                    "type": nf.get("type"),
                    "pattern": nf.get("pattern") or "",
                    "confidence": round(min(0.95, best_sc), 4),
                })

    # Methods matching
    old_methods = old_cls.get("methods") or []
    new_methods = new_cls.get("methods") or []
    used_old_m: set[int] = set()
    used_new_m: set[int] = set()

    def _m_sig(idx_obj: DumpIndex, m: dict[str, Any], rmap: dict[str, str] | None) -> tuple[bool, bool, str, tuple[str, ...]]:
        return (
            bool(m.get("isStatic")),
            bool(m.get("isVirtual")),
            idx_obj.normalize_type(m.get("returnType"), rmap),
            tuple(idx_obj.normalize_type(p.get("type"), rmap) for p in (m.get("params") or [])),
        )

    # 1. Exact non-obfuscated (name, paramCount, sig)
    for oi, om in enumerate(old_methods):
        oname = om.get("name") or ""
        if not oname or is_likely_obfuscated(oname):
            continue
        osig = _m_sig(old_idx, om, class_rename_map)
        for ni, nm in enumerate(new_methods):
            if ni in used_new_m:
                continue
            if nm.get("name") == oname and _m_sig(new_idx, nm, None) == osig:
                used_old_m.add(oi)
                used_new_m.add(ni)
                break

    # 2. Unique pattern match
    new_m_by_pat: dict[str, list[int]] = collections.defaultdict(list)
    for ni, nm in enumerate(new_methods):
        if ni not in used_new_m and nm.get("pattern"):
            new_m_by_pat[nm["pattern"]].append(ni)
    for oi, om in enumerate(old_methods):
        if oi in used_old_m:
            continue
        pat = om.get("pattern") or ""
        if pat and len(new_m_by_pat.get(pat, [])) == 1:
            ni = new_m_by_pat[pat][0]
            if ni not in used_new_m:
                used_old_m.add(oi)
                used_new_m.add(ni)
                nm = new_methods[ni]
                if om.get("name") != nm.get("name"):
                    method_renames.append({
                        "class": old_fn,
                        "newClass": new_fn,
                        "oldName": om.get("name"),
                        "newName": nm.get("name"),
                        "oldRva": om.get("rva"),
                        "newRva": nm.get("rva"),
                        "pattern": pat,
                        "confidence": 0.96,
                    })

    # 3. Structural signature + slot + index proximity
    for oi, om in enumerate(old_methods):
        if oi in used_old_m:
            continue
        osig = _m_sig(old_idx, om, class_rename_map)
        best_ni = -1
        best_sc = 0.0
        for ni, nm in enumerate(new_methods):
            if ni in used_new_m:
                continue
            if _m_sig(new_idx, nm, None) != osig:
                continue
            sc = 0.60
            if om.get("slot") is not None and om.get("slot") == nm.get("slot"):
                sc += 0.25
            sc += max(0.0, 0.12 - 0.02 * abs(oi - ni))
            if sc > best_sc:
                best_sc = sc
                best_ni = ni
        if best_ni >= 0 and best_sc >= 0.65:
            used_old_m.add(oi)
            used_new_m.add(best_ni)
            nm = new_methods[best_ni]
            if om.get("name") != nm.get("name"):
                method_renames.append({
                    "class": old_fn,
                    "newClass": new_fn,
                    "oldName": om.get("name"),
                    "newName": nm.get("name"),
                    "oldRva": om.get("rva"),
                    "newRva": nm.get("rva"),
                    "pattern": nm.get("pattern") or "",
                    "confidence": round(min(0.95, best_sc), 4),
                })

    return field_renames, method_renames


def _evaluate_bindings(
    bindings_path: str | Path,
    new_idx: DumpIndex,
    class_mapping: dict[str, tuple[dict[str, Any], float, float, list[str]]],
    field_renames: list[dict[str, Any]],
    method_renames: list[dict[str, Any]],
) -> list[dict[str, Any]]:
    with Path(bindings_path).open("r", encoding="utf-8") as fh:
        raw = json.load(fh)

    items: list[dict[str, Any]] = []
    if isinstance(raw, list):
        items.extend(x for x in raw if isinstance(x, dict))
    elif isinstance(raw, dict):
        if isinstance(raw.get("bindings"), list):
            items.extend(x for x in raw["bindings"] if isinstance(x, dict))
        src = raw.get("overrides") if isinstance(raw.get("overrides"), dict) else raw
        for c in src.get("classes") or []:
            if isinstance(c, str):
                items.append({"kind": "class", "class": c})
            elif isinstance(c, dict):
                items.append({"kind": "class", "class": c.get("fullName") or c.get("name") or c.get("class") or "", **c})
        for f in src.get("fields") or []:
            if isinstance(f, dict):
                items.append({"kind": "field", **f})
        for m in src.get("methods") or []:
            if isinstance(m, dict):
                items.append({"kind": "method", **m})

    f_rename_idx = {(r["class"], r["oldName"]): r for r in field_renames}
    m_rename_idx = {(r["class"], r["oldName"]): r for r in method_renames}

    report: list[dict[str, Any]] = []
    for item in items:
        kind = str(item.get("kind") or "class").lower()
        cls_name = str(item.get("class") or item.get("fullName") or item.get("owner") or "")
        member_name = str(item.get("name") or item.get("member") or "")
        pattern = str(item.get("pattern") or "")
        expected_offset = item.get("offset")

        new_cls = new_idx.by_fullname.get(cls_name)
        remapped_conf = 1.0
        remapped_from: str | None = None
        if new_cls is None and cls_name in class_mapping:
            new_cls, remapped_conf, _, _ = class_mapping[cls_name]
            remapped_from = cls_name

        if kind == "class":
            if new_cls is not None and remapped_from is None:
                continue
            if new_cls is not None:
                report.append({
                    "kind": "class",
                    "target": cls_name,
                    "status": "renamed",
                    "severity": "warning",
                    "suggestion": new_cls.get("fullName"),
                    "confidence": remapped_conf,
                })
            else:
                report.append({
                    "kind": "class",
                    "target": cls_name,
                    "status": "missing",
                    "severity": "error",
                    "suggestion": None,
                    "confidence": 0.0,
                })
            continue

        if new_cls is None:
            report.append({
                "kind": kind,
                "target": f"{cls_name}.{member_name or pattern}",
                "status": "missing_class",
                "severity": "error",
                "suggestion": None,
                "confidence": 0.0,
            })
            continue

        if kind == "field":
            fields = new_cls.get("fields") or []
            matched: list[dict[str, Any]] = []
            if pattern:
                matched = [f for f in fields if f.get("pattern") == pattern]
            elif member_name:
                matched = [f for f in fields if f.get("name") == member_name]

            if len(matched) == 1:
                mf = matched[0]
                if expected_offset is not None and mf.get("offset") != expected_offset:
                    report.append({
                        "kind": "field",
                        "target": f"{cls_name}.{member_name or pattern}",
                        "status": "offset_shifted",
                        "severity": "warning",
                        "oldOffset": expected_offset,
                        "newOffset": mf.get("offset"),
                        "suggestion": f"{new_cls.get('fullName')}.{mf.get('name')}",
                        "confidence": remapped_conf,
                    })
                elif remapped_from is not None:
                    report.append({
                        "kind": "field",
                        "target": f"{cls_name}.{member_name or pattern}",
                        "status": "owner_renamed",
                        "severity": "warning",
                        "suggestion": f"{new_cls.get('fullName')}.{mf.get('name')}",
                        "confidence": remapped_conf,
                    })
            elif len(matched) > 1:
                report.append({
                    "kind": "field",
                    "target": f"{cls_name}.{member_name or pattern}",
                    "status": "ambiguous",
                    "severity": "error",
                    "matchCount": len(matched),
                    "suggestion": "Use Sx::FieldQuery with .Between() or .Nth()",
                    "confidence": 0.0,
                })
            else:
                ren = f_rename_idx.get((cls_name, member_name))
                if ren:
                    report.append({
                        "kind": "field",
                        "target": f"{cls_name}.{member_name}",
                        "status": "renamed",
                        "severity": "warning",
                        "suggestion": f"{ren['newClass']}.{ren['newName']}",
                        "newOffset": ren.get("newOffset"),
                        "confidence": ren["confidence"],
                    })
                else:
                    report.append({
                        "kind": "field",
                        "target": f"{cls_name}.{member_name or pattern}",
                        "status": "missing",
                        "severity": "error",
                        "suggestion": None,
                        "confidence": 0.0,
                    })
        elif kind == "method":
            methods = new_cls.get("methods") or []
            matched_m: list[dict[str, Any]] = []
            if pattern:
                matched_m = [m for m in methods if m.get("pattern") == pattern]
            elif member_name:
                matched_m = [m for m in methods if m.get("name") == member_name]

            if len(matched_m) == 1:
                if remapped_from is not None:
                    report.append({
                        "kind": "method",
                        "target": f"{cls_name}.{member_name or pattern}",
                        "status": "owner_renamed",
                        "severity": "warning",
                        "suggestion": f"{new_cls.get('fullName')}.{matched_m[0].get('name')}",
                        "confidence": remapped_conf,
                    })
            elif len(matched_m) > 1:
                report.append({
                    "kind": "method",
                    "target": f"{cls_name}.{member_name or pattern}",
                    "status": "ambiguous",
                    "severity": "error",
                    "matchCount": len(matched_m),
                    "suggestion": "Use Sx::MethodQuery with exact .Params() or .Pattern()",
                    "confidence": 0.0,
                })
            else:
                ren = m_rename_idx.get((cls_name, member_name))
                if ren:
                    report.append({
                        "kind": "method",
                        "target": f"{cls_name}.{member_name}",
                        "status": "renamed",
                        "severity": "warning",
                        "suggestion": f"{ren['newClass']}.{ren['newName']}",
                        "confidence": ren["confidence"],
                    })
                else:
                    report.append({
                        "kind": "method",
                        "target": f"{cls_name}.{member_name or pattern}",
                        "status": "missing",
                        "severity": "error",
                        "suggestion": None,
                        "confidence": 0.0,
                    })
    return report


def cmd_diff(args: argparse.Namespace) -> int:
    old_dump = load_dump(args.old_dump)
    new_dump = load_dump(args.new_dump)
    old_idx = DumpIndex(old_dump)
    new_idx = DumpIndex(new_dump)

    match_records, class_mapping = match_classes_semantic(old_idx, new_idx, min_confidence=args.min_confidence)
    class_rename_map = {r["oldFullName"]: r["newFullName"] for r in match_records}

    field_renames: list[dict[str, Any]] = []
    method_renames: list[dict[str, Any]] = []
    for old_cls in old_idx.classes:
        old_fn = old_cls.get("fullName") or old_cls.get("name") or ""
        if old_fn not in class_mapping:
            continue
        new_cls = class_mapping[old_fn][0]
        fr, mr = _match_members(old_idx, new_idx, old_cls, new_cls, class_rename_map)
        field_renames.extend(fr)
        method_renames.extend(mr)

    matched_old_names = set(class_mapping.keys())
    matched_new_names = {entry[0].get("fullName") or entry[0].get("name") or "" for entry in class_mapping.values()}

    removed_classes = [
        c.get("fullName") or c.get("name") or ""
        for c in old_idx.classes
        if (c.get("fullName") or c.get("name") or "") not in matched_old_names
    ]
    added_classes = [
        c.get("fullName") or c.get("name") or ""
        for c in new_idx.classes
        if (c.get("fullName") or c.get("name") or "") not in matched_new_names
    ]
    class_renames = [r for r in match_records if r["renamed"]]
    exact_matches = sum(1 for r in match_records if not r["renamed"] and "exactName" in r["reasons"])
    semantic_matches = len(match_records) - exact_matches

    broken_bindings: list[dict[str, Any]] = []
    if args.bindings:
        broken_bindings = _evaluate_bindings(args.bindings, new_idx, class_mapping, field_renames, method_renames)

    report = {
        "schemaVersion": 1,
        "oldMeta": old_dump.get("meta") or {},
        "newMeta": new_dump.get("meta") or {},
        "summary": {
            "oldClasses": len(old_idx.classes),
            "newClasses": len(new_idx.classes),
            "exactMatches": exact_matches,
            "semanticMatches": semantic_matches,
            "renamedClasses": len(class_renames),
            "removedClasses": len(removed_classes),
            "addedClasses": len(added_classes),
            "renamedFields": len(field_renames),
            "renamedMethods": len(method_renames),
            "brokenBindings": len(broken_bindings),
        },
        "classRenames": class_renames,
        "fieldRenames": field_renames,
        "methodRenames": method_renames,
        "removedClasses": removed_classes,
        "addedClasses": added_classes,
        "brokenBindings": broken_bindings,
    }

    if args.out:
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        with out_path.open("w", encoding="utf-8") as fh:
            json.dump(report, fh, indent=2, ensure_ascii=False)
            fh.write("\n")

    s = report["summary"]
    print(f"[sx diff] {s['oldClasses']} old -> {s['newClasses']} new classes")
    print(
        f"  matched: {s['exactMatches']} exact, {s['semanticMatches']} semantic "
        f"({s['renamedClasses']} renamed classes, {s['renamedFields']} renamed fields, {s['renamedMethods']} renamed methods)"
    )
    print(f"  removed: {s['removedClasses']} classes | added: {s['addedClasses']} classes")
    for r in class_renames[:15]:
        print(f"  [CLASS RENAME {r['confidence']:.2f}] {r['oldFullName']} -> {r['newFullName']} ({', '.join(r['reasons'])})")
    for r in field_renames[:15]:
        print(
            f"  [FIELD RENAME {r['confidence']:.2f}] {r['class']}.{r['oldName']} -> {r['newClass']}.{r['newName']} "
            f"(0x{int(r['oldOffset'] or 0):x} -> 0x{int(r['newOffset'] or 0):x})"
        )
    for r in method_renames[:15]:
        print(f"  [METHOD RENAME {r['confidence']:.2f}] {r['class']}.{r['oldName']} -> {r['newClass']}.{r['newName']}")
    if args.bindings:
        print(f"  broken bindings: {len(broken_bindings)}")
        for b in broken_bindings[:20]:
            print(f"    [{b['severity'].upper()}:{b['status']}] {b['target']} -> {b.get('suggestion')}")
    if args.out:
        print(f"  wrote report: {args.out}")
    return 0


# =============================================================================
# 3. Subcommand: `sdkgen` (C++20 Sx::Mirror + --matrix Cross-Platform Queries)
# =============================================================================

KNOWN_CPP_PRIMITIVES: dict[str, str] = {
    "Void": "void",
    "Boolean": "bool",
    "SByte": "int8_t",
    "Byte": "uint8_t",
    "Int16": "int16_t",
    "UInt16": "uint16_t",
    "Int32": "int32_t",
    "UInt32": "uint32_t",
    "Int64": "int64_t",
    "UInt64": "uint64_t",
    "Single": "float",
    "Double": "double",
    "Char": "char16_t",
    "IntPtr": "intptr_t",
    "UIntPtr": "uintptr_t",
    "String": "Sx::System::String",
    "System.String": "Sx::System::String",
    "Object": "Sx::Object",
    "System.Object": "Sx::Object",
}

KNOWN_UNITY_VALUE_TYPES: dict[str, str] = {
    "UnityEngine.Vector2": "Sx::System::Vector2",
    "UnityEngine.Vector3": "Sx::System::Vector3",
    "UnityEngine.Vector4": "Sx::System::Vector4",
    "UnityEngine.Quaternion": "Sx::System::Quaternion",
    "UnityEngine.Color": "Sx::System::Color",
    "UnityEngine.Color32": "Sx::System::Color32",
    "UnityEngine.Rect": "Sx::System::Rect",
    "UnityEngine.Bounds": "Sx::System::Bounds",
    "UnityEngine.Matrix4x4": "Sx::System::Matrix4x4",
    "UnityEngine.SceneManagement.Scene": "Sx::Unity::Scene",
}

KNOWN_UNITY_HANDLE_TYPES: dict[str, str] = {
    "UnityEngine.Object": "Sx::Unity::UnityObject",
    "UnityEngine.GameObject": "Sx::Unity::GameObject",
    "UnityEngine.Transform": "Sx::Unity::Transform",
    "UnityEngine.Component": "Sx::Unity::Component",
    "UnityEngine.Behaviour": "Sx::Unity::Behaviour",
    "UnityEngine.MonoBehaviour": "Sx::Unity::Behaviour",
}


def cpp_escape_string(s: str) -> str:
    out: list[str] = []
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif ord(ch) < 0x20 or ord(ch) >= 0x7F:
            for b in ch.encode("utf-8"):
                out.append(f"\\x{b:02x}")
        else:
            out.append(ch)
    return "".join(out)


def sanitize_cpp_ident(raw: str, prefix: str = "Sym") -> str:
    if not raw or is_likely_obfuscated(raw):
        h = hashlib.sha1(raw.encode("utf-8", errors="replace")).hexdigest()[:6]
        return f"{prefix}_{h}"
    cleaned = _IDENT_CLEAN_RE.sub("_", raw)
    cleaned = re.sub(r"_+", "_", cleaned).strip("_")
    if not cleaned:
        h = hashlib.sha1(raw.encode("utf-8", errors="replace")).hexdigest()[:6]
        return f"{prefix}_{h}"
    if cleaned[0].isdigit():
        cleaned = f"{prefix}_{cleaned}"
    if cleaned in CPP_KEYWORDS:
        cleaned = f"{cleaned}_"
    return cleaned


def _filter_classes(classes: list[dict[str, Any]], filter_expr: str | None) -> list[dict[str, Any]]:
    if not filter_expr:
        return [c for c in classes if not is_compiler_generated(c.get("name") or "")]
    needles = [tok.strip().lower() for tok in filter_expr.split(",") if tok.strip()]
    out: list[dict[str, Any]] = []
    for cls in classes:
        name = cls.get("name") or ""
        if is_compiler_generated(name):
            continue
        haystack = " ".join([
            cls.get("image") or "",
            cls.get("namespace") or "",
            name,
            cls.get("fullName") or "",
        ]).lower()
        if any(n in haystack for n in needles):
            out.append(cls)
    return out


def _inherits_chain(idx: DumpIndex, cls: dict[str, Any]) -> list[str]:
    chain: list[str] = []
    seen: set[str] = set()
    cur = cls
    for _ in range(16):
        parent = cur.get("parent") or ""
        if not parent or parent in seen:
            break
        chain.append(parent)
        seen.add(parent)
        cur_next = idx.by_fullname.get(parent)
        if cur_next is None:
            break
        cur = cur_next
    return chain


def _mirror_base_for(idx: DumpIndex, cls: dict[str, Any]) -> str:
    chain = _inherits_chain(idx, cls)
    if "UnityEngine.MonoBehaviour" in chain or "UnityEngine.Behaviour" in chain:
        return "::Sx::Unity::Behaviour"
    if "UnityEngine.Component" in chain:
        return "::Sx::Unity::Component"
    if "UnityEngine.Object" in chain:
        return "::Sx::Unity::UnityObject"
    return "::Sx::Object"


def _eval_class_query_spec(dump_idx: DumpIndex, spec: dict[str, Any]) -> list[dict[str, Any]]:
    """Simulates Sx::ClassQuery predicates against every class in a dump to prove uniqueness."""
    image_req = spec.get("image")
    inherits_req = spec.get("inherits")
    ifaces_req: list[str] = spec.get("implements") or []
    field_multiset: list[tuple[str, int]] = spec.get("fieldMultiset") or []
    method_sigs: list[tuple[str, list[str], bool]] = spec.get("methods") or []
    is_vt = spec.get("isValueType")
    is_enum = spec.get("isEnum")
    field_count = spec.get("fieldCount")

    matches: list[dict[str, Any]] = []
    for c in dump_idx.classes:
        if image_req and (c.get("image") or "") != image_req:
            continue
        if is_vt is not None and bool(c.get("isValueType")) != is_vt:
            continue
        if is_enum is not None and bool(c.get("isEnum")) != is_enum:
            continue
        if inherits_req:
            chain = _inherits_chain(dump_idx, c)
            short_chain = {short_type_name(p) for p in chain}
            if inherits_req not in chain and short_type_name(inherits_req) not in short_chain:
                continue
        if ifaces_req:
            c_itfs = {short_type_name(i) for i in (c.get("interfaces") or [])}
            if not all(short_type_name(req) in c_itfs for req in ifaces_req):
                continue
        if field_count is not None and len(c.get("fields") or []) != field_count:
            continue
        if field_multiset:
            counts: collections.Counter[str] = collections.Counter()
            for f in c.get("fields") or []:
                counts[short_type_name(f.get("type") or "")] += 1
            if not all(counts[t] >= cnt for t, cnt in field_multiset):
                continue
        if method_sigs:
            c_methods = c.get("methods") or []
            ok_all = True
            for ret_t, p_types, is_stat in method_sigs:
                found_m = False
                for m in c_methods:
                    if bool(m.get("isStatic")) != is_stat:
                        continue
                    if short_type_name(m.get("returnType") or "") != ret_t:
                        continue
                    mp = [short_type_name(p.get("type") or "") for p in (m.get("params") or [])]
                    if mp == p_types:
                        found_m = True
                        break
                if not found_m:
                    ok_all = False
                    break
            if not ok_all:
                continue
        matches.append(c)
    return matches


def _synthesize_class_query(
    cls_group: list[dict[str, Any]],
    all_indices: list[DumpIndex],
) -> tuple[str, bool, str]:
    """Synthesizes a C++20 Sx::ClassQuery proven unique across all supplied dumps.

    Returns (cpp_query_expr, proven_unique, diagnostic_note).
    """
    primary = cls_group[0]
    image = primary.get("image") or ""
    same_image = all((c.get("image") or "") == image for c in cls_group)

    # Intersect structural traits present across ALL dumps in cls_group
    parent_short = short_type_name(primary.get("parent") or "")
    common_parent: str | None = None
    if parent_short and parent_short not in ("Object", "ValueType", "UnknownType") and not is_likely_obfuscated(parent_short):
        if all(short_type_name(c.get("parent") or "") == parent_short for c in cls_group):
            common_parent = parent_short

    common_ifaces: list[str] = []
    if cls_group:
        itf_sets = [
            {short_type_name(i) for i in (c.get("interfaces") or []) if not is_likely_obfuscated(i)}
            for c in cls_group
        ]
        common_ifaces = sorted(set.intersection(*itf_sets)) if itf_sets else []

    # Intersect field type multisets (minimum count across all dumps)
    f_counters: list[collections.Counter[str]] = []
    for c in cls_group:
        cnt: collections.Counter[str] = collections.Counter()
        for f in c.get("fields") or []:
            st = short_type_name(f.get("type") or "")
            if st and not is_likely_obfuscated(st):
                cnt[st] += 1
        f_counters.append(cnt)
    common_field_ms: collections.Counter[str] = collections.Counter()
    if f_counters:
        common_keys = set.intersection(*(set(fc.keys()) for fc in f_counters))
        for k in sorted(common_keys):
            common_field_ms[k] = min(fc[k] for fc in f_counters)

    # Intersect clean method signatures
    m_sets: list[set[tuple[str, tuple[str, ...], bool]]] = []
    for c in cls_group:
        ms: set[tuple[str, tuple[str, ...], bool]] = set()
        for m in c.get("methods") or []:
            rt = short_type_name(m.get("returnType") or "")
            pts = tuple(short_type_name(p.get("type") or "") for p in (m.get("params") or []))
            if not is_likely_obfuscated(rt) and all(not is_likely_obfuscated(pt) for pt in pts):
                ms.add((rt, pts, bool(m.get("isStatic"))))
        m_sets.append(ms)
    common_methods = sorted(set.intersection(*m_sets)) if m_sets else []

    spec: dict[str, Any] = {
        "image": image if same_image else None,
        "inherits": common_parent,
        "implements": common_ifaces[:3],
        "fieldMultiset": sorted(common_field_ms.items())[:8],
        "methods": [(rt, list(pts), st) for rt, pts, st in common_methods[:3]],
        "isValueType": bool(primary.get("isValueType")),
        "isEnum": bool(primary.get("isEnum")),
    }

    def _is_unique_everywhere(sp: dict[str, Any]) -> bool:
        return all(len(_eval_class_query_spec(idx, sp)) == 1 for idx in all_indices)

    proven = _is_unique_everywhere(spec)
    if not proven:
        # Tighten with exact fieldCount if identical across all dumps
        fc0 = len(primary.get("fields") or [])
        if all(len(c.get("fields") or []) == fc0 for c in cls_group):
            spec["fieldCount"] = fc0
            proven = _is_unique_everywhere(spec)

    # Format C++20 Sx::ClassQuery builder expression (parenthesized for safe macro expansion!)
    parts: list[str] = ["::Sx::ClassQuery{}"]
    if spec["inherits"]:
        parts.append(f'.Inherits("{cpp_escape_string(spec["inherits"])}")')
    for itf in spec["implements"]:
        parts.append(f'.Implements("{cpp_escape_string(itf)}")')
    if spec["fieldMultiset"]:
        ms_entries = ", ".join(f'{{"{cpp_escape_string(t)}", {cnt}u}}' for t, cnt in spec["fieldMultiset"])
        parts.append(f".HasFieldMultiset({{{ms_entries}}})")
    if spec.get("fieldCount") is not None:
        parts.append(f".HasFieldCount({spec['fieldCount']}u)")
    for rt, pts, is_stat in spec["methods"]:
        m_parts = [f'::Sx::MethodQuery{{}}.Returns("{cpp_escape_string(rt)}")']
        if pts:
            p_str = ", ".join(f'"{cpp_escape_string(pt)}"' for pt in pts)
            m_parts.append(f".Params({{{p_str}}})")
        else:
            m_parts.append(".ParamCount(0u)")
        m_parts.append(f".IsStatic({'true' if is_stat else 'false'})")
        parts.append(f".HasMethod({''.join(m_parts)})")
    if spec["isValueType"]:
        parts.append(".IsValueType(true)")
    parts.append(".Unique()")

    note = f"proven unique across {len(all_indices)} dump(s)" if proven else f"WARNING: non-unique across {len(all_indices)} dump(s)"
    return "(" + "".join(parts) + ")", proven, note


def _resolve_cpp_type(
    type_name: str,
    primary_idx: DumpIndex,
    emitted_enums: dict[str, str],
    emitted_classes: dict[str, str],
    allow_void: bool = False,
) -> str | None:
    if not type_name:
        return None
    if type_name == "Void":
        return "void" if allow_void else None
    if type_name in KNOWN_CPP_PRIMITIVES:
        return KNOWN_CPP_PRIMITIVES[type_name]
    if type_name in KNOWN_UNITY_VALUE_TYPES:
        return KNOWN_UNITY_VALUE_TYPES[type_name]
    if type_name in KNOWN_UNITY_HANDLE_TYPES:
        return KNOWN_UNITY_HANDLE_TYPES[type_name]
    if type_name in emitted_enums:
        return emitted_enums[type_name]
    if type_name in emitted_classes:
        return emitted_classes[type_name]
    if type_name.endswith("*"):
        return "void*"
    if type_name.endswith("[]"):
        return "Sx::Object"
    cls = primary_idx.by_fullname.get(type_name)
    if cls is not None:
        if cls.get("isEnum"):
            return "int32_t"
        if cls.get("isValueType"):
            return None  # Unknown non-blittable/unemitted struct — skip to keep C++ header 100% compile-clean
        return "Sx::Object"
    # Generic or external reference type (e.g. System.Delegate, List<T>) -> Sx::Object handle
    if "<" in type_name or "." in type_name:
        return "Sx::Object"
    return None


def _enum_underlying_cpp(cls: dict[str, Any]) -> str:
    for f in cls.get("fields") or []:
        if f.get("name") == "value__":
            t = f.get("type") or "Int32"
            return KNOWN_CPP_PRIMITIVES.get(t, "int32_t")
    return "int32_t"


def _matrix_align_class(
    primary_cls: dict[str, Any],
    primary_idx: DumpIndex,
    extra_indices: list[DumpIndex],
    semantic_maps: list[dict[str, tuple[dict[str, Any], float, float, list[str]]]],
) -> list[dict[str, Any] | None]:
    fn = primary_cls.get("fullName") or primary_cls.get("name") or ""
    img = primary_cls.get("image") or ""
    aligned: list[dict[str, Any] | None] = [primary_cls]
    for idx, smap in zip(extra_indices, semantic_maps):
        other = idx.by_image_fullname.get((img, fn)) or idx.by_fullname.get(fn)
        if other is None and fn in smap:
            other = smap[fn][0]
        aligned.append(other)
    return aligned


def _find_matching_field_in_other(field: dict[str, Any], other_cls: dict[str, Any]) -> dict[str, Any] | None:
    fname = field.get("name") or ""
    fpat = field.get("pattern") or ""
    ftype = short_type_name(field.get("type") or "")
    fstat = bool(field.get("isStatic"))
    other_fields = other_cls.get("fields") or []

    if fname and not is_likely_obfuscated(fname):
        for of in other_fields:
            if of.get("name") == fname and bool(of.get("isStatic")) == fstat:
                return of
    if fpat and field.get("unique", True):
        matches = [of for of in other_fields if of.get("pattern") == fpat]
        if len(matches) == 1:
            return matches[0]
    # Fallback by same (isStatic, shortType) and index proximity
    candidates = [
        of for of in other_fields
        if bool(of.get("isStatic")) == fstat and short_type_name(of.get("type") or "") == ftype
    ]
    if len(candidates) == 1:
        return candidates[0]
    return None


def _find_matching_method_in_other(method: dict[str, Any], other_cls: dict[str, Any]) -> dict[str, Any] | None:
    mname = method.get("name") or ""
    mpat = method.get("pattern") or ""
    mstat = bool(method.get("isStatic"))
    mret = short_type_name(method.get("returnType") or "")
    mparams = [short_type_name(p.get("type") or "") for p in (method.get("params") or [])]
    other_methods = other_cls.get("methods") or []

    if mname and not is_likely_obfuscated(mname):
        for om in other_methods:
            if (
                om.get("name") == mname
                and bool(om.get("isStatic")) == mstat
                and [short_type_name(p.get("type") or "") for p in (om.get("params") or [])] == mparams
            ):
                return om
    if mpat and method.get("unique", True):
        matches = [om for om in other_methods if om.get("pattern") == mpat]
        if len(matches) == 1:
            return matches[0]
    candidates = [
        om for om in other_methods
        if (
            bool(om.get("isStatic")) == mstat
            and short_type_name(om.get("returnType") or "") == mret
            and [short_type_name(p.get("type") or "") for p in (om.get("params") or [])] == mparams
        )
    ]
    if len(candidates) == 1:
        return candidates[0]
    return None


def _generate_mirror_cpp(
    primary_idx: DumpIndex,
    extra_indices: list[DumpIndex],
    labels: list[str],
    selected: list[dict[str, Any]],
    include_header: str,
    sdk_namespace: str,
) -> tuple[str, list[str]]:
    warnings: list[str] = []
    all_indices = [primary_idx, *extra_indices]
    semantic_maps = [
        match_classes_semantic(primary_idx, ex, min_confidence=0.55)[1]
        for ex in extra_indices
    ]

    enums = [c for c in selected if c.get("isEnum")]
    classes = [
        c for c in selected
        if not c.get("isEnum")
        and not c.get("isInterface")
        and not c.get("isValueType")
        and "`" not in (c.get("name") or "")
    ]

    # Assign unique C++ identifiers for every emitted enum & class
    used_type_names: set[str] = set()
    emitted_enums: dict[str, str] = {}
    emitted_classes: dict[str, str] = {}

    def _alloc_type_ident(cls: dict[str, Any], default_prefix: str) -> str:
        raw_name = cls.get("name") or ""
        if cls.get("declaringType"):
            raw_name = f"{short_type_name(cls['declaringType'])}_{raw_name}"
        base = sanitize_cpp_ident(raw_name, default_prefix)
        cand = base
        n = 2
        while cand in used_type_names:
            cand = f"{base}_{n}"
            n += 1
        used_type_names.add(cand)
        return cand

    for e in enums:
        fn = e.get("fullName") or e.get("name") or ""
        emitted_enums[fn] = _alloc_type_ident(e, "ObfEnum")
    for c in classes:
        fn = c.get("fullName") or c.get("name") or ""
        emitted_classes[fn] = _alloc_type_ident(c, "ObfClass")

    lines: list[str] = []
    lines.append("#pragma once")
    lines.append("")
    lines.append("// =============================================================================")
    lines.append("// Auto-generated by SxIL2CPP_v2 tools/sx_cli.py sdkgen (--mode mirror)")
    lines.append(f"// Primary dump : {labels[0]}")
    if extra_indices:
        lines.append(f"// Matrix dumps : {', '.join(labels[1:])}")
    lines.append("// =============================================================================")
    lines.append("")
    lines.append(f'#include "{cpp_escape_string(include_header)}"')
    lines.append("")
    lines.append("#include <cstddef>")
    lines.append("#include <cstdint>")
    lines.append("")
    lines.append(f"namespace {sdk_namespace} {{")
    lines.append("")

    # 1. Emit Enums
    if enums:
        lines.append("// --- Enums ---")
        for e in enums:
            fn = e.get("fullName") or e.get("name") or ""
            cpp_name = emitted_enums[fn]
            under = _enum_underlying_cpp(e)
            lines.append(f"// {fn} ({e.get('image') or ''})")
            lines.append(f"enum class {cpp_name} : {under} {{")
            used_vals: set[str] = set()
            for f in e.get("fields") or []:
                if not f.get("isLiteral"):
                    continue
                val = f.get("literalValue")
                if not isinstance(val, int):
                    continue
                vname = sanitize_cpp_ident(f.get("name") or "", "Val")
                cand = vname
                k = 2
                while cand in used_vals:
                    cand = f"{vname}_{k}"
                    k += 1
                used_vals.add(cand)
                lines.append(f"    {cand} = {val},")
            lines.append("};")
            lines.append("")

    # 2. Forward declare all Mirror classes
    if classes:
        lines.append("// --- Forward Declarations ---")
        for c in classes:
            fn = c.get("fullName") or c.get("name") or ""
            lines.append(f"struct {emitted_classes[fn]};")
        lines.append("")

    # 3. Emit Mirror class definitions
    for c in classes:
        fn = c.get("fullName") or c.get("name") or ""
        cpp_name = emitted_classes[fn]
        image = c.get("image") or ""
        base_cpp = _mirror_base_for(primary_idx, c)

        aligned = _matrix_align_class(c, primary_idx, extra_indices, semantic_maps)
        present_group = [x for x in aligned if x is not None]
        missing_plats = [labels[i] for i, x in enumerate(aligned) if x is None]
        if missing_plats:
            msg = f"Class '{fn}' missing on platform(s): {', '.join(missing_plats)}"
            warnings.append(msg)
            lines.append(f"// [MATRIX WARNING] {msg}")

        lines.append(f"// {fn} (image: {image}, size: 0x{int(c.get('instanceSize') or 0):x})")
        if base_cpp == "::Sx::Object":
            lines.append(f"struct {cpp_name} : ::Sx::Mirror<{cpp_name}> {{")
        else:
            lines.append(f"struct {cpp_name} : ::Sx::Mirror<{cpp_name}, {base_cpp}> {{")

        # Class binding: clean name or proven-unique ClassQuery
        if not is_likely_obfuscated(c.get("name") or "") and not is_likely_obfuscated(fn):
            lines.append(
                f'    SX_MIRROR_CLASS("{cpp_escape_string(image)}", "{cpp_escape_string(fn)}")'
            )
        else:
            q_expr, proven, note = _synthesize_class_query(present_group, all_indices)
            lines.append(f"    // [QUERY] {note}")
            if not proven:
                warnings.append(f"Class '{fn}': {note}")
            lines.append(f'    SX_MIRROR_CLASS("{cpp_escape_string(image)}", {q_expr})')

        used_member_names: set[str] = set(MIRROR_RESERVED_NAMES) | {cpp_name}

        def _alloc_member(raw: str, prefix: str) -> str:
            base = sanitize_cpp_ident(raw, prefix)
            cand = base
            k = 2
            while cand in used_member_names or f"Set_{cand}" in used_member_names or f"Field_{cand}" in used_member_names or f"Method_{cand}" in used_member_names or f"Try_{cand}" in used_member_names:
                cand = f"{base}_{k}"
                k += 1
            used_member_names.add(cand)
            return cand

        # Track same-type non-static / static field indices for Nth fallback on collisions
        same_type_field_rank: dict[tuple[bool, str], int] = collections.Counter()

        # Emit Fields
        fields = c.get("fields") or []
        if fields:
            lines.append("")
            lines.append("    // Fields")
        for f in fields:
            fname = f.get("name") or ""
            if is_compiler_generated(fname):
                continue
            ftype = f.get("type") or ""
            is_static = bool(f.get("isStatic"))
            is_literal = bool(f.get("isLiteral"))
            fshort = short_type_name(ftype)
            rank_in_type = same_type_field_rank[(is_static, fshort)]
            same_type_field_rank[(is_static, fshort)] += 1

            # Matrix check across extra platform dumps
            plat_offsets: list[str] = [f"{labels[0]}=0x{int(f.get('offset') or 0):x}"]
            stripped_on: list[str] = []
            matched_others: list[dict[str, Any]] = [f]
            for pi, other_cls in enumerate(aligned[1:], 1):
                if other_cls is None:
                    stripped_on.append(labels[pi])
                    continue
                of = _find_matching_field_in_other(f, other_cls)
                if of is None:
                    stripped_on.append(labels[pi])
                else:
                    matched_others.append(of)
                    plat_offsets.append(f"{labels[pi]}=0x{int(of.get('offset') or 0):x}")
            if stripped_on:
                msg = f"Field '{fn}.{fname}' stripped on: {', '.join(stripped_on)}"
                warnings.append(msg)
                lines.append(f"    // [MATRIX WARNING] {msg}")
                continue  # Cross-platform intersection excludes platform-stripped members

            cpp_t = _resolve_cpp_type(ftype, primary_idx, emitted_enums, emitted_classes, allow_void=False)
            if cpp_t is None:
                lines.append(f"    // [skipped] field {fname} (unmapped value type: {ftype})")
                continue

            if is_literal:
                lv = f.get("literalValue")
                if isinstance(lv, bool):
                    lit_cpp = "true" if lv else "false"
                    mname = _alloc_member(fname, "kConst")
                    lines.append(f"    static constexpr bool {mname} = {lit_cpp};")
                elif isinstance(lv, int):
                    mname = _alloc_member(fname, "kConst")
                    lines.append(f"    static constexpr {cpp_t} {mname} = static_cast<{cpp_t}>({lv});")
                continue

            mname = _alloc_member(fname, "field")
            if extra_indices:
                lines.append(f"    // [MATRIX OFFSETS] {', '.join(plat_offsets)}")

            pat = f.get("pattern") or ""
            all_unique = all(bool(mf.get("unique", True)) for mf in matched_others)
            same_pat = bool(pat) and all((mf.get("pattern") or "") == pat for mf in matched_others)

            if not is_likely_obfuscated(fname):
                binder = f'"{cpp_escape_string(fname)}"'
            elif all_unique and same_pat:
                binder = f'(::Sx::FieldQuery{{}}.Pattern("{cpp_escape_string(pat)}").Unique())'
            else:
                lines.append(
                    f"    // [LINTER WARNING] Field pattern collision or drift — disambiguated via FieldQuery::Nth({rank_in_type})"
                )
                binder = (
                    f'(::Sx::FieldQuery{{}}.Type("{cpp_escape_string(fshort)}")'
                    f".IsStatic({'true' if is_static else 'false'}).Nth({rank_in_type}u))"
                )

            macro = "SX_MIRROR_STATIC_FIELD" if is_static else "SX_MIRROR_FIELD"
            lines.append(f"    {macro}({cpp_t}, {mname}, {binder})")

        # Emit Methods
        methods = c.get("methods") or []
        clean_methods = [
            m for m in methods
            if (m.get("name") or "") not in (".ctor", ".cctor")
            and not is_compiler_generated(m.get("name") or "")
        ]
        if clean_methods:
            lines.append("")
            lines.append("    // Methods")

        # Count method name overloads in primary class
        name_counts = collections.Counter(m.get("name") or "" for m in clean_methods)
        same_sig_method_rank: dict[tuple[bool, str, tuple[str, ...]], int] = collections.Counter()

        for m in clean_methods:
            mname_raw = m.get("name") or ""
            is_static = bool(m.get("isStatic"))
            ret_type = m.get("returnType") or "Void"
            params = m.get("params") or []
            ret_short = short_type_name(ret_type)
            param_shorts = tuple(short_type_name(p.get("type") or "") for p in params)
            sig_key = (is_static, ret_short, param_shorts)
            rank_in_sig = same_sig_method_rank[sig_key]
            same_sig_method_rank[sig_key] += 1

            # Matrix check across extra dumps
            stripped_on_m: list[str] = []
            matched_m_others: list[dict[str, Any]] = [m]
            for pi, other_cls in enumerate(aligned[1:], 1):
                if other_cls is None:
                    stripped_on_m.append(labels[pi])
                    continue
                om = _find_matching_method_in_other(m, other_cls)
                if om is None:
                    stripped_on_m.append(labels[pi])
                else:
                    matched_m_others.append(om)
            if stripped_on_m:
                msg = f"Method '{fn}.{mname_raw}' stripped on: {', '.join(stripped_on_m)}"
                warnings.append(msg)
                lines.append(f"    // [MATRIX WARNING] {msg}")
                continue

            if m.get("returnByRef"):
                lines.append(f"    // [skipped] ref-return method {mname_raw}")
                continue

            cpp_ret = _resolve_cpp_type(ret_type, primary_idx, emitted_enums, emitted_classes, allow_void=True)
            if cpp_ret is None:
                lines.append(f"    // [skipped] method {mname_raw} (unmapped return type: {ret_type})")
                continue

            cpp_params: list[str] = []
            used_pnames: set[str] = set()
            param_ok = True
            for pi, p in enumerate(params):
                pt = p.get("type") or ""
                cpp_pt = _resolve_cpp_type(pt, primary_idx, emitted_enums, emitted_classes, allow_void=False)
                if cpp_pt is None:
                    param_ok = False
                    break
                if p.get("byRef"):
                    # Reference params only supported cleanly on primitive/value types
                    if cpp_pt.startswith("Sx::") or cpp_pt.startswith("::Sx::"):
                        param_ok = False
                        break
                    cpp_pt = f"{cpp_pt}&"
                pn = sanitize_cpp_ident(p.get("name") or f"p{pi}", f"p{pi}")
                while pn in used_pnames:
                    pn = f"{pn}_{pi}"
                used_pnames.add(pn)
                cpp_params.append(f"{cpp_pt} {pn}")
            if not param_ok:
                lines.append(f"    // [skipped] method {mname_raw} (unmapped param type)")
                continue

            cpp_mname = _alloc_member(mname_raw, "method")
            params_tuple = "(" + ", ".join(cpp_params) + ")"
            pat = m.get("pattern") or ""
            all_unique_m = all(bool(mm.get("unique", True)) for mm in matched_m_others)
            same_pat_m = bool(pat) and all((mm.get("pattern") or "") == pat for mm in matched_m_others)

            if not is_likely_obfuscated(mname_raw) and name_counts[mname_raw] == 1:
                binder_m = f'"{cpp_escape_string(mname_raw)}"'
            elif all_unique_m and same_pat_m:
                binder_m = f'(::Sx::MethodQuery{{}}.Pattern("{cpp_escape_string(pat)}").Unique())'
            else:
                lines.append(
                    f"    // [LINTER WARNING] Method pattern collision or overload — disambiguated via MethodQuery::Nth({rank_in_sig})"
                )
                mq_parts = [f'::Sx::MethodQuery{{}}.Returns("{cpp_escape_string(ret_short)}")']
                if param_shorts:
                    ps_str = ", ".join(f'"{cpp_escape_string(ps)}"' for ps in param_shorts)
                    mq_parts.append(f".Params({{{ps_str}}})")
                else:
                    mq_parts.append(".ParamCount(0u)")
                mq_parts.append(f".IsStatic({'true' if is_static else 'false'}).Nth({rank_in_sig}u)")
                binder_m = "(" + "".join(mq_parts) + ")"

            macro_m = "SX_MIRROR_STATIC_METHOD" if is_static else "SX_MIRROR_METHOD"
            lines.append(f"    {macro_m}({cpp_ret}, {cpp_mname}, {params_tuple}, {binder_m})")

        lines.append("};")
        lines.append("")

    lines.append(f"}} // namespace {sdk_namespace}")
    lines.append("")
    return "\n".join(lines), warnings


def _generate_offsets_cpp(
    primary_idx: DumpIndex,
    labels: list[str],
    selected: list[dict[str, Any]],
    sdk_namespace: str,
) -> str:
    lines: list[str] = [
        "#pragma once",
        "",
        "// =============================================================================",
        "// Auto-generated by SxIL2CPP_v2 tools/sx_cli.py sdkgen (--mode offsets)",
        f"// Source dump : {labels[0]}",
        "// =============================================================================",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        f"namespace {sdk_namespace} {{",
        "",
    ]

    used_ns: set[str] = set()
    for c in selected:
        fn = c.get("fullName") or c.get("name") or ""
        ns_ident = sanitize_cpp_ident(fn.replace(".", "_"), "ObfType")
        cand = ns_ident
        k = 2
        while cand in used_ns:
            cand = f"{ns_ident}_{k}"
            k += 1
        used_ns.add(cand)

        lines.append(f"// {fn} ({c.get('image') or ''})")
        lines.append(f"namespace {cand} {{")
        lines.append(f"    inline constexpr uint32_t kToken        = 0x{int(c.get('token') or 0):x}u;")
        lines.append(f"    inline constexpr size_t   kInstanceSize = 0x{int(c.get('instanceSize') or 0):x}u;")

        fields = c.get("fields") or []
        if fields:
            lines.append("    namespace Fields {")
            used_f: set[str] = set()
            for f in fields:
                fname = sanitize_cpp_ident(f.get("name") or "", "field")
                fc = fname
                j = 2
                while fc in used_f:
                    fc = f"{fname}_{j}"
                    j += 1
                used_f.add(fc)
                off = int(f.get("offset") or 0)
                if f.get("isLiteral") and isinstance(f.get("literalValue"), int):
                    lines.append(f"        inline constexpr int64_t {fc} = {f['literalValue']}LL; // literal")
                elif off >= 0:
                    lines.append(f"        inline constexpr size_t {fc} = 0x{off:x}u;")
            lines.append("    } // namespace Fields")

        methods = [m for m in (c.get("methods") or []) if int(m.get("rva") or 0) > 0]
        if methods:
            lines.append("    namespace Methods {")
            used_m: set[str] = set()
            for m in methods:
                mname = sanitize_cpp_ident(m.get("name") or "", "method")
                mc = mname
                j = 2
                while mc in used_m:
                    mc = f"{mname}_{j}"
                    j += 1
                used_m.add(mc)
                rva = int(m.get("rva") or 0)
                lines.append(f"        inline constexpr uintptr_t {mc}_RVA = 0x{rva:x}u;")
            lines.append("    } // namespace Methods")

        lines.append(f"}} // namespace {cand}")
        lines.append("")

    lines.append(f"}} // namespace {sdk_namespace}")
    lines.append("")
    return "\n".join(lines)


def cmd_sdkgen(args: argparse.Namespace) -> int:
    primary_dump = load_dump(args.dump)
    primary_idx = DumpIndex(primary_dump)
    extra_dumps = [load_dump(p) for p in (args.matrix or [])]
    extra_indices = [DumpIndex(d) for d in extra_dumps]
    labels = [platform_label(primary_dump, Path(args.dump).name)] + [
        platform_label(d, Path(p).name) for d, p in zip(extra_dumps, args.matrix or [])
    ]

    selected = _filter_classes(primary_idx.classes, args.filter)
    out_path = Path(args.out)
    is_single_file = out_path.suffix.lower() in (".h", ".hpp", ".hxx")

    warnings: list[str] = []
    if is_single_file:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        if args.mode == "offsets":
            content = _generate_offsets_cpp(primary_idx, labels, selected, args.namespace)
        else:
            content, warnings = _generate_mirror_cpp(
                primary_idx, extra_indices, labels, selected, args.include_header, args.namespace
            )
        out_path.write_text(content, encoding="utf-8")
        written_files = [out_path]
    else:
        out_path.mkdir(parents=True, exist_ok=True)
        by_ns: dict[str, list[dict[str, Any]]] = collections.defaultdict(list)
        for c in selected:
            ns = c.get("namespace") or "Global"
            by_ns[ns].append(c)

        written_files = []
        includes: list[str] = []
        for ns_name, ns_classes in sorted(by_ns.items()):
            file_stem = sanitize_cpp_ident(ns_name.replace(".", "_"), "Global")
            hdr_file = out_path / f"{file_stem}.hpp"
            sub_ns = f"{args.namespace}::{file_stem}"
            if args.mode == "offsets":
                content = _generate_offsets_cpp(primary_idx, labels, ns_classes, sub_ns)
            else:
                content, w = _generate_mirror_cpp(
                    primary_idx, extra_indices, labels, ns_classes, args.include_header, sub_ns
                )
                warnings.extend(w)
            hdr_file.write_text(content, encoding="utf-8")
            written_files.append(hdr_file)
            includes.append(f'#include "{hdr_file.name}"')

        umbrella = out_path / "SDK.hpp"
        umbrella.write_text(
            "#pragma once\n\n// SxIL2CPP_v2 Generated SDK Umbrella\n\n" + "\n".join(includes) + "\n",
            encoding="utf-8",
        )
        written_files.append(umbrella)

    for w in warnings:
        print(f"[sx sdkgen] WARNING: {w}", file=sys.stderr)
    print(
        f"[sx sdkgen] mode={args.mode} classes={len(selected)} dumps={len(labels)} "
        f"warnings={len(warnings)} wrote {len(written_files)} file(s) -> {out_path}"
    )
    return 0


# =============================================================================
# 4. Subcommand: `export` (IDA, Ghidra, Binary Ninja, x64dbg, Cheat Engine, Frida)
# =============================================================================


def _sanitize_re_symbol(cls_name: str, method_name: str, idx: int) -> str:
    raw = f"{cls_name}$${method_name}"
    if is_non_ascii(raw):
        h = hashlib.sha1(raw.encode("utf-8", errors="replace")).hexdigest()[:8]
        return f"SxObf_{h}_{idx}"
    cleaned = re.sub(r"[^A-Za-z0-9_$]", "_", raw)
    if cleaned and cleaned[0].isdigit():
        cleaned = "_" + cleaned
    return cleaned or f"SxMethod_{idx}"


def _format_method_sig(cls_fn: str, m: dict[str, Any]) -> str:
    params = ", ".join(f"{p.get('type', '?')} {p.get('name', '')}".strip() for p in (m.get("params") or []))
    return f"{m.get('returnType', 'Void')} {cls_fn}::{m.get('name', '?')}({params})"


def _collect_export_entries(dump: dict[str, Any], filter_expr: str | None) -> tuple[str, list[dict[str, Any]], list[dict[str, Any]]]:
    meta = dump.get("meta") or {}
    module_name = str(meta.get("moduleName") or "GameAssembly.dll")
    classes = _filter_classes(dump.get("classes") or [], filter_expr)
    methods_out: list[dict[str, Any]] = []
    seen_rvas: set[int] = set()

    for cls in classes:
        cls_fn = cls.get("fullName") or cls.get("name") or ""
        for mi, m in enumerate(cls.get("methods") or []):
            rva = int(m.get("rva") or 0)
            if rva <= 0 or rva in seen_rvas:
                continue
            seen_rvas.add(rva)
            methods_out.append({
                "rva": rva,
                "symbol": _sanitize_re_symbol(cls_fn, m.get("name") or f"m{mi}", mi),
                "class": cls_fn,
                "name": m.get("name") or "",
                "sig": _format_method_sig(cls_fn, m),
                "pattern": m.get("pattern") or "",
                "slot": m.get("slot"),
            })
    return module_name, classes, methods_out


def _export_ida(module_name: str, classes: list[dict[str, Any]], methods: list[dict[str, Any]]) -> str:
    data_blob = json.dumps(methods, ensure_ascii=True)
    return f'''# -*- coding: utf-8 -*-
# SxIL2CPP_v2 IDAPython Exporter ({module_name}: {len(methods)} methods across {len(classes)} classes)
import json
import idaapi
import ida_funcs
import ida_name
import idc

SX_METHODS = json.loads({data_blob!r})


def apply_sx_dump():
    base = idaapi.get_imagebase()
    renamed = 0
    for entry in SX_METHODS:
        ea = base + int(entry["rva"])
        if ida_funcs.get_func(ea) is None:
            ida_funcs.add_func(ea)
        flags = ida_name.SN_NOWARN | ida_name.SN_NOCHECK | ida_name.SN_FORCE
        if ida_name.set_name(ea, entry["symbol"], flags):
            renamed += 1
        comment = entry["sig"]
        if entry.get("pattern"):
            comment += "\\nPattern: " + entry["pattern"]
        if entry.get("slot") is not None:
            comment += f"\\nVTable Slot: {{entry['slot']}}"
        idc.set_func_cmt(ea, comment, 1)
    print(f"[SxIL2CPP] IDA applied {{renamed}}/{{len(SX_METHODS)}} methods from base 0x{{base:x}}")


if __name__ == "__main__":
    apply_sx_dump()
'''


def _export_ghidra(module_name: str, classes: list[dict[str, Any]], methods: list[dict[str, Any]]) -> str:
    data_blob = json.dumps(methods, ensure_ascii=True)
    return f'''# SxIL2CPP_v2 Ghidra Script ({module_name}: {len(methods)} methods across {len(classes)} classes)
# @category SxIL2CPP
# @author SxIL2CPP_v2

import json
from ghidra.program.model.symbol import SourceType

SX_METHODS = json.loads({data_blob!r})


def run():
    image_base = currentProgram.getImageBase()
    listing = currentProgram.getListing()
    sym_table = currentProgram.getSymbolTable()
    applied = 0

    for entry in SX_METHODS:
        addr = image_base.add(int(entry["rva"]))
        fn = getFunctionAt(addr)
        if fn is None:
            fn = createFunction(addr, entry["symbol"])
        if fn is not None:
            fn.setName(entry["symbol"], SourceType.USER_DEFINED)
        else:
            sym_table.createLabel(addr, entry["symbol"], SourceType.USER_DEFINED)

        comment = entry["sig"]
        if entry.get("pattern"):
            comment += "\\nPattern: " + entry["pattern"]
        cu = listing.getCodeUnitAt(addr)
        if cu is not None:
            cu.setComment(cu.PLATE_COMMENT, comment)
        applied += 1

    print("[SxIL2CPP] Ghidra applied %d/%d methods" % (applied, len(SX_METHODS)))


if __name__ == "__main__":
    run()
'''


def _export_binja(module_name: str, classes: list[dict[str, Any]], methods: list[dict[str, Any]]) -> str:
    data_blob = json.dumps(methods, ensure_ascii=True)
    return f'''# SxIL2CPP_v2 Binary Ninja Script ({module_name}: {len(methods)} methods across {len(classes)} classes)
import json
from binaryninja import Symbol, SymbolType

SX_METHODS = json.loads({data_blob!r})


def apply_sx_dump(bv):
    base = bv.start
    applied = 0
    for entry in SX_METHODS:
        addr = base + int(entry["rva"])
        if bv.get_function_at(addr) is None:
            bv.create_user_function(addr)
        bv.define_user_symbol(Symbol(SymbolType.FunctionSymbol, addr, entry["symbol"]))
        comment = entry["sig"]
        if entry.get("pattern"):
            comment += " | Pattern: " + entry["pattern"]
        bv.set_comment_at(addr, comment)
        applied += 1
    print(f"[SxIL2CPP] Binary Ninja applied {{applied}}/{{len(SX_METHODS)}} methods from base 0x{{base:x}}")


if "bv" in globals():
    apply_sx_dump(bv)
'''


def _export_x64dbg(module_name: str, classes: list[dict[str, Any]], methods: list[dict[str, Any]]) -> str:
    lines = [
        f"// SxIL2CPP_v2 x64dbg Label & Comment Script ({module_name}: {len(methods)} methods, {len(classes)} classes)",
        "// Load in x64dbg Script tab or run via command bar",
        "",
    ]
    for entry in methods:
        rva_hex = f"{entry['rva']:X}"
        sym = entry["symbol"].replace('"', "'")
        sig = entry["sig"].replace('"', "'")
        lines.append(f'lblset {module_name}+{rva_hex}, "{sym}"')
        lines.append(f'cmtset {module_name}+{rva_hex}, "{sig}"')
    lines.append("")
    lines.append("ret")
    lines.append("")
    return "\n".join(lines)


def _export_ce(module_name: str, classes: list[dict[str, Any]], methods: list[dict[str, Any]]) -> str:
    def _lua_str(s: str) -> str:
        return '"' + cpp_escape_string(s) + '"'

    lines = [
        f"-- SxIL2CPP_v2 Cheat Engine Lua Table & Symbol Helper ({module_name})",
        f"-- Execute via Cheat Engine -> Table -> Show Cheat Table Lua Script",
        "",
        f"SxModule = {_lua_str(module_name)}",
        "SxMethods = {",
    ]
    for entry in methods:
        lines.append(
            f"  {{ name = {_lua_str(entry['symbol'])}, rva = 0x{entry['rva']:X}, sig = {_lua_str(entry['sig'])} }},"
        )
    lines.append("}")
    lines.append("")
    lines.append("SxOffsets = {")
    for cls in classes:
        cls_fn = cls.get("fullName") or cls.get("name") or ""
        inst_fields = [f for f in (cls.get("fields") or []) if not f.get("isStatic") and not f.get("isLiteral") and int(f.get("offset") or -1) >= 0]
        if not inst_fields:
            continue
        lines.append(f"  [{_lua_str(cls_fn)}] = {{")
        for f in inst_fields:
            lines.append(f"    [{_lua_str(f.get('name') or '')}] = 0x{int(f['offset']):X},")
        lines.append("  },")
    lines.append("}")
    lines.append("")
    lines.extend([
        "function SxRegisterSymbols()",
        "  local base = getAddressSafe(SxModule)",
        "  if not base then",
        '    print("[SxIL2CPP] Module not loaded: " .. SxModule)',
        "    return 0",
        "  end",
        "  local count = 0",
        "  for _, m in ipairs(SxMethods) do",
        "    registerSymbol(m.name, base + m.rva, true)",
        "    count = count + 1",
        "  end",
        '  print(string.format("[SxIL2CPP] Registered %d symbols on %s (0x%X)", count, SxModule, base))',
        "  return count",
        "end",
        "",
        "SxRegisterSymbols()",
        "",
    ])
    return "\n".join(lines)


def _export_frida(module_name: str, classes: list[dict[str, Any]], methods: list[dict[str, Any]]) -> str:
    methods_map: dict[str, dict[str, int]] = {}
    for entry in methods:
        cls_map = methods_map.setdefault(entry["class"], {})
        key = entry["name"] if entry["name"] not in cls_map else f"{entry['name']}@{entry['rva']:x}"
        cls_map[key] = entry["rva"]

    fields_map: dict[str, dict[str, int]] = {}
    for cls in classes:
        cls_fn = cls.get("fullName") or cls.get("name") or ""
        fmap: dict[str, int] = {}
        for f in cls.get("fields") or []:
            if not f.get("isStatic") and not f.get("isLiteral") and int(f.get("offset") or -1) >= 0:
                fmap[f.get("name") or ""] = int(f["offset"])
        if fmap:
            fields_map[cls_fn] = fmap

    payload = json.dumps(
        {"moduleName": module_name, "methods": methods_map, "fields": fields_map},
        indent=2,
        ensure_ascii=True,
    )
    return f'''// SxIL2CPP_v2 Frida JS/TS Resolver Helper ({module_name})
"use strict";

const SX_DUMP = {payload};

const SxFrida = {{
  moduleBase() {{
    const mod = Process.findModuleByName(SX_DUMP.moduleName);
    if (!mod) throw new Error("Module not loaded: " + SX_DUMP.moduleName);
    return mod.base;
  }},

  rva(className, methodName) {{
    const cls = SX_DUMP.methods[className];
    if (!cls || cls[methodName] === undefined) {{
      throw new Error("Method not found: " + className + "." + methodName);
    }}
    return cls[methodName];
  }},

  addr(className, methodName) {{
    return this.moduleBase().add(this.rva(className, methodName));
  }},

  offset(className, fieldName) {{
    const cls = SX_DUMP.fields[className];
    if (!cls || cls[fieldName] === undefined) {{
      throw new Error("Field not found: " + className + "." + fieldName);
    }}
    return cls[fieldName];
  }},

  hook(className, methodName, callbacks) {{
    const target = this.addr(className, methodName);
    return Interceptor.attach(target, callbacks);
  }},

  readInt32(instancePtr, className, fieldName) {{
    return ptr(instancePtr).add(this.offset(className, fieldName)).readS32();
  }},

  readFloat(instancePtr, className, fieldName) {{
    return ptr(instancePtr).add(this.offset(className, fieldName)).readFloat();
  }},

  readPointer(instancePtr, className, fieldName) {{
    return ptr(instancePtr).add(this.offset(className, fieldName)).readPointer();
  }},
}};

if (typeof module !== "undefined" && module.exports) {{
  module.exports = {{ SX_DUMP, SxFrida }};
}}
'''


def cmd_export(args: argparse.Namespace) -> int:
    dump = load_dump(args.dump)
    module_name, classes, methods = _collect_export_entries(dump, args.filter)

    generators = {
        "ida": _export_ida,
        "ghidra": _export_ghidra,
        "binja": _export_binja,
        "x64dbg": _export_x64dbg,
        "ce": _export_ce,
        "frida": _export_frida,
    }
    script = generators[args.target](module_name, classes, methods)
    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(script, encoding="utf-8")
    print(f"[sx export] target={args.target} classes={len(classes)} methods={len(methods)} -> {out_path}")
    return 0


# =============================================================================
# 5. Subcommand: `connect` (HTTP JSON-RPC 2.0 + Streaming Dump Client / REPL)
# =============================================================================


class DevBridgeClient:
    """Zero-dependency HTTP JSON-RPC 2.0 + streaming dump client for Sx::DevBridge."""

    def __init__(self, endpoint: str, token: str | None = None, timeout: float = 15.0) -> None:
        if "://" not in endpoint:
            endpoint = f"http://{endpoint}"
        self.base_url = endpoint.rstrip("/")
        self.token = token
        self.timeout = timeout
        self._next_id = 1

    def _headers(self, extra: dict[str, str] | None = None) -> dict[str, str]:
        hdrs: dict[str, str] = {"User-Agent": "SxIL2CPP-CLI/2.0"}
        if self.token:
            hdrs["Authorization"] = f"Bearer {self.token}"
        if extra:
            hdrs.update(extra)
        return hdrs

    def check_root(self) -> tuple[int, int]:
        req = urllib.request.Request(f"{self.base_url}/", headers=self._headers(), method="GET")
        with urllib.request.urlopen(req, timeout=self.timeout) as resp:
            body = resp.read()
            return int(resp.status), len(body)

    def rpc(self, method: str, params: Any = None) -> dict[str, Any]:
        req_id = self._next_id
        self._next_id += 1
        payload: dict[str, Any] = {"jsonrpc": "2.0", "id": req_id, "method": method}
        if params is not None:
            payload["params"] = params
        raw = json.dumps(payload).encode("utf-8")
        req = urllib.request.Request(
            f"{self.base_url}/rpc",
            data=raw,
            headers=self._headers({"Content-Type": "application/json"}),
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=self.timeout) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def download_dump(self, out_path: str | Path, mode: str = "json") -> int:
        query = {"mode": mode}
        if self.token:
            query["token"] = self.token
        url = f"{self.base_url}/dump?{urllib.parse.urlencode(query)}"
        req = urllib.request.Request(url, headers=self._headers(), method="GET")
        dest = Path(out_path)
        dest.parent.mkdir(parents=True, exist_ok=True)
        total = 0
        with urllib.request.urlopen(req, timeout=max(self.timeout, 120.0)) as resp, dest.open("wb") as fh:
            while True:
                chunk = resp.read(65536)
                if not chunk:
                    break
                fh.write(chunk)
                total += len(chunk)
        return total


def _print_rpc_response(resp: dict[str, Any]) -> bool:
    if "error" in resp and resp["error"] is not None:
        print(json.dumps(resp["error"], indent=2, ensure_ascii=False), file=sys.stderr)
        return False
    print(json.dumps(resp.get("result", resp), indent=2, ensure_ascii=False))
    return True


def _run_repl(client: DevBridgeClient, endpoint: str) -> int:
    try:
        status, ui_bytes = client.check_root()
        print(f"[sx connect] GET / -> HTTP {status} ({ui_bytes} bytes)")
        info = client.rpc("ping")
        print(f"[sx connect] ping -> {json.dumps(info.get('result', info))}")
    except (urllib.error.URLError, socket.timeout, OSError, ValueError) as exc:
        print(f"[sx connect] connection failed: {exc}", file=sys.stderr)
        return 1

    print("Type 'help' for commands, 'quit' to exit.")
    while True:
        try:
            line = input(f"sx({endpoint})> ").strip()
        except (EOFError, KeyboardInterrupt):
            print("")
            return 0
        if not line:
            continue
        parts = line.split(None, 2)
        cmd = parts[0].lower()
        try:
            if cmd in ("quit", "exit", "q"):
                return 0
            if cmd == "help":
                print(
                    "Commands:\n"
                    "  ping | info | logs | hooks | telemetry | images | scenes\n"
                    "  search <query>               (classes.search)\n"
                    "  inspect <ClassFullName>      (class.inspect)\n"
                    "  query <json_params>          (query.run)\n"
                    "  dump [json|advanced|normal] [out_file]\n"
                    "  rpc <method> [json_params]\n"
                    "  quit"
                )
            elif cmd == "ping":
                _print_rpc_response(client.rpc("ping"))
            elif cmd == "info":
                _print_rpc_response(client.rpc("info"))
            elif cmd == "logs":
                _print_rpc_response(client.rpc("logs.recent"))
            elif cmd == "hooks":
                _print_rpc_response(client.rpc("hooks.list"))
            elif cmd == "telemetry":
                _print_rpc_response(client.rpc("hooks.telemetry"))
            elif cmd == "images":
                _print_rpc_response(client.rpc("images.list"))
            elif cmd == "scenes":
                _print_rpc_response(client.rpc("scenes.list"))
            elif cmd == "search" and len(parts) >= 2:
                _print_rpc_response(client.rpc("classes.search", {"query": line.split(None, 1)[1]}))
            elif cmd == "inspect" and len(parts) >= 2:
                _print_rpc_response(client.rpc("class.inspect", {"name": line.split(None, 1)[1]}))
            elif cmd == "query" and len(parts) >= 2:
                params = json.loads(line.split(None, 1)[1])
                _print_rpc_response(client.rpc("query.run", params))
            elif cmd == "dump":
                mode = parts[1] if len(parts) >= 2 else "json"
                ext = "json" if mode == "json" else "cs"
                out_file = parts[2] if len(parts) >= 3 else f"dump-{mode}.{ext}"
                t0 = time.monotonic()
                nbytes = client.download_dump(out_file, mode=mode)
                dt = time.monotonic() - t0
                print(f"[sx connect] downloaded {nbytes} bytes -> {out_file} ({dt:.2f}s)")
            elif cmd == "rpc" and len(parts) >= 2:
                method = parts[1]
                params = json.loads(parts[2]) if len(parts) >= 3 else {}
                _print_rpc_response(client.rpc(method, params))
            else:
                print(f"Unknown command: {line} (try 'help')")
        except (urllib.error.URLError, socket.timeout, OSError, json.JSONDecodeError) as exc:
            print(f"[sx connect] error: {exc}", file=sys.stderr)


def cmd_connect(args: argparse.Namespace) -> int:
    client = DevBridgeClient(args.host, token=args.token, timeout=args.timeout)

    if args.dump_out:
        try:
            t0 = time.monotonic()
            nbytes = client.download_dump(args.dump_out, mode=args.dump_mode)
            dt = time.monotonic() - t0
            print(f"[sx connect] downloaded {nbytes} bytes (mode={args.dump_mode}) -> {args.dump_out} in {dt:.2f}s")
            return 0
        except (urllib.error.URLError, socket.timeout, OSError) as exc:
            print(f"[sx connect] dump download failed: {exc}", file=sys.stderr)
            return 1

    if args.cmd:
        try:
            params = json.loads(args.params) if args.params else {}
        except json.JSONDecodeError as exc:
            print(f"[sx connect] invalid --params JSON: {exc}", file=sys.stderr)
            return 2
        try:
            if args.check_root:
                status, ui_bytes = client.check_root()
                print(f"[sx connect] GET / -> HTTP {status} ({ui_bytes} bytes)", file=sys.stderr)
            resp = client.rpc(args.cmd, params)
            return 0 if _print_rpc_response(resp) else 1
        except (urllib.error.URLError, socket.timeout, OSError, json.JSONDecodeError) as exc:
            print(f"[sx connect] RPC '{args.cmd}' failed: {exc}", file=sys.stderr)
            return 1

    return _run_repl(client, args.host)


# =============================================================================
# 6. CLI Argument Parser & Entry Point
# =============================================================================


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="sx_cli.py",
        description="SxIL2CPP_v2 Unified Zero-Pip Offline CLI (diff, sdkgen, export, connect)",
    )
    sub = parser.add_subparsers(dest="subcommand", required=True)

    # 1. diff
    p_diff = sub.add_parser("diff", help="Semantic matcher across game updates + Broken Binding Report")
    p_diff.add_argument("old_dump", help="Path to older dump.json")
    p_diff.add_argument("new_dump", help="Path to newer dump.json")
    p_diff.add_argument("--out", help="Write full JSON diff report to path")
    p_diff.add_argument("--bindings", help="Optional bindings JSON manifest to validate against new_dump")
    p_diff.add_argument("--min-confidence", type=float, default=0.55, help="Minimum semantic match score (default: 0.55)")
    p_diff.set_defaults(func=cmd_diff)

    # 2. sdkgen
    p_sdk = sub.add_parser("sdkgen", help="Generate C++20 Sx::Mirror or constexpr offset headers")
    p_sdk.add_argument("dump", help="Primary dump.json")
    p_sdk.add_argument("--matrix", nargs="+", default=[], help="Additional platform dump.json files for intersection queries")
    p_sdk.add_argument("--out", required=True, help="Output .hpp file or output directory")
    p_sdk.add_argument("--filter", help="Comma-separated namespace/class/image substring filter")
    p_sdk.add_argument("--mode", choices=("mirror", "offsets"), default="mirror", help="Generation mode (default: mirror)")
    p_sdk.add_argument("--include-header", default="include.h", help="SxIL2CPP header path to #include in mirror mode")
    p_sdk.add_argument("--namespace", default="GameSDK", help="Root C++ namespace for generated SDK (default: GameSDK)")
    p_sdk.set_defaults(func=cmd_sdkgen)

    # 3. export
    p_exp = sub.add_parser("export", help="Export dump.json to IDA, Ghidra, Binary Ninja, x64dbg, Cheat Engine, or Frida")
    p_exp.add_argument("--target", required=True, choices=("ida", "ghidra", "binja", "x64dbg", "ce", "frida"))
    p_exp.add_argument("dump", help="Path to dump.json")
    p_exp.add_argument("--out", required=True, help="Output script file path")
    p_exp.add_argument("--filter", help="Optional comma-separated namespace/class/image substring filter")
    p_exp.set_defaults(func=cmd_export)

    # 4. connect
    p_conn = sub.add_parser("connect", help="Interactive REPL / HTTP JSON-RPC client for Sx::DevBridge")
    p_conn.add_argument("host", help="Target host:port (e.g. 127.0.0.1:9229)")
    p_conn.add_argument("--token", help="Optional Bearer / query auth token")
    p_conn.add_argument("--cmd", help="Single-shot JSON-RPC method name (e.g. info, classes.search)")
    p_conn.add_argument("--params", help="JSON object string for --cmd params")
    p_conn.add_argument("--dump-out", help="Download streamed dump directly from GET /dump to this file")
    p_conn.add_argument("--dump-mode", choices=("json", "advanced", "normal"), default="json", help="Mode for --dump-out")
    p_conn.add_argument("--check-root", action="store_true", help="Also verify GET / before running --cmd")
    p_conn.add_argument("--timeout", type=float, default=15.0, help="HTTP request timeout in seconds")
    p_conn.set_defaults(func=cmd_connect)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return int(args.func(args))


if __name__ == "__main__":
    raise SystemExit(main())
