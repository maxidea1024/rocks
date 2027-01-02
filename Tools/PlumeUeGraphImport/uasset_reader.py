"""Reader for uncooked UE 5.8 editor packages (.uasset), used by the Plume UE graph converter.

Follows the engine's own serializers (PackageFileSummary.cpp, ObjectResource.cpp, PropertyTag.cpp,
PropertyTypeName.cpp, EdGraphPin.cpp, EdGraphNode.cpp, Text.cpp). It reads the name/import/export
maps, each export's tagged properties and, for graph nodes, the pin array (with links resolved to
node and pin names). Values it cannot decode are kept as raw bytes, never guessed.

Usage: uasset_reader.py <file.uasset> [--json <out.json>] [--graph] [--props <class substring>]
"""

import json
import struct
import sys
from pathlib import Path


class ReadError(Exception):
    pass


# EUnrealEngineObjectUE5Version values (ObjectVersion.h — INITIAL_VERSION = 1000, then +1 each).
UE5_OPTIONAL_RESOURCES = 1003
UE5_REMOVE_OBJECT_EXPORT_PACKAGE_GUID = 1005
UE5_ADD_SOFTOBJECTPATH_LIST = 1008
UE5_SCRIPT_SERIALIZATION_OFFSET = 1010
UE5_PROPERTY_TAG_EXTENSION = 1011
UE5_PROPERTY_TAG_COMPLETE_TYPE_NAME = 1012
UE5_METADATA_SERIALIZATION_OFFSET = 1014
UE5_VERSE_CELLS = 1015
UE5_PACKAGE_SAVED_HASH = 1016

# EUnrealEngineObjectUE4Version values (ObjectVersion.h).
UE4_64BIT_EXPORTMAP_SERIALSIZES = 511
UE4_ADDED_PACKAGE_SUMMARY_LOCALIZATION_ID = 516
UE4_NON_OUTER_PACKAGE_IMPORT = 520

# Custom version GUIDs (DevObjectVersion.cpp) gating pin fields (EdGraphPin.cpp).
UE5_MAIN_GUID = "697DD581E64F41ABAA4A51ECBEB7B628"  # EdGraphPinSourceIndex = 50
UE5_RELEASE_GUID = "D89B5E4224BD4D468412ACA8DF641779"  # SerializeFloatPinDefaultValuesAsSinglePrecision = 36
# FFortniteMainBranchObjectVersion (FortniteMainBranchObjectVersions.inl) gating the Base text history
# DevNotes string (TextHistory.cpp FTextHistory_Base::Serialize).
FORTNITE_MAIN_GUID = "601D1886AC644F84AA16D3DE0DEAC7D6"
FORTNITE_MAIN_ADD_DEV_NOTES_TO_FTEXT = 260
# EPackageFlags PKG_FilterEditorOnly (ObjectMacros.h): the package was saved without editor-only data.
PKG_FILTER_EDITOR_ONLY = 0x80000000

# Legacy tags (before PROPERTY_TAG_COMPLETE_TYPE_NAME) do not name map key/value structs; the
# engine takes them from the property definition. Known Niagara properties (NiagaraNodeParameterMapGet.h).
LEGACY_CONTAINER_STRUCTS = {
    "PinOutputToPinDefaultPersistentId": ("Guid", "Guid"),
}


class Reader:
    def __init__(self, data, names=None, pos=0, end=None, text_dev_notes=False):
        self.data = data
        self.pos = pos
        self.end = len(data) if end is None else end
        self.names = names
        # Base text histories carry a DevNotes string (package FortniteMainBranch version >= 260).
        self.text_dev_notes = text_dev_notes

    def take(self, count):
        if count < 0 or self.pos + count > self.end:
            raise ReadError(f"read past end at {self.pos} (+{count}, end {self.end})")
        chunk = self.data[self.pos:self.pos + count]
        self.pos += count
        return chunk

    def u8(self):
        return self.take(1)[0]

    def i8(self):
        return struct.unpack("<b", self.take(1))[0]

    def i16(self):
        return struct.unpack("<h", self.take(2))[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def i32(self):
        return struct.unpack("<i", self.take(4))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def i64(self):
        return struct.unpack("<q", self.take(8))[0]

    def u64(self):
        return struct.unpack("<Q", self.take(8))[0]

    def f32(self):
        return struct.unpack("<f", self.take(4))[0]

    def f64(self):
        return struct.unpack("<d", self.take(8))[0]

    def bool32(self):
        value = self.u32()
        if value not in (0, 1):
            raise ReadError(f"bad bool {value} at {self.pos - 4}")
        return bool(value)

    def guid(self):
        a, b, c, d = struct.unpack("<IIII", self.take(16))
        return f"{a:08X}{b:08X}{c:08X}{d:08X}"

    def fstring(self):
        length = self.i32()
        if length == 0:
            return ""
        if length > 0:
            raw = self.take(length)
            return raw[:-1].decode("latin-1")
        raw = self.take(-length * 2)
        return raw[:-2].decode("utf-16le")

    def fname(self):
        index = self.i32()
        number = self.i32()
        if self.names is None or not 0 <= index < len(self.names):
            raise ReadError(f"bad name index {index} at {self.pos - 8}")
        base = self.names[index]
        return base if number == 0 else f"{base}_{number - 1}"

    def ftext(self):
        flags = self.u32()
        history = self.i8()
        if history == -1:
            has = self.bool32()
            return {"text": self.fstring() if has else "", "flags": flags}
        if history == 0:
            namespace = self.fstring()
            key = self.fstring()
            source = self.fstring()
            value = {"text": source, "namespace": namespace, "key": key, "flags": flags}
            if self.text_dev_notes:
                value["devNotes"] = self.fstring()
            return value
        raise ReadError(f"unsupported text history {history}")


NATIVE_STRUCTS = {
    "Guid": lambda r: r.guid(),
    "Vector": lambda r: [r.f64(), r.f64(), r.f64()],
    "Vector3f": lambda r: [r.f32(), r.f32(), r.f32()],
    "Vector2D": lambda r: [r.f64(), r.f64()],
    "Vector2f": lambda r: [r.f32(), r.f32()],
    "Vector4": lambda r: [r.f64(), r.f64(), r.f64(), r.f64()],
    "Vector4f": lambda r: [r.f32(), r.f32(), r.f32(), r.f32()],
    "LinearColor": lambda r: [r.f32(), r.f32(), r.f32(), r.f32()],
    "Color": lambda r: list(r.take(4)),
    "Rotator": lambda r: [r.f64(), r.f64(), r.f64()],
    "Quat": lambda r: [r.f64(), r.f64(), r.f64(), r.f64()],
    # TMatrix<double>::Serialize (Core/Public/Math/Matrix.h): 16 doubles M[0][0], M[0][1], ..., M[3][3] in
    # serialized byte order (row major — not the text export FPlane order).
    "Matrix": lambda r: [r.f64() for _ in range(16)],
    "IntPoint": lambda r: [r.i32(), r.i32()],
    "IntVector": lambda r: [r.i32(), r.i32(), r.i32()],
    "DateTime": lambda r: r.i64(),
    "Timespan": lambda r: r.i64(),
    "SoftObjectPath": lambda r: soft_object_path(r),
    # FRichCurveKey::Serialize (RichCurve.cpp): untagged, InterpMode·TangentMode·TangentWeightMode
    # (1 byte each), then Time·Value·ArriveTangent·ArriveTangentWeight·LeaveTangent·LeaveTangentWeight.
    "RichCurveKey": lambda r: {
        "interpMode": r.u8(), "tangentMode": r.u8(), "tangentWeightMode": r.u8(),
        "time": r.f32(), "value": r.f32(), "arriveTangent": r.f32(), "arriveTangentWeight": r.f32(),
        "leaveTangent": r.f32(), "leaveTangentWeight": r.f32()},
}


def soft_object_path(reader):
    package = reader.fname()
    asset = reader.fname()
    sub = reader.fstring()
    return f"{package}.{asset}" + (f":{sub}" if sub else "")


class Package:
    def __init__(self, path):
        self.path = Path(path)
        self.data = self.path.read_bytes()
        self.read_summary()
        self.read_names()
        self.read_imports()
        self.read_exports()

    def read_summary(self):
        r = Reader(self.data)
        if r.u32() != 0x9E2A83C1:
            raise ReadError("not a package")
        legacy = r.i32()
        if legacy not in (-7, -8, -9):
            raise ReadError(f"unsupported legacy file version {legacy}")
        r.i32()  # LegacyUE3Version
        self.ue4 = r.i32()
        self.ue5 = r.i32() if legacy <= -8 else 0
        r.i32()  # licensee
        if self.ue5 >= UE5_PACKAGE_SAVED_HASH:
            r.take(20)  # SavedHash
            r.i32()  # TotalHeaderSize
        count = r.i32()
        self.custom_versions = {}
        for _ in range(count):
            key = r.guid()
            self.custom_versions[key] = r.i32()
        if self.ue5 < UE5_PACKAGE_SAVED_HASH:
            r.i32()  # TotalHeaderSize
        r.fstring()  # PackageName
        self.package_flags = r.u32()
        # TextHistory.cpp FTextHistory_Base::Serialize: version >= AddDevNotesToFText and not editor-only filtered.
        self.text_dev_notes = (self.custom_versions.get(FORTNITE_MAIN_GUID, 0) >= FORTNITE_MAIN_ADD_DEV_NOTES_TO_FTEXT
                               and not self.package_flags & PKG_FILTER_EDITOR_ONLY)
        self.name_count = r.i32()
        self.name_offset = r.i32()
        self.soft_path_count = 0
        self.soft_path_offset = 0
        if self.ue5 >= UE5_ADD_SOFTOBJECTPATH_LIST:
            self.soft_path_count = r.i32()
            self.soft_path_offset = r.i32()
        if not self.package_flags & PKG_FILTER_EDITOR_ONLY and self.ue4 >= UE4_ADDED_PACKAGE_SUMMARY_LOCALIZATION_ID:
            r.fstring()  # LocalizationId
        r.i32()
        r.i32()  # gatherable text
        self.export_count = r.i32()
        self.export_offset = r.i32()
        self.import_count = r.i32()
        self.import_offset = r.i32()
        self.cell_export_offset = 0
        if self.ue5 >= UE5_VERSE_CELLS:
            r.i32()
            self.cell_export_offset = r.i32()
            r.i32()
            r.i32()  # cell imports
        self.metadata_offset = 0
        if self.ue5 >= UE5_METADATA_SERIALIZATION_OFFSET:
            self.metadata_offset = r.i32()
        self.depends_offset = r.i32()

    def read_names(self):
        r = Reader(self.data, pos=self.name_offset)
        self.names = []
        for _ in range(self.name_count):
            self.names.append(r.fstring())
            r.u16()
            r.u16()

    def read_imports(self):
        r = Reader(self.data, self.names, self.import_offset)
        self.imports = []
        for _ in range(self.import_count):
            class_package = r.fname()
            class_name = r.fname()
            outer = r.i32()
            name = r.fname()
            if self.ue4 >= UE4_NON_OUTER_PACKAGE_IMPORT:
                r.fname()  # PackageName
            if self.ue5 >= UE5_OPTIONAL_RESOURCES:
                r.bool32()  # bImportOptional
            self.imports.append({"class": class_name, "classPackage": class_package,
                                 "outer": outer, "name": name})

    def read_exports(self):
        # Entry layout is fixed for one file version; derive the stride from the next table.
        following = min(o for o in (self.import_offset, self.cell_export_offset, self.depends_offset,
                                    self.metadata_offset) if o > self.export_offset)
        stride = (following - self.export_offset) // max(self.export_count, 1)
        self.exports = []
        for index in range(self.export_count):
            r = Reader(self.data, self.names, self.export_offset + index * stride)
            class_index = r.i32()
            super_index = r.i32()
            r.i32()  # template
            outer = r.i32()
            name = r.fname()
            flags = r.u32()
            size = r.i64() if self.ue4 >= UE4_64BIT_EXPORTMAP_SERIALSIZES else r.i32()
            offset = r.i64() if self.ue4 >= UE4_64BIT_EXPORTMAP_SERIALSIZES else r.i32()
            r.pos = self.export_offset + index * stride + stride - 16
            script_start = r.i64()
            script_end = r.i64()
            self.exports.append({"index": index, "classIndex": class_index, "super": super_index,
                                 "outer": outer, "name": name, "flags": flags, "size": size,
                                 "offset": offset, "scriptStart": script_start,
                                 "scriptEnd": script_end})

    def ref_name(self, index):
        if index == 0:
            return None
        if index > 0:
            return self.exports[index - 1]["name"]
        return self.imports[-index - 1]["name"]

    def ref_path(self, index):
        parts = []
        while index != 0:
            if index > 0:
                entry = self.exports[index - 1]
            else:
                entry = self.imports[-index - 1]
            parts.append(entry["name"])
            index = entry["outer"]
        return ".".join(reversed(parts))

    def class_name(self, export):
        return self.ref_name(export["classIndex"])

    # ---- tagged properties ----

    def read_type_name(self, r):
        nodes = []
        remaining = 1
        while remaining > 0:
            name = r.fname()
            inner = r.i32()
            nodes.append((name, inner))
            remaining += inner - 1
        tree, _ = self.build_type(nodes, 0)
        return tree

    def build_type(self, nodes, at):
        name, inner = nodes[at]
        at += 1
        params = []
        for _ in range(inner):
            child, at = self.build_type(nodes, at)
            params.append(child)
        return (name, params), at

    def read_extensions(self, r):
        ext = r.u8()
        if ext & 0x02:
            r.u8()
            r.bool32()
        if ext & 0x04:
            r.bool32()

    def read_tag(self, r):
        """Returns (name, type tree, size, flags, array index) or None at the terminator."""
        name = r.fname()
        if name == "None":
            return None
        if self.ue5 >= UE5_PROPERTY_TAG_COMPLETE_TYPE_NAME:
            type_name = self.read_type_name(r)
            size = r.i32()
            flags = r.u8()
            array_index = r.i32() if flags & 0x01 else 0
            if flags & 0x02:
                r.guid()
            if flags & 0x04:
                self.read_extensions(r)
            return name, type_name, size, flags, array_index
        # LoadPropertyTagNoFullType
        kind = r.fname()
        size = r.i32()
        array_index = r.i32()
        flags = 0
        params = []
        if kind == "StructProperty":
            params = [(r.fname(), [])]
            r.guid()
        elif kind == "BoolProperty":
            flags |= 0x10 if r.u8() else 0
        elif kind in ("ByteProperty", "EnumProperty"):
            enum = r.fname()
            params = [] if enum == "None" else [(enum, [])]
        elif kind in ("ArrayProperty", "OptionalProperty", "SetProperty"):
            params = [(r.fname(), [])]
        elif kind == "MapProperty":
            params = [(r.fname(), []), (r.fname(), [])]
        if r.u8():
            r.guid()
        if self.ue5 >= UE5_PROPERTY_TAG_EXTENSION:
            self.read_extensions(r)
        return name, (kind, params), size, flags, array_index

    def read_properties(self, r):
        props = {}
        while True:
            tag = self.read_tag(r)
            if tag is None:
                return props
            name, type_name, size, flags, array_index = tag
            if name in LEGACY_CONTAINER_STRUCTS and type_name[0] == "MapProperty":
                key, value = LEGACY_CONTAINER_STRUCTS[name]
                type_name = ("MapProperty", [("StructProperty", [(key, [])]),
                                             ("StructProperty", [(value, [])])])
            start = r.pos
            if type_name[0] == "BoolProperty":
                value = bool(flags & 0x10)
            else:
                sub = Reader(self.data, self.names, start, start + size, self.text_dev_notes)
                try:
                    value = self.read_value(sub, type_name, size, bool(flags & 0x08))
                    if sub.pos != start + size:
                        value = {"partial": value, "raw": self.data[start:start + size].hex()}
                except ReadError as error:
                    value = {"raw": self.data[start:start + size].hex(), "error": str(error)}
                r.pos = start + size
            key = name if array_index == 0 else f"{name}[{array_index}]"
            props[key] = value

    def read_value(self, r, type_name, size, native):
        kind, params = type_name
        if kind == "IntProperty":
            return r.i32()
        if kind == "Int64Property":
            return r.i64()
        if kind == "UInt32Property":
            return r.u32()
        if kind == "UInt64Property":
            return r.u64()
        if kind == "UInt16Property":
            return r.u16()
        if kind == "Int16Property":
            return r.i16()
        if kind == "Int8Property":
            return r.i8()
        if kind == "FloatProperty":
            return r.f32()
        if kind == "DoubleProperty":
            return r.f64()
        if kind == "NameProperty":
            return r.fname()
        if kind == "StrProperty":
            return r.fstring()
        if kind == "TextProperty":
            return r.ftext()
        if kind == "BoolProperty":
            return bool(r.u8())
        if kind in ("ByteProperty", "EnumProperty"):
            if size == 8 or (kind == "EnumProperty"):
                return r.fname()
            return r.u8()
        if kind in ("ObjectProperty", "ClassProperty", "WeakObjectProperty", "LazyObjectProperty",
                    "InterfaceProperty"):
            return {"ref": self.ref_path(r.i32())}
        if kind in ("SoftObjectProperty", "SoftClassProperty"):
            if self.soft_path_count > 0:
                return {"softIndex": r.i32()}
            return soft_object_path(r)
        if kind == "StructProperty":
            struct_name = params[0][0] if params else "?"
            return self.read_struct(r, struct_name, native)
        if kind in ("ArrayProperty", "SetProperty"):
            if kind == "SetProperty":
                removed = r.i32()
                for _ in range(removed):
                    self.read_element(r, params[0])
            count = r.i32()
            inner = params[0]
            if inner[0] == "ByteProperty" and not inner[1]:
                return {"bytes": r.take(count).hex()}
            if inner[0] == "StructProperty" and self.ue5 < UE5_PROPERTY_TAG_COMPLETE_TYPE_NAME \
                    and kind == "ArrayProperty":
                inner_tag = self.read_tag(r)
                inner = inner_tag[1]
            return [self.read_element(r, inner) for _ in range(count)]
        if kind == "MapProperty":
            removed = r.i32()
            for _ in range(removed):
                self.read_element(r, params[0])
            count = r.i32()
            return [[self.read_element(r, params[0]), self.read_element(r, params[1])]
                    for _ in range(count)]
        raise ReadError(f"unsupported property type {kind}")

    def read_element(self, r, type_name):
        kind = type_name[0]
        if kind == "StructProperty":
            return self.read_struct(r, type_name[1][0][0] if type_name[1] else "?", False)
        if kind in ("ByteProperty", "EnumProperty"):
            return r.fname() if type_name[1] else r.u8()
        return self.read_value(r, type_name, 0, False)

    def read_struct(self, r, struct_name, native):
        if struct_name in NATIVE_STRUCTS:
            return NATIVE_STRUCTS[struct_name](r)
        if struct_name in ("NiagaraVariableBase", "NiagaraVariable"):
            # FNiagaraVariableBase::Serialize: Name, type definition (tagged); FNiagaraVariable adds
            # VarData bytes.
            value = {"name": r.fname(), "type": self.read_properties(r)}
            if struct_name == "NiagaraVariable":
                value["data"] = r.take(r.i32()).hex()
            return value
        if native:
            raise ReadError(f"native struct {struct_name}")
        value = self.read_properties(r)
        value["_struct"] = struct_name
        return value

    # ---- exports ----

    def export_reader(self, export):
        return Reader(self.data, self.names, export["offset"], export["offset"] + export["size"],
                      self.text_dev_notes)

    def read_export(self, export):
        r = self.export_reader(export)
        result = {"name": export["name"], "class": self.class_name(export),
                  "outer": self.ref_path(export["outer"])}
        try:
            if self.ue5 >= UE5_PROPERTY_TAG_EXTENSION:
                # UStruct::SerializeVersionedTaggedProperties for a class: control extension byte.
                if r.u8() & 0x02:
                    r.u8()  # overridable operation
            result["props"] = self.read_properties(r)
        except ReadError as error:
            result["error"] = str(error)
            return result
        cls = result["class"] or ""
        if cls == "UserDefinedEnum":
            # UEnum::Serialize: TArray<TPair<FName, int64>> Names (after an empty UField part).
            try:
                start = r.pos
                r.i32()  # leading zero word (UField part)
                count = r.i32()
                if 0 <= count < 4096:
                    result["enumNames"] = [[r.fname(), r.i64()] for _ in range(count)]
                else:
                    r.pos = start
            except ReadError as error:
                result["enumError"] = str(error)
        if cls.startswith("NiagaraNode") and cls != "NiagaraNodeWithDynamicPins":
            try:
                if r.bool32():  # PossiblySerializeObjectGuid
                    r.guid()
                result["pins"] = self.read_pins(r)
            except ReadError as error:
                result["pinError"] = str(error)
        result["trailing"] = r.end - r.pos
        return result

    def read_pin_ref(self, r):
        if r.bool32():
            return None
        node = r.i32()
        guid = r.guid()
        return {"node": node, "pin": guid}

    def read_pin_type(self, r):
        category = r.fname()
        sub = r.fname()
        obj = r.i32()
        container = r.u8()
        value_type = None
        if container == 3:  # Map
            value_type = {"category": r.fname(), "sub": r.fname(), "object": self.ref_path(r.i32()),
                          "const": r.bool32(), "weak": r.bool32(), "wrapper": r.bool32()}
        r.bool32()  # reference
        r.bool32()  # weak
        r.i32()
        r.fname()
        r.guid()  # member reference
        r.bool32()  # const
        r.bool32()  # uobject wrapper
        if self.custom_versions.get(UE5_RELEASE_GUID, 0) >= 36:
            r.bool32()  # SerializeFloatPinDefaultValuesAsSinglePrecision
        return {"category": category, "sub": sub, "object": self.ref_path(obj),
                "container": container, "value": value_type}

    def read_pins(self, r):
        count = r.i32()
        pins = []
        for _ in range(count):
            head = self.read_pin_ref(r)
            if head is None:
                pins.append(None)
                continue
            owner = r.i32()
            pin_id = r.guid()
            name = r.fname()
            friendly = r.ftext()
            source_index = r.i32() if self.custom_versions.get(UE5_MAIN_GUID, 0) >= 50 else 0
            tooltip = r.fstring()
            direction = r.u8()
            pin_type = self.read_pin_type(r)
            default = r.fstring()
            auto_default = r.fstring()
            default_object = r.i32()
            default_text = r.ftext()
            links = [self.read_pin_ref(r) for _ in range(r.i32())]
            sub_pins = [self.read_pin_ref(r) for _ in range(r.i32())]
            parent = self.read_pin_ref(r)
            passthrough = self.read_pin_ref(r)
            persistent = r.guid()
            bits = r.u32()
            pins.append({"id": pin_id, "name": name, "friendly": friendly.get("text", ""),
                         "direction": "out" if direction == 1 else "in", "type": pin_type,
                         "default": default, "autoDefault": auto_default,
                         "defaultObject": self.ref_path(default_object),
                         "defaultText": default_text.get("text", ""), "links": links,
                         "hidden": bool(bits & 1), "owner": owner, "persistent": persistent, "bits": bits})
        return pins

    def read_all(self):
        return [self.read_export(export) for export in self.exports]


def resolve_links(package, exports):
    by_guid = {}
    for index, export in enumerate(exports):
        for pin in export.get("pins") or []:
            if pin:
                by_guid[(index + 1, pin["id"])] = f"{export['name']}.{pin['name']}"
    for export in exports:
        for pin in export.get("pins") or []:
            if pin:
                pin["links"] = [{"label": by_guid.get((link["node"], link["pin"]), "?"),
                                 "node": link["node"] - 1, "pin": link["pin"]} if link else None
                                for link in pin["links"]]


def read_exports(path, custom_versions=None):
    """Exports of a package as plain JSON values (the same values the --json file holds). custom_versions, when
    given, receives the package summary custom versions (GUID hex → version)."""
    package = Package(path)
    if custom_versions is not None:
        custom_versions.update(package.custom_versions)
    exports = package.read_all()
    resolve_links(package, exports)
    return json.loads(json.dumps(exports, ensure_ascii=False, default=str))


def main():
    package = Package(sys.argv[1])
    exports = package.read_all()
    resolve_links(package, exports)
    args = sys.argv[2:]
    if "--json" in args:
        out = Path(args[args.index("--json") + 1])
        out.write_text(json.dumps(exports, indent=1, ensure_ascii=False, default=str),
                       encoding="utf-8")
    errors = [e for e in exports if "error" in e or "pinError" in e]
    print(f"exports {len(exports)} errors {len(errors)}")
    for e in errors[:10]:
        print("  ", e["class"], e["name"], e.get("error") or e.get("pinError"))


if __name__ == "__main__":
    main()
