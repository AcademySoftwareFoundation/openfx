# Copyright OpenFX and contributors to the OpenFX project.
# SPDX-License-Identifier: BSD-3-Clause

"""Shared utilities for extracting inline metadata from OFX C headers.

This module provides functions to parse inline YAML blocks embedded in
doxygen comments in the OFX C headers:

- @propdef: property metadata (type, dimension, etc.) before #define lines
- @propset / @propsetdef: property set definitions (standalone comment blocks)
- @actiondef: action argument definitions (in comments before #define or typedef)

Format examples:
    /** @brief Unique name of an object.
        @propdef
        type: string
        dimension: 1
    */
    #define kOfxPropName "OfxPropName"

The optional `default:` key holds the property's spec default, either as a
scalar (`default: 1`, `default: OfxFieldDoubled`, `default: "false"`) or, for
a multi-dimensional property, as a list of one value per dimension
(`default: [10, 10]`). Values are carried as text; the property's type says
how to read them. The optional `struct:` key says which struct the values of a
property of fixed dimension form, in order: `point`, `range`, `rect` or `rgb`
(see STRUCTS). An enum property's `enum:` key gives the enum its values belong
to, or `none`, and `enumerators:` may give the enum's values in order (see
get_enums).

    /** @propset EffectDescriptor
        write: plugin
        props:
          - OfxPropType
          - OfxPluginPropFilePath | write=host
          - OfxPropVersion | optional
    */

    /** @propsetdef ParamCommon
        - OfxPropType
        - OfxPropName
    */

    /** @brief Description of the action...
        @actiondef
        inArgs:
          - OfxPropType
          - OfxImageEffectPropThumbnailRender | optional
        outArgs:
    */
    #define kOfxActionInstanceChanged "OfxActionInstanceChanged"

An entry in a set or in an action's arguments is a property name, optionally
followed by `|` and comma-separated options: `write=host`, `write=plugin` or
`write=all` overrides the set's write side, and `optional` (short for
`host_optional=true`) marks a property the set may lack, which the generated
accessors then read and write without treating its absence as an error.
"""

import os
import re
from pathlib import Path

import yaml

# The options a set or action-argument entry may give, and their values.
PROP_ENTRY_OPTIONS = {
    "write": ("host", "plugin", "all"),
    "host_optional": ("true", "false"),
}

# The keys each kind of metadata block may give.
PROPDEF_KEYS = (
    "type",
    "dimension",
    "values",
    "default",
    "introduced",
    "deprecated",
    "hostOptional",
    "struct",
    "enum",
    "enumerators",
)
PROPSET_KEYS = ("write", "valueType", "valueStruct", "props")
ACTIONDEF_KEYS = ("inArgs", "outArgs")

# The structs that a property's values may form, given by a @propdef's
# `struct` key, and that a parameter's value may form, given by its @propset's
# `valueStruct` key. Each has its members, in the order of the values, and the
# C type for each value type it may have.
STRUCTS = {
    "point": {
        "members": ("x", "y"),
        "ctypes": {"double": "OfxPointD", "int": "OfxPointI"},
    },
    "range": {
        "members": ("min", "max"),
        "ctypes": {"double": "OfxRangeD", "int": "OfxRangeI"},
    },
    "rect": {
        "members": ("x1", "y1", "x2", "y2"),
        "ctypes": {"double": "OfxRectD", "int": "OfxRectI"},
    },
    "rgb": {"members": ("r", "g", "b"), "ctypes": {"double": "OfxRGBColourD"}},
    "rgba": {"members": ("r", "g", "b", "a"), "ctypes": {"double": "OfxRGBAColourD"}},
    # The C API has no struct for a 3D point; the C++ bindings define these.
    "point3D": {
        "members": ("x", "y", "z"),
        "ctypes": {"double": "Ofx3DPointD", "int": "Ofx3DPointI"},
    },
}


def struct_ctype(
    owner: str, struct: str, value_type: str | None, count: int | None
) -> str:
    """Return the C type of a struct of `value_type` values, checking that the
    struct exists, takes that type, and, unless count is None, has `count`
    members. Raises ValueError otherwise."""
    if struct not in STRUCTS:
        raise ValueError(
            f"{owner}: unknown struct '{struct}'; it may be one of {', '.join(STRUCTS)}"
        )
    members = STRUCTS[struct]["members"]
    if count is not None and len(members) != count:
        raise ValueError(
            f"{owner}: a {struct} has {len(members)} values, but the dimension is {count}"
        )
    ctypes = STRUCTS[struct]["ctypes"]
    if not isinstance(value_type, str) or value_type not in ctypes:
        raise ValueError(
            f"{owner}: a {struct} holds {' or '.join(ctypes)} values, not {value_type}"
        )
    return ctypes[value_type]


def check_keys(kind: str, name: str, block: dict, allowed: tuple[str, ...]) -> None:
    """Raise ValueError if a metadata block gives a key that `allowed` lacks."""
    unknown = sorted(set(block) - set(allowed))
    if unknown:
        raise ValueError(
            f"{kind} {name}: unknown {', '.join(unknown)}; "
            f"a {kind} may give {', '.join(allowed)}"
        )


def parse_prop_entry(entry: str) -> tuple[str, dict[str, str]]:
    """Split a set or action-argument entry into its property name and options.

    Raises ValueError for an option, or a value of one, it does not recognise.
    """
    name, _, options_text = entry.partition("|")
    options = {}
    for item in options_text.split(","):
        key, has_value, value = (part.strip() for part in item.partition("="))
        if not key:
            continue
        if key == "optional" and not has_value:
            key, value = "host_optional", "true"
        elif value not in PROP_ENTRY_OPTIONS.get(key, ()):
            raise ValueError(
                f"unknown option '{item.strip()}' in property entry '{entry}'"
            )
        options[key] = value
    return name.strip(), options


def extract_inline_metadata(header_path: str | Path) -> dict:
    """Extract @propdef metadata from a C header file.

    Finds all /** ... */ comment blocks containing @propdef,
    extracts the YAML metadata, associates it with the next
    #define kOfx* line, and also extracts the doc text.

    Args:
        header_path: Path to the C header file.

    Returns:
        Dict mapping property string names (the quoted value in #define)
        to {"metadata": {...}, "doc": "...", "cname": "kOfx..."}.
        For properties whose YAML key starts with 'k' (like kOfxPropKeySym),
        the string name IS the cname.
    """
    header_path = Path(header_path)
    text = header_path.read_text()

    result = {}

    # Find all /** ... */ comment blocks
    # We need to find comments that contain @propdef, then find the next #define
    comment_pattern = re.compile(r"/\*\*(.*?)\*/", re.DOTALL)

    for match in comment_pattern.finditer(text):
        comment_body = match.group(1)

        # Check if this comment has @propdef
        if "@propdef" not in comment_body:
            continue

        # Split at @propdef
        parts = comment_body.split("@propdef", 1)
        doc_part = parts[0]
        yaml_part = parts[1]

        # Extract doc text: everything between @brief and @propdef
        doc_text = _clean_doc_text(doc_part)

        # Extract YAML: lines after @propdef until end of comment
        yaml_text = _clean_yaml_text(yaml_part)

        # Parse YAML
        try:
            metadata = yaml.safe_load(yaml_text)
        except yaml.YAMLError as e:
            raise ValueError(
                f"Failed to parse @propdef YAML in {header_path} "
                f"near offset {match.start()}: {e}\n"
                f"YAML text was:\n{yaml_text}"
            )

        if metadata is None:
            metadata = {}

        # Find the next #define after this comment
        after_comment = text[match.end() :]
        define_match = re.search(r'#define\s+(k\w+)\s+"([^"]+)"', after_comment)
        if not define_match:
            continue

        # Only consider defines that are close (within a few lines)
        # to avoid matching unrelated defines
        between = after_comment[: define_match.start()]
        if between.count("\n") > 3:
            continue

        cname = define_match.group(1)
        string_name = define_match.group(2)

        result[string_name] = {
            "metadata": metadata,
            "doc": doc_text,
            "cname": cname,
        }

    return result


def extract_all_inline_metadata(include_dir: str | Path) -> dict:
    """Extract @propdef metadata from all OFX header files.

    Args:
        include_dir: Path to the include directory containing ofx*.h files.

    Returns:
        Dict mapping property string names to metadata dicts,
        aggregated from all headers.
    """
    include_dir = Path(include_dir)
    all_props = {}

    for header in sorted(include_dir.glob("ofx*.h")):
        props = extract_inline_metadata(header)
        for name, data in props.items():
            if name in all_props:
                raise ValueError(
                    f"Duplicate property {name} found in {header} "
                    f"and previous definition"
                )
            all_props[name] = data

    return all_props


def get_properties_from_headers(include_dir: str | Path) -> dict:
    """Extract property metadata in the same format as the YAML 'properties' section.

    This is the main entry point for gen-props.py and gen-props-doc.py.
    Returns a dict in the same format as props_data['properties'] from
    the YAML file, so it's a drop-in replacement.

    Args:
        include_dir: Path to the include directory.

    Returns:
        Dict mapping property names (YAML-style keys) to metadata dicts.
        Keys are typically like "OfxPropName" (without k prefix),
        except for the special cases where the YAML key starts with 'k'.
    """
    all_inline = extract_all_inline_metadata(include_dir)
    props = {}

    for string_name, data in all_inline.items():
        metadata = dict(data["metadata"])
        cname = data["cname"]
        check_keys("@propdef", cname, metadata, PROPDEF_KEYS)
        _check_enum_keys(cname, metadata)

        # Normalize dimension: "N" (variable) -> 0 for internal use
        if metadata.get("dimension") == "N":
            metadata["dimension"] = 0

        _normalize_default(metadata, string_name)
        if "struct" in metadata:
            struct_ctype(
                cname, metadata["struct"], metadata["type"], metadata["dimension"]
            )

        # Determine the YAML-style key for this property.
        # Normally, the YAML key is the string value (e.g., "OfxPropName")
        # and the cname is "k" + key.
        # Special cases where cname != "k" + string_name need a cname field.
        # Also, properties whose string value starts with "k" (like "kOfxPropKeySym")
        # have the YAML key = string_name and cname = string_name.

        expected_cname = "k" + string_name
        if cname != expected_cname:
            metadata["cname"] = cname

        # The YAML key is the string_name (the quoted value in the #define)
        yaml_key = string_name

        props[yaml_key] = metadata

    return props


def _check_enum_keys(cname: str, metadata: dict) -> None:
    """Check that an enum property gives an `enum` key, and that no other
    property gives `enum` or `enumerators`."""
    if metadata.get("type") != "enum":
        for key in ("enum", "enumerators"):
            if key in metadata:
                raise ValueError(
                    f"{cname}: `{key}` is only for a property of type enum; {ENUM_DOC}"
                )
        return
    if "enum" not in metadata:
        raise ValueError(
            f"{cname}: an enum property needs an `enum` key: the name of the enum "
            f"its values belong to, such as `enum: PixelDepth`, a new name for a "
            f"new enum, or `enum: {NO_ENUM}` for no enum; {ENUM_DOC}"
        )
    name = metadata["enum"]
    if name != NO_ENUM and not (
        isinstance(name, str) and re.fullmatch(r"[A-Z][A-Za-z0-9]*", name)
    ):
        raise ValueError(
            f"{cname}: `enum: {name}` is neither a CamelCase enum name, such as "
            f"PixelDepth, nor {NO_ENUM}; {ENUM_DOC}"
        )
    if name == NO_ENUM and "enumerators" in metadata:
        raise ValueError(
            f"{cname}: `enumerators` is only for a property that has an enum; {ENUM_DOC}"
        )


def _normalize_default(metadata: dict, prop_name: str) -> None:
    """Turn a @propdef 'default:' scalar or list into a list of text values.

    Values are kept as text so one representation serves every property type;
    the consumer reads them according to the property's declared type.
    """
    if "default" not in metadata:
        return
    value = metadata["default"]
    values = value if isinstance(value, list) else [value]
    for v in values:
        if isinstance(v, bool):
            raise TypeError(
                f"default for {prop_name} is a YAML boolean; write the value "
                f'the property takes instead, e.g. default: "false" or default: 1'
            )
    metadata["default"] = [str(v) for v in values]


def _clean_doc_text(doc_part: str) -> str:
    """Clean the doc text portion of a doxygen comment (before @propdef).

    Strips leading * characters and excessive whitespace.
    """
    lines = doc_part.split("\n")
    cleaned = []
    for line in lines:
        # Remove leading whitespace and * characters
        stripped = line.strip()
        if stripped.startswith("*"):
            stripped = stripped[1:].strip()
        # Also handle lines starting with just spaces then *
        cleaned.append(stripped)

    # Join and clean up
    text = "\n".join(cleaned).strip()
    return text


def _clean_yaml_text(yaml_part: str) -> str:
    """Clean the YAML portion of a @propdef block.

    Strips leading * characters and comment formatting from each line,
    producing clean YAML.
    """
    lines = yaml_part.split("\n")
    cleaned = []
    for line in lines:
        # Remove leading whitespace, then optional * or leading spaces+*
        stripped = line.strip()
        if stripped.startswith("*"):
            stripped = stripped[1:]
            # Remove one leading space after * if present
            stripped = stripped.removeprefix(" ")
        # Skip empty lines at start
        if not cleaned and not stripped.strip():
            continue
        cleaned.append(stripped)

    # Remove trailing empty lines
    while cleaned and not cleaned[-1].strip():
        cleaned.pop()

    return "\n".join(cleaned)


# ---------------------------------------------------------------------------
# Enums (`enum` and `enumerators` in @propdef)
# ---------------------------------------------------------------------------

# Where the documentation explains the enum keys, for error messages.
ENUM_DOC = 'see "Enum properties" in Documentation/README.md'

# The `enum` of an enum property whose values get no enum.
NO_ENUM = "none"


def get_string_defines(include_dir: str | Path) -> dict[str, str]:
    """Collect every `#define kName "value"` macro in the headers.

    Returns {value: cname}, mapping each string literal to the C macro that
    defines it. If two macros share a value, the lexically first cname wins.
    """
    value_to_cname = {}
    pattern = re.compile(r'#define\s+(k\w+)\s+"([^"]+)"')
    for header in sorted(Path(include_dir).glob("*.h")):
        for m in pattern.finditer(header.read_text()):
            cname, value = m.group(1), m.group(2)
            if value not in value_to_cname or cname < value_to_cname[value]:
                value_to_cname[value] = cname
    return value_to_cname


def get_enums(props_metadata: dict, value_to_cname: dict[str, str]) -> dict[str, dict]:
    """Return the enums that the enum properties' `enum` keys give, by name, in
    name order.

    Each enum is a dict with `properties`, the string names of the properties
    whose values it holds, and `values`, one dict for each of its values in
    enumerator order: `name` (the C name of the value's #define, or None),
    `value` and `enumerator`.

    An enum's properties list the same values in the same order, unless one of
    them gives `enumerators`: the enum's values in order, each a value, or
    `value: Enumerator` to name its enumerator. Then each property's values
    must be among them. An enumerator is otherwise named after its value's C
    name, without the prefix that the C names of the enum's values share, up to
    a capital letter: kOfxBitDepthByte gives Byte. Raises ValueError, saying
    what to change, for an enum that these rules don't define.
    """
    by_enum: dict[str, list[str]] = {}
    for prop, md in props_metadata.items():
        if md.get("type") == "enum" and md["enum"] != NO_ENUM:
            by_enum.setdefault(md["enum"], []).append(prop)

    enums = {}
    for name in sorted(by_enum):
        cnames = {p: props_metadata[p].get("cname", "k" + p) for p in by_enum[name]}
        props = sorted(by_enum[name], key=cnames.get)
        givers = [p for p in props if "enumerators" in props_metadata[p]]
        if len(givers) > 1:
            raise ValueError(
                f"{' and '.join(cnames[p] for p in givers)} both give `enumerators` "
                f"for enum {name}; give them on one property only; {ENUM_DOC}"
            )
        if givers:
            source = cnames[givers[0]]
            order, names = _parse_enumerators(
                source, props_metadata[givers[0]]["enumerators"]
            )
            values_of_props = {v for p in props for v in props_metadata[p]["values"]}
            for p in props:
                if missing := [
                    v for v in props_metadata[p]["values"] if v not in order
                ]:
                    raise ValueError(
                        f"{cnames[p]}: {', '.join(missing)} is not among the "
                        f"`enumerators` of enum {name}, which {source} gives; add it "
                        f"at the end of that list; {ENUM_DOC}"
                    )
            if unused := [v for v in order if v not in values_of_props]:
                raise ValueError(
                    f"{source}: the `enumerators` of enum {name} give "
                    f"{', '.join(unused)}, which no property of the enum has; "
                    f"{ENUM_DOC}"
                )
        else:
            source = cnames[props[0]]
            order, names = props_metadata[props[0]]["values"], {}
            for p in props[1:]:
                if props_metadata[p]["values"] != order:
                    raise ValueError(
                        f"{cnames[p]} and {source} both have enum {name}, but "
                        f"different values; give them the same values in the same "
                        f"order, or give `enumerators` on one of them to list the "
                        f"enum's values in order; {ENUM_DOC}"
                    )

        values = [{"name": value_to_cname.get(v), "value": v} for v in order]
        for entry in values:
            if entry["name"] is None and entry["value"] not in names:
                raise ValueError(
                    f'{source}: value "{entry["value"]}" of enum {name} has no '
                    f"#define to name its enumerator after; name it in "
                    f'`enumerators`, as `- "{entry["value"]}": Name`; {ENUM_DOC}'
                )
        derived = [e for e in values if e["value"] not in names]
        for entry, enumerator in zip(
            derived, _strip_common_prefix([e["name"] for e in derived])
        ):
            entry["enumerator"] = enumerator
        for entry in values:
            entry.setdefault("enumerator", names.get(entry["value"]))
        enumerators = [e["enumerator"] for e in values]
        if repeated := sorted({e for e in enumerators if enumerators.count(e) > 1}):
            raise ValueError(
                f"{source}: enum {name} has these enumerators twice: "
                f"{', '.join(repeated)}; give them different names in `enumerators`; "
                f"{ENUM_DOC}"
            )
        enums[name] = {"properties": props, "values": values}
    return enums


def _parse_enumerators(cname: str, items) -> tuple[list[str], dict[str, str]]:
    """Return the values that an `enumerators` list gives, in order, and the
    enumerator names it gives some of them."""
    if not isinstance(items, list) or not items:
        raise ValueError(
            f"{cname}: `enumerators` must be a list of the enum's values; {ENUM_DOC}"
        )
    order, names = [], {}
    for item in items:
        if isinstance(item, dict) and len(item) == 1:
            ((value, enumerator),) = item.items()
            if not isinstance(enumerator, str) or not re.fullmatch(
                r"[A-Z]\w*", enumerator
            ):
                raise ValueError(
                    f"{cname}: enumerator {enumerator!r} for {value!r} is not a "
                    f"CamelCase C++ identifier; {ENUM_DOC}"
                )
            names[value] = enumerator
        else:
            value = item
        if not isinstance(value, str):
            raise TypeError(
                f"{cname}: `enumerators` entry {item!r} is not a value or "
                f'`value: Enumerator`; quote a value such as "true"; {ENUM_DOC}'
            )
        if value in order:
            raise ValueError(f"{cname}: `enumerators` gives {value} twice")
        order.append(value)
    return order, names


def _strip_common_prefix(cnames: list[str]) -> list[str]:
    """Return each C name without the prefix that they all share, cut before a
    capital letter: kOfxImageFieldNone and kOfxImageFieldLower give None and
    Lower."""
    cut = len(os.path.commonprefix(cnames))
    while cut and not all(len(c) > cut and c[cut].isupper() for c in cnames):
        cut -= 1
    return [c[cut:] for c in cnames]


# ---------------------------------------------------------------------------
# Property set extraction (@propset / @propsetdef)
# ---------------------------------------------------------------------------


def extract_propsets(header_path: str | Path) -> dict:
    """Extract @propset and @propsetdef blocks from a C header file.

    @propset blocks define property sets with a write mode and list of props:
        /** @propset EffectDescriptor
            write: plugin
            props:
              - OfxPropType
        */

    @propsetdef blocks define reusable prop lists (expanded via _REF):
        /** @propsetdef ParamCommon
            - OfxPropType
            - OfxPropName
        */

    Returns:
        Dict matching the YAML 'propertySets' format:
        - Regular sets: {"SetName": {"write": "host", "props": [...]}}
        - DEF lists: {"Name_DEF": ["prop1", "prop2", ...]}
    """
    header_path = Path(header_path)
    text = header_path.read_text()
    result = {}

    comment_pattern = re.compile(r"/\*\*(.*?)\*/", re.DOTALL)

    for match in comment_pattern.finditer(text):
        comment_body = match.group(1)

        # Check for @propsetdef first (more specific match)
        propsetdef_match = re.search(r"@propsetdef\s+(\w+)", comment_body)
        if propsetdef_match:
            base_name = propsetdef_match.group(1)
            yaml_text = comment_body.split("@propsetdef " + base_name, 1)[1]
            yaml_text = _clean_yaml_text(yaml_text)
            try:
                data = yaml.safe_load(yaml_text)
            except yaml.YAMLError as e:
                raise ValueError(
                    f"Failed to parse @propsetdef YAML in {header_path} "
                    f"near offset {match.start()}: {e}\n"
                    f"YAML text was:\n{yaml_text}"
                )
            if data is None:
                data = []
            result[base_name + "_DEF"] = data
            continue

        # Check for @propset
        propset_match = re.search(r"@propset\s+(\w+)", comment_body)
        if propset_match:
            name = propset_match.group(1)
            yaml_text = comment_body.split("@propset " + name, 1)[1]
            yaml_text = _clean_yaml_text(yaml_text)
            try:
                data = yaml.safe_load(yaml_text)
            except yaml.YAMLError as e:
                raise ValueError(
                    f"Failed to parse @propset YAML in {header_path} "
                    f"near offset {match.start()}: {e}\n"
                    f"YAML text was:\n{yaml_text}"
                )
            if data is None:
                data = {}
            result[name] = data

    return result


def get_propsets_from_headers(include_dir: str | Path) -> dict:
    """Extract all property set definitions from OFX header files.

    Scans all ofx*.h files and aggregates @propset/@propsetdef blocks.
    Returns a dict in the same format as props_data['propertySets'] from
    the YAML file.
    """
    include_dir = Path(include_dir)
    all_sets = {}

    for header in sorted(include_dir.glob("ofx*.h")):
        sets = extract_propsets(header)
        for name, data in sets.items():
            if name in all_sets:
                raise ValueError(
                    f"Duplicate property set {name} found in {header} "
                    f"and previous definition"
                )
            if isinstance(data, dict):
                check_keys("@propset", name, data, PROPSET_KEYS)
            all_sets[name] = data

    return all_sets


# A @propsetdef fragment is stored as "<name>_DEF", and a set or another
# fragment includes it with a "<name>_REF" entry in its list.


def _fragments(propsets: dict) -> dict[str, list[str]]:
    return {
        key.removesuffix("_DEF"): items or []
        for key, items in propsets.items()
        if key.endswith("_DEF")
    }


def _expand_refs(
    items: list[str], fragments: dict[str, list[str]], path: tuple[str, ...] = ()
) -> list[str]:
    """Replace each fragment reference in items with the fragment's entries,
    expanding the fragments that those entries include in turn."""
    expanded = []
    for item in items:
        if not item.endswith("_REF"):
            expanded.append(item)
            continue
        name = item.removesuffix("_REF")
        if name in path:
            raise ValueError(f"fragment {name} includes itself: {' > '.join(path)}")
        if name not in fragments:
            raise ValueError(f"{item}: there is no @propsetdef {name}")
        expanded += _expand_refs(fragments[name], fragments, (*path, name))
    return expanded


def _check_no_repeats(owner: str, entries: list[str]) -> None:
    names = [parse_prop_entry(entry)[0] for entry in entries]
    repeated = sorted({name for name in names if names.count(name) > 1})
    if repeated:
        raise ValueError(f"{owner} has these properties twice: {', '.join(repeated)}")


def expand_propsets(propsets: dict) -> dict:
    """Return the property sets of get_propsets_from_headers() without the
    fragments, each set's entries with its fragments expanded in place.

    Raises ValueError if a set has a property twice, directly or through its
    fragments. The argument is left unchanged.
    """
    fragments = _fragments(propsets)
    sets = {}
    for name, pset in propsets.items():
        if name.endswith("_DEF"):
            continue
        if pset.get("props"):
            pset = {**pset, "props": _expand_refs(pset["props"], fragments, (name,))}
            _check_no_repeats(name, pset["props"])
        sets[name] = pset
    return sets


def get_propset_fragments(propsets: dict) -> dict[str, dict]:
    """Return each fragment of get_propsets_from_headers(), by name.

    Each fragment is a dict with `props`, its entries with the fragments it
    includes expanded, and `users`, the sorted names of the sets that include
    it, directly or through other fragments.
    """
    fragments = _fragments(propsets)
    result = {
        name: {"props": _expand_refs(items, fragments, (name,)), "users": []}
        for name, items in fragments.items()
    }
    for set_name, pset in propsets.items():
        if set_name.endswith("_DEF"):
            continue
        pending = list(pset.get("props") or [])
        reached = set()
        while pending:
            item = pending.pop()
            name = item.removesuffix("_REF")
            if item.endswith("_REF") and name not in reached:
                reached.add(name)
                pending += fragments[name]
        for name in reached:
            result[name]["users"].append(set_name)
    for fragment in result.values():
        fragment["users"].sort()
    return result


def get_param_types(include_dir: str | Path, propsets: dict) -> list[dict]:
    """Return every parameter type that the headers define, each with the
    property set that describes it, in definition order.

    Each type is a dict with `name` (the macro, such as kOfxParamTypeDouble2D),
    `value` and `propset`. A type's set is named Param followed by the type's
    value without its OfxParamType prefix: ParamDouble2D for
    OfxParamTypeDouble2D. Raises ValueError if a type has no set, or if a set
    whose name is Param followed by a capital letter belongs to no type.
    """
    types = []
    for header in sorted(Path(include_dir).glob("*.h")):
        for line in header.read_text().splitlines():
            match = _DEFINE.match(line)
            if not match or not match[1].startswith("kOfxParamType"):
                continue
            value = match[2].strip('"')
            propset = "Param" + value.removeprefix("OfxParamType")
            if propset not in propsets:
                raise ValueError(f"{match[1]}: there is no @propset {propset}")
            types.append({"name": match[1], "value": value, "propset": propset})
    typed = {t["propset"] for t in types}
    untyped = sorted(
        name
        for name in propsets
        if re.match(r"Param[A-Z]", name)
        and not name.endswith("_DEF")
        and name not in typed
    )
    if untyped:
        raise ValueError(
            f"these sets belong to no parameter type: {', '.join(untyped)}"
        )
    return types


# The @propdef type constant that means a property takes its parameter's
# value type.
VALUE_TYPE = "valueType"

# The @propdef dimension constant that means a property has as many values as
# its parameter: as many as the members of its set's valueStruct, or 1.
VALUE_STRUCT = "valueStruct"

# The types a property may take through the property suite. A value-typed
# property's types follow this order, and its C++ traits use the first.
SUITE_TYPES = ("int", "double", "string", "pointer")


def param_value_types(
    param_types: list[dict], props_by_set: dict, props_metadata: dict
) -> dict[str, str]:
    """Return the value type of each parameter type's property set, by
    set name, and give each property whose @propdef type is `valueType`
    the actual types it takes, and each whose dimension is `valueStruct`
    its dimension.

    A parameter type's @propset gives the param's value type in its
    valueType entry: the type the parameter suite passes them as, or bool
    for an int that holds 0 or 1. A property whose type depends on the
    parameter's type, such as the default and the range, is listed as
    `type: valueType` to signify that. Its metadata then gets typeFrom:
    valueType, and its type becomes the list of the types it takes across
    those sets, with bool as int.

    A parameter with several values also gives the struct they form in a
    valueStruct entry. A property with one value for each of the
    parameter's values, such as the default and the dimension labels, is
    listed as `dimension: valueStruct`. Its metadata then gets
    dimensionFrom: valueStruct, and its dimension becomes 0, since it
    differs from set to set. Its default is one value, for every
    dimension, or one value for each member of the largest struct of the
    sets that hold it; a set with a smaller struct takes the first values.

    Raises ValueError if a property gives more than one type, if a set
    that isn't a parameter type's has a valueType or valueStruct or holds
    a property of type valueType or dimension valueStruct, if a parameter
    type's set holds a property of type valueType but has no valueType,
    or has a valueType but no such property, if its valueStruct doesn't
    hold values of its valueType, if no set holds a property of type
    valueType or dimension valueStruct, or if such a property's default
    has too few values for a set that holds it.
    """
    if many := sorted(
        name
        for name, md in props_metadata.items()
        if isinstance(md["type"], list) and len(md["type"]) > 1
    ):
        raise ValueError(
            f"{', '.join(many)}: a property whose type depends on the "
            f"parameter's type gives type: {VALUE_TYPE}, not a list"
        )
    value_typed = {
        name for name, md in props_metadata.items() if md["type"] == VALUE_TYPE
    }
    struct_sized = {
        name for name, md in props_metadata.items() if md["dimension"] == VALUE_STRUCT
    }
    param_sets = {t["propset"] for t in param_types}
    taken = {name: set() for name in value_typed}
    held = set()
    value_types = {}
    for pset, data in props_by_set.items():
        if not isinstance(data, dict):
            continue
        names = {parse_prop_entry(p)[0] for p in data.get("props") or []}
        typed = names & value_typed
        sized = names & struct_sized
        held |= typed | sized
        value_type = data.get(VALUE_TYPE)
        if pset not in param_sets:
            if value_type or VALUE_STRUCT in data:
                raise ValueError(
                    f"{pset}: valueType and valueStruct are only for "
                    f"parameter types' sets"
                )
            if typed or sized:
                raise ValueError(
                    f"{pset}: holds {', '.join(sorted(typed | sized))}, whose "
                    f"type or dimension is a parameter's, but is no parameter "
                    f"type's set"
                )
            continue
        if typed and not value_type:
            raise ValueError(
                f"{pset}: holds {', '.join(sorted(typed))}, whose type is the "
                f"set's valueType, but has no valueType"
            )
        if value_type and not typed:
            raise ValueError(
                f"{pset}: has a valueType, but no property whose type depends on it"
            )
        if struct := data.get(VALUE_STRUCT):
            struct_ctype(pset, struct, value_type, None)
        members = len(STRUCTS[struct]["members"]) if struct else 1
        for name in sized:
            defaults = props_metadata[name].get("default", [])
            if 1 < len(defaults) < members:
                raise ValueError(
                    f"{pset}: {name} has {members} values, but its default "
                    f"gives only {len(defaults)}"
                )
        if value_type:
            value_types[pset] = value_type
            for name in typed:
                taken[name].add("int" if value_type == "bool" else value_type)
    if unheld := sorted((value_typed | struct_sized) - held):
        raise ValueError(
            f"{', '.join(unheld)}: type {VALUE_TYPE} or dimension "
            f"{VALUE_STRUCT}, but no set holds it"
        )
    for name, types in taken.items():
        props_metadata[name]["type"] = [t for t in SUITE_TYPES if t in types]
        props_metadata[name]["typeFrom"] = VALUE_TYPE
    for name in struct_sized:
        props_metadata[name]["dimension"] = 0
        props_metadata[name]["dimensionFrom"] = VALUE_STRUCT
    return value_types


# ---------------------------------------------------------------------------
# Action extraction (@actiondef)
# ---------------------------------------------------------------------------


def extract_actions(header_path: str | Path) -> dict:
    """Extract @actiondef blocks from a C header file.

    @actiondef blocks are embedded in doxygen comments before action
    #define lines (or the CustomParamInterpFunc typedef):

        /** @brief Description...
            @actiondef
            inArgs:
              - OfxPropType
            outArgs:
        */
        #define kOfxActionInstanceChanged "OfxActionInstanceChanged"

    Returns:
        Dict mapping action string names to {"inArgs": [...], "outArgs": [...]},
        matching the YAML 'Actions' format.
    """
    header_path = Path(header_path)
    text = header_path.read_text()
    result = {}

    comment_pattern = re.compile(r"/\*\*(.*?)\*/", re.DOTALL)

    for match in comment_pattern.finditer(text):
        comment_body = match.group(1)

        if "@actiondef" not in comment_body:
            continue

        # Split at @actiondef and parse the YAML portion
        yaml_text = comment_body.split("@actiondef", 1)[1]
        yaml_text = _clean_yaml_text(yaml_text)

        try:
            data = yaml.safe_load(yaml_text)
        except yaml.YAMLError as e:
            raise ValueError(
                f"Failed to parse @actiondef YAML in {header_path} "
                f"near offset {match.start()}: {e}\n"
                f"YAML text was:\n{yaml_text}"
            )

        if data is None:
            data = {}

        # Find the next #define or typedef after this comment
        after_comment = text[match.end() :]
        action_name = None

        # Try #define first
        define_match = re.search(r'#define\s+\w+\s+"([^"]+)"', after_comment)
        if define_match:
            between = after_comment[: define_match.start()]
            if between.count("\n") <= 3:
                action_name = define_match.group(1)

        # Try typedef (for CustomParamInterpFunc)
        if action_name is None:
            typedef_match = re.search(r"typedef\s+\w+\s+\((\w+)\)", after_comment)
            if typedef_match:
                between = after_comment[: typedef_match.start()]
                if between.count("\n") <= 3:
                    # OfxCustomParamInterpFuncV1 -> CustomParamInterpFunc
                    typedef_name = typedef_match.group(1)
                    if typedef_name == "OfxCustomParamInterpFuncV1":
                        action_name = "CustomParamInterpFunc"
                    else:
                        action_name = typedef_name

        if action_name:
            result[action_name] = data

    return result


def get_actions_from_headers(include_dir: str | Path) -> dict:
    """Extract all action definitions from OFX header files.

    Scans all ofx*.h files and aggregates @actiondef blocks.
    Returns a dict in the same format as props_data['Actions'] from
    the YAML file.
    """
    include_dir = Path(include_dir)
    all_actions = {}

    for header in sorted(include_dir.glob("ofx*.h")):
        actions = extract_actions(header)
        for name, data in actions.items():
            if name in all_actions:
                raise ValueError(
                    f"Duplicate action {name} found in {header} and previous definition"
                )
            check_keys("@actiondef", name, data, ACTIONDEF_KEYS)
            all_actions[name] = data

    return all_actions


# ---------------------------------------------------------------------------
# Constants that the headers define outside the inline metadata: the status
# codes and the colourspaces of the native colour config. Both are returned as
# plain data, for any language's generator to use.
# ---------------------------------------------------------------------------

_DEFINE = re.compile(r"^#define\s+(\w+)\s+(.*?)\s*(?:/\*.*\*/)?\s*$")
_STATUS_VALUE = re.compile(r"^(?:\(\s*\(int\)\s*(-?\d+)\s*\)|(-?\d+))$")


def get_status_codes_from_headers(include_dir: str | Path) -> list[dict]:
    """Return every OfxStatus code that the headers define, in definition order.

    Each code is a dict with `name` (the macro), `value` and `header` (the file
    name). Headers are read in name order. Some names are older aliases for
    another code's value, such as kOfxStatGLOutOfMemory for
    kOfxStatGPUOutOfMemory; an alias comes after the name that it aliases.
    """
    codes = []
    for header in sorted(Path(include_dir).glob("*.h")):
        for line in header.read_text().splitlines():
            match = _DEFINE.match(line)
            if not match or not match[1].startswith("kOfxStat"):
                continue
            value = _STATUS_VALUE.match(match[2])
            if not value:
                raise ValueError(f"{header.name}: can't read the value of {match[1]}")
            codes.append(
                {
                    "name": match[1],
                    "value": int(value[1] or value[2]),
                    "header": header.name,
                }
            )
    return codes


_SUITE_STRUCT = re.compile(r"^typedef\s+struct\s+(Ofx\w*Suite)V(\d+)\b")


def get_suites(include_dir: str | Path) -> list[dict]:
    """Return every suite version that the headers define, in header name order
    and then definition order.

    Each is a dict with `struct` (OfxMessageSuiteV2), `name` (the name macro,
    kOfxMessageSuite), `value` (the macro's string, OfxMessageSuite), `version`
    and `header`. A suite's struct is its name macro's string followed by V and
    the version. Raises ValueError if a struct has no name macro, or a name
    macro no struct.
    """
    headers = sorted(Path(include_dir).glob("*.h"))
    names = {}
    for header in headers:
        for line in header.read_text().splitlines():
            match = _DEFINE.match(line)
            if match and match[1].endswith("Suite"):
                names[match[2].strip('"')] = match[1]
    suites = []
    for header in headers:
        for line in header.read_text().splitlines():
            match = _SUITE_STRUCT.match(line)
            if not match:
                continue
            value, version = match[1], int(match[2])
            if value not in names:
                raise ValueError(
                    f"{header.name}: no name macro for {match[1]}V{version}"
                )
            suites.append(
                {
                    "struct": f"{value}V{version}",
                    "name": names[value],
                    "value": value,
                    "version": version,
                    "header": header.name,
                }
            )
    unused = sorted(set(names.values()) - {suite["name"] for suite in suites})
    if unused:
        raise ValueError(f"these suite names have no struct: {', '.join(unused)}")
    return suites


def get_native_colourspaces(include_dir: str | Path) -> dict:
    """Read the native colour config that ofxColour.h includes.

    Returns a dict with `identifier` (kOfxConfigIdentifier's value), `header`
    (the config header's file name) and `colourspaces`, which lists the
    config's colourspaces and then its roles, in header order. Each entry is a
    dict with `name` (the macro), `value` (the identifier string), `role`, and
    the attributes that the header gives: `label`, `encoding`, `is_data`,
    `is_basic`, `is_core` and `is_display` (None where the header has no such
    macro, as for a role's encoding).
    """
    include_dir = Path(include_dir)
    included = re.search(
        r'#include\s+"(ofx-native-[^"]+\.h)"', (include_dir / "ofxColour.h").read_text()
    )
    if not included:
        raise ValueError("ofxColour.h includes no native config header")
    header = include_dir / included[1]

    defines: dict[str, str] = {}
    order: list[str] = []
    for line in header.read_text().splitlines():
        match = _DEFINE.match(line)
        if match:
            defines[match[1]] = match[2]
            order.append(match[1])

    def text(name: str) -> str | None:
        value = defines.get(name)
        return value.strip('"') if value is not None else None

    def flag(name: str) -> bool | None:
        value = defines.get(name)
        return None if value is None else value == "true"

    colourspaces = [
        {
            "name": name,
            "value": text(name),
            "role": name.startswith("kOfxColourspaceRole"),
            "label": text(name + "Label"),
            "encoding": text(name + "Encoding"),
            "is_data": flag(name + "IsData"),
            "is_basic": flag(name + "IsBasic"),
            "is_core": flag(name + "IsCore"),
            "is_display": flag(name + "IsDisplay"),
        }
        for name in order
        if name + "IsBasic" in defines
    ]
    return {
        "identifier": text("kOfxConfigIdentifier"),
        "header": header.name,
        "colourspaces": colourspaces,
    }
