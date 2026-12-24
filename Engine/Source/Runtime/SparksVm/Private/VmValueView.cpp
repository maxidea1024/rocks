#include "VmFormat.h"

#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>
#include <Platform/Memory.h>
#include <SparksVm/Opcode.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>

// 값 표기와 펼치기다(SparksDebugger 4.5절). slot 배치 규칙은 SparksBytecode 2절과 같다.

namespace rocks::sparks {

namespace {

// 문자열 미리보기의 최대 byte 수와 struct 미리보기의 최대 멤버 수다.
constexpr usize VmPreviewTextBytes = 256;
constexpr uint32 VmPreviewMembers = 8;

enum class VmValueShape : uint8 {
    Unknown, // 표기를 읽지 못했다
    Scalar,  // display로 그대로 적는 slot 묶음
    Name,    // 이름 번호
    Asset,   // Soft의 두 slot
    Enum,    // TYPE 표의 enum(table) 또는 엔진 enum
    Reference,
    String,
    Text,
    TagSet,
    Array,
    Map,
    Set,
    Result,
    Struct // TYPE 표의 struct(table) 또는 엔진 struct
};

struct VmScalarName {
    StringView name;
    uint32 display;
    uint8 slots;
};

constexpr VmScalarName VmScalarNames[] = {
    {"bool", static_cast<uint32>(ScalarKind::Bool), 1},
    {"int8", static_cast<uint32>(ScalarKind::I8), 1},
    {"int16", static_cast<uint32>(ScalarKind::I16), 1},
    {"int32", static_cast<uint32>(ScalarKind::I32), 1},
    {"int", static_cast<uint32>(ScalarKind::I64), 1},
    {"uint8", static_cast<uint32>(ScalarKind::U8), 1},
    {"uint16", static_cast<uint32>(ScalarKind::U16), 1},
    {"uint32", static_cast<uint32>(ScalarKind::U32), 1},
    {"uint64", static_cast<uint32>(ScalarKind::U64), 1},
    {"float32", static_cast<uint32>(ScalarKind::F32), 1},
    {"float", static_cast<uint32>(ScalarKind::F64), 1},
    {"vec2", static_cast<uint32>(DisplayKind::Vec2), 2},
    {"vec3", static_cast<uint32>(DisplayKind::Vec3), 3},
    {"vec4", static_cast<uint32>(DisplayKind::Vec4), 4},
    {"quat", static_cast<uint32>(DisplayKind::Quat), 4},
    {"mat4", static_cast<uint32>(DisplayKind::Mat4), 16},
    {"Rotator", static_cast<uint32>(DisplayKind::Rotator), 3},
    {"Color", static_cast<uint32>(DisplayKind::Color), 4},
    {"Transform", static_cast<uint32>(DisplayKind::Transform), 10},
};

// `Error` case 이름이다(VmScriptError 순).
constexpr StringView VmErrorCases[] = {"NotFound",     "InvalidArgument",  "LoadFailed",
                                       "SpawnFailed",  "NotAuthority",     "AlreadyTraveling",
                                       "ModuleUnloading", "Unsupported",   "Busy",
                                       "Failed"};
static_assert(sizeof(VmErrorCases) / sizeof(VmErrorCases[0]) ==
              static_cast<usize>(VmScriptError::Failed) + 1);

// 표기 하나를 나눈 것이다: `Map<string, int>?`은 name "Map", arguments "string, int", optional.
struct VmTypeText {
    StringView name;
    StringView arguments;
    bool optional = false;
};

VmTypeText VmSplitType(StringView type) noexcept {
    VmTypeText text;
    usize bytes = type.ByteCount();
    if (bytes != 0 && type.Data()[bytes - 1] == '?') {
        text.optional = true;
        --bytes;
    }

    if (bytes != 0 && type.Data()[bytes - 1] == '>') {
        for (usize at = 0; at < bytes; ++at) {
            if (type.Data()[at] == '<') {
                text.name = type.SliceBytes(0, at);
                text.arguments = type.SliceBytes(at + 1, bytes - at - 2);
                return text;
            }
        }
    }

    text.name = type.SliceBytes(0, bytes);
    return text;
}

// 타입 인자 목록의 index번이다(없으면 빈 글자).
StringView VmTypeArgument(StringView arguments, uint32 index) noexcept {
    usize start = 0;
    uint32 depth = 0;
    for (usize at = 0; at <= arguments.ByteCount(); ++at) {
        const char c = at < arguments.ByteCount() ? arguments.Data()[at] : ',';
        depth += c == '<' ? 1u : 0u;
        depth -= c == '>' && depth != 0 ? 1u : 0u;
        if (c != ',' || (depth != 0 && at < arguments.ByteCount())) {
            continue;
        }

        while (start < at && arguments.Data()[start] == ' ') {
            ++start;
        }

        if (index == 0) {
            return arguments.SliceBytes(start, at - start);
        }

        --index;
        start = at + 1;
    }

    return StringView();
}

// 타입 표기 하나의 뜻이다.
struct VmResolvedType {
    VmValueShape shape = VmValueShape::Unknown;
    bool optional = false;
    BytecodeBank bank = BytecodeBank::Scalar;
    uint8 slots = 1; // nullable 표지를 포함한다
    uint32 display = 0;
    VmTypeText text;
    // TYPE 표의 타입과 그 표를 가진 모듈이다(엔진 타입이면 null). 표에는 모듈이 참조하는 다른 모듈의
    // 선언과 그 멤버의 타입까지 모두 있다.
    const BytecodeModule* owner = nullptr;
    const BytecodeType* table = nullptr;
};

const BytecodeType* VmFindTable(const BytecodeModule& module, StringView name) noexcept {
    for (const BytecodeType& type : module.types) {
        if (module.String(type.name) == name) {
            return &type;
        }
    }

    return nullptr;
}

VmResolvedType VmResolveType(const BytecodeModule& module, StringView type,
                             BytecodeBank bank) noexcept {
    VmResolvedType resolved;
    resolved.text = VmSplitType(type);
    resolved.optional = resolved.text.optional;
    resolved.bank = bank;
    const StringView name = resolved.text.name;
    const uint8 flag = resolved.optional ? 1 : 0;
    if (bank == BytecodeBank::Ref) {
        resolved.shape = VmValueShape::Reference;
        return resolved;
    }

    if (bank == BytecodeBank::Buf) {
        resolved.shape = name == "string"   ? VmValueShape::String
                         : name == "Text"   ? VmValueShape::Text
                         : name == "TagSet" ? VmValueShape::TagSet
                         : name == "Array"  ? VmValueShape::Array
                         : name == "Map"    ? VmValueShape::Map
                         : name == "Set"    ? VmValueShape::Set
                         : name == "Result" ? VmValueShape::Result
                                            : VmValueShape::Struct;
        if (resolved.shape != VmValueShape::Struct) {
            return resolved;
        }
    } else {
        for (const VmScalarName& scalar : VmScalarNames) {
            if (scalar.name == name) {
                resolved.shape = VmValueShape::Scalar;
                resolved.display = scalar.display;
                resolved.slots = static_cast<uint8>(scalar.slots + flag);
                return resolved;
            }
        }

        if (name == "Tag" || name == "Name" || name == "Class" || name == "Row") {
            resolved.shape = VmValueShape::Name;
            resolved.slots = static_cast<uint8>(1 + flag);
            return resolved;
        }

        if (name == "Soft") {
            resolved.shape = VmValueShape::Asset;
            resolved.slots = static_cast<uint8>(2 + flag);
            return resolved;
        }

        if (name == "Result") {
            resolved.shape = VmValueShape::Result;
            resolved.slots = 0; // 값의 slot 수에 달렸다
            return resolved;
        }

        resolved.shape = VmValueShape::Enum;
        resolved.slots = static_cast<uint8>(1 + flag);
    }

    resolved.owner = &module;
    resolved.table = VmFindTable(module, name);
    const BytecodeTypeKind expected = resolved.shape == VmValueShape::Struct
                                          ? BytecodeTypeKind::Struct
                                          : BytecodeTypeKind::Enum;
    if (resolved.table == nullptr || resolved.table->kind != expected) {
        resolved.owner = nullptr;
        resolved.table = nullptr;
    }

    return resolved;
}

bool VmIsNull(const VmValueView& value, const VmResolvedType& type) noexcept {
    // Buf bank의 빈 string·컨테이너·Text는 null 버퍼이기도 하다. nullable 타입일 때만 null이다.
    return value.bank == BytecodeBank::Ref ? value.slots[0] == 0
                                           : type.optional && value.slots[0] == 0;
}

// slots에서 value를 만든다. Buf slot은 버퍼 주소 비트다.
VmValueView VmMakeValue(const BytecodeModule& module, StringView type, BytecodeBank bank,
                        const uint64* slots, uint32 count) noexcept {
    VmValueView value;
    value.module = &module;
    value.type = type;
    value.bank = bank;
    value.count = static_cast<uint8>(count < VmMaxValueSlots ? count : VmMaxValueSlots);
    for (uint32 index = 0; index < value.count; ++index) {
        value.slots[index] = slots[index];
    }

    return value;
}

const uint64* VmContent(const VmBuffer& buffer) noexcept {
    return reinterpret_cast<const uint64*>(buffer.Bytes());
}

// 모듈 경로 접두를 뺀 타입 이름이다(`Game/A.spark:Hit` → `Hit`).
StringView VmShortName(StringView name) noexcept {
    for (usize at = name.ByteCount(); at-- != 0;) {
        if (name.Data()[at] == ':') {
            return name.SliceBytes(at + 1, name.ByteCount() - at - 1);
        }
    }

    return name;
}

// struct 버퍼가 TYPE 표의 배치와 맞는지다(reload 뒤 옛 값·손상을 범위 밖으로 읽지 않는다).
bool VmFitsTable(const VmBuffer& buffer, const BytecodeType& table) noexcept {
    return buffer.kind == VmBufferKind::Struct &&
           buffer.indexCapacity == table.slots[static_cast<uint32>(BytecodeBank::Scalar)] &&
           buffer.capacity == table.slots[static_cast<uint32>(BytecodeBank::Buf)] &&
           buffer.count == buffer.indexCapacity + buffer.capacity +
                               table.slots[static_cast<uint32>(BytecodeBank::Ref)];
}

// struct 멤버 하나다. 배치가 어긋나면 count가 0이다.
VmValueView VmMemberValue(const VmResolvedType& type, const VmBuffer& buffer,
                          const BytecodeTypeField& field) noexcept {
    const bool fits = uint64(field.offset) + field.slots <= buffer.count;
    return VmMakeValue(*type.owner, type.owner->String(field.type),
                       static_cast<BytecodeBank>(field.bank), VmContent(buffer) + field.offset,
                       fits ? field.slots : 0);
}

void VmAppendRaw(const VmValueView& value, StringBuilderBase& out) noexcept {
    out.Append("<").Append(value.type);
    for (uint32 index = 0; index < value.count && value.bank != BytecodeBank::Buf; ++index) {
        out.AppendFormat(" {:#x}", value.slots[index]);
    }

    out.Append(">");
}

// 성공한 Result가 담은 값이다(담은 값이 없으면 count가 0).
VmValueView VmResultValue(const VmValueView& value, const VmResolvedType& type) noexcept {
    const StringView inner = VmTypeArgument(type.text.arguments, 0);
    if (value.bank == BytecodeBank::Scalar) {
        return VmMakeValue(*value.module, inner, BytecodeBank::Scalar, value.slots + 1,
                           value.count - 1u);
    }

    const VmBuffer& buffer = *value.Buffer();
    return VmMakeValue(*value.module, inner, static_cast<BytecodeBank>(buffer.valueBank),
                       VmContent(buffer) + 1, buffer.count - 1);
}

// Result의 실패 코드다(0은 성공). 읽을 수 없으면 false다.
bool VmResultCode(const VmValueView& value, uint64& code) noexcept {
    if (value.bank == BytecodeBank::Scalar) {
        code = value.slots[0];
        return value.count != 0;
    }

    const VmBuffer* buffer = value.Buffer();
    if (buffer == nullptr || buffer->kind != VmBufferKind::Result || buffer->count == 0) {
        return false;
    }

    code = VmContent(*buffer)[0];
    return true;
}

void VmAppendInto(const VmValueView& value, VmValueHost& host, StringBuilderBase& out,
                  bool nested) noexcept;

void VmAppendBuffer(const VmValueView& value, const VmResolvedType& type, VmValueHost& host,
                    StringBuilderBase& out, bool nested) noexcept {
    const VmBuffer* buffer = value.Buffer();
    switch (type.shape) {
    case VmValueShape::String:
        VmAppendQuoted(VmStringOf(buffer), out);
        return;
    case VmValueShape::Text: {
        StringBuilder<256> text(out.GetAllocator());
        if (VmTextValue(buffer) == 0) {
            out.Append("\"\"");
        } else if (host.AppendText(VmTextValue(buffer), text)) {
            VmAppendQuoted(text.View(), out);
        } else {
            VmAppendRaw(value, out);
        }

        return;
    }
    case VmValueShape::TagSet: {
        const Span<const uint64> tags = VmTagSetTags(buffer);
        out.Append("{");
        for (usize index = 0; index < tags.Size(); ++index) {
            if (index == VmPreviewMembers) {
                out.Append(", …");
                break;
            }

            out.Append(index == 0 ? "" : ", ");
            if (!host.AppendName("Tag", tags[index], out)) {
                out.AppendFormat("#{}", tags[index]);
            }
        }

        out.Append("}");
        return;
    }
    case VmValueShape::Array:
    case VmValueShape::Map:
    case VmValueShape::Set: {
        const uint32 count = buffer == nullptr ? 0 : buffer->count;
        out.AppendFormat(count == 1 ? "{} item" : "{} items", count);
        return;
    }
    case VmValueShape::Struct: {
        out.Append(VmShortName(type.text.name));
        if (type.table == nullptr || buffer == nullptr || !VmFitsTable(*buffer, *type.table) ||
            nested) {
            out.Append(" {…}");
            return;
        }

        out.Append(" {");
        for (uint32 index = 0; index < type.table->fieldCount; ++index) {
            if (index == VmPreviewMembers) {
                out.Append(", …");
                break;
            }

            const BytecodeTypeField& field = type.owner->typeFields[type.table->firstField + index];
            out.Append(index == 0 ? "" : ", ").Append(type.owner->String(field.name)).Append(": ");
            VmAppendInto(VmMemberValue(type, *buffer, field), host, out, true);
        }

        out.Append("}");
        return;
    }
    default:
        VmAppendRaw(value, out);
        return;
    }
}

void VmAppendInto(const VmValueView& value, VmValueHost& host, StringBuilderBase& out,
                  bool nested) noexcept {
    if (value.module == nullptr || value.count == 0) {
        out.Append("<not available>");
        return;
    }

    const VmResolvedType type = VmResolveType(*value.module, value.type, value.bank);
    if (VmIsNull(value, type)) {
        out.Append("null");
        return;
    }

    if (type.shape == VmValueShape::Result) {
        uint64 code = 0;
        if (!VmResultCode(value, code)) {
            VmAppendRaw(value, out);
        } else if (code != 0) {
            out.Append("Error.");
            if (code <= sizeof(VmErrorCases) / sizeof(VmErrorCases[0])) {
                out.Append(VmErrorCases[code - 1]);
            } else {
                out.AppendFormat("{}", code - 1);
            }
        } else {
            const VmValueView inner = VmResultValue(value, type);
            out.Append("Ok(");
            if (inner.count != 0) {
                VmAppendInto(inner, host, out, true);
            }

            out.Append(")");
        }

        return;
    }

    if (value.bank == BytecodeBank::Buf) {
        VmAppendBuffer(value, type, host, out, nested);
        return;
    }

    if (value.bank == BytecodeBank::Ref) {
        if (!host.AppendReference(value.type, value.slots[0], out)) {
            VmAppendRaw(value, out);
        }

        return;
    }

    if (value.count != type.slots) {
        VmAppendRaw(value, out);
        return;
    }

    const uint32 flag = type.optional ? 1 : 0;
    const uint64* slots = value.slots + flag;
    switch (type.shape) {
    case VmValueShape::Scalar:
        if (detail::VmFormatScalars(out, type.display, slots, value.count - flag) !=
            VmFaultKind::None) {
            VmAppendRaw(value, out);
        }

        return;
    case VmValueShape::Name:
        if (!host.AppendName(value.type, slots[0], out)) {
            VmAppendRaw(value, out);
        }

        return;
    case VmValueShape::Asset:
        if (!host.AppendAsset(slots[0], slots[1], out)) {
            VmAppendRaw(value, out);
        }

        return;
    default:
        break;
    }

    if (type.table != nullptr && slots[0] < type.table->fieldCount) {
        out.Append(type.owner->String(
            type.owner->typeFields[type.table->firstField + static_cast<uint32>(slots[0])].name));
    } else if (type.table != nullptr || !host.AppendEnumCase(type.text.name, slots[0], out)) {
        VmAppendRaw(value, out);
    }
}

Result<void> VmAddChild(Array<VmValueChild>& out, StringView name,
                        const VmValueView& value) noexcept {
    VmValueChild child(out.GetAllocator());
    if (auto assigned = child.name.TryAssign(name); !assigned) {
        return assigned;
    }

    child.value = value;
    return out.TryPushBack(rocks::Move(child));
}

} // namespace

void VmAppendQuoted(StringView text, StringBuilderBase& out) noexcept {
    const StringView shown = text.LeftBytesAtCodePoint(VmPreviewTextBytes);
    out.Append("\"");
    usize plain = 0;
    for (usize at = 0; at < shown.ByteCount(); ++at) {
        const char c = shown.Data()[at];
        const char* escaped = c == '"'    ? "\\\""
                              : c == '\\' ? "\\\\"
                              : c == '\n' ? "\\n"
                              : c == '\r' ? "\\r"
                              : c == '\t' ? "\\t"
                                          : nullptr;
        const bool control = static_cast<unsigned char>(c) < 0x20 || c == 0x7F;
        if (escaped == nullptr && !control) {
            continue;
        }

        out.Append(shown.SliceBytes(plain, at - plain));
        if (escaped != nullptr) {
            out.Append(escaped);
        } else {
            out.AppendFormat("\\u{{{:x}}}", static_cast<uint32>(static_cast<unsigned char>(c)));
        }

        plain = at + 1;
    }

    out.Append(shown.SliceBytes(plain, shown.ByteCount() - plain));
    out.Append(shown.ByteCount() == text.ByteCount() ? "\"" : "…\"");
}

bool VmViewLocal(const BytecodeModule& module, const VmDebugLocal& local,
                 VmValueView& value) noexcept {
    const usize count =
        local.bank == BytecodeBank::Buf ? local.buffers.Size() : local.values.Size();
    if (!local.available || count == 0 || count > VmMaxValueSlots) {
        return false;
    }

    value = VmValueView();
    value.module = &module;
    value.type = local.type;
    value.bank = local.bank;
    value.count = static_cast<uint8>(count);
    for (usize index = 0; index < count; ++index) {
        value.slots[index] = local.bank == BytecodeBank::Buf
                                 ? static_cast<uint64>(reinterpret_cast<usize>(local.buffers[index]))
                                 : local.values[index];
    }

    return true;
}

Result<void> VmAppendValue(const VmValueView& value, VmValueHost& host,
                           StringBuilderBase& out) noexcept {
    VmAppendInto(value, host, out, false);
    return out.Status();
}

bool VmIsEngineValue(const VmValueView& value) noexcept {
    if (value.count == 0 || value.bank == BytecodeBank::Scalar || value.slots[0] == 0) {
        return false;
    }

    if (value.bank == BytecodeBank::Ref) {
        return true;
    }

    if (value.module == nullptr || value.Buffer()->kind != VmBufferKind::Struct) {
        return false;
    }

    return VmResolveType(*value.module, value.type, value.bank).table == nullptr;
}

uint32 VmValueChildCount(const VmValueView& value) noexcept {
    if (value.module == nullptr || value.count == 0) {
        return 0;
    }

    const VmResolvedType type = VmResolveType(*value.module, value.type, value.bank);
    if (VmIsNull(value, type)) {
        return 0;
    }

    switch (type.shape) {
    case VmValueShape::Array:
    case VmValueShape::Map:
    case VmValueShape::Set:
    case VmValueShape::TagSet:
        return value.Buffer() == nullptr ? 0 : value.Buffer()->count;
    case VmValueShape::Result: {
        uint64 code = 0;
        return VmResultCode(value, code) && code == 0 && VmResultValue(value, type).count != 0 ? 1
                                                                                               : 0;
    }
    case VmValueShape::Struct:
        return type.table != nullptr && value.Buffer() != nullptr &&
                       VmFitsTable(*value.Buffer(), *type.table)
                   ? type.table->fieldCount
                   : 0;
    default:
        return 0;
    }
}

Result<void> VmValueChildren(const VmValueView& value, VmValueHost& host, uint32 first,
                             uint32 count, Array<VmValueChild>& out) noexcept {
    out.Clear();
    const uint32 total = VmValueChildCount(value);
    if (first >= total) {
        return Result<void>::Success();
    }

    count = count < total - first ? count : total - first;
    const VmResolvedType type = VmResolveType(*value.module, value.type, value.bank);
    if (type.shape == VmValueShape::Result) {
        return VmAddChild(out, "Value", VmResultValue(value, type));
    }

    const VmBuffer& buffer = *value.Buffer();
    for (uint32 index = first; index < first + count; ++index) {
        StringBuilder<128> name(out.GetAllocator());
        VmValueView child;
        if (type.shape == VmValueShape::Struct) {
            const BytecodeTypeField& field = type.owner->typeFields[type.table->firstField + index];
            name.Append(type.owner->String(field.name));
            child = VmMemberValue(type, buffer, field);
        } else if (type.shape == VmValueShape::TagSet) {
            name.AppendFormat("[{}]", index);
            child = VmMakeValue(*value.module, "Tag", BytecodeBank::Scalar,
                                VmContent(buffer) + index, 1);
        } else {
            const uint64* element = VmContainerElement(&buffer, index);
            const bool map = type.shape == VmValueShape::Map;
            const VmValueView key = VmMakeValue(
                *value.module, VmTypeArgument(type.text.arguments, 0),
                static_cast<BytecodeBank>(buffer.keyBank), element, map ? buffer.keySlots : 0);
            name.Append("[");
            if (map) {
                VmAppendInto(key, host, name, true);
            } else {
                name.AppendFormat("{}", index);
            }

            name.Append("]");
            // Set의 원소는 key 자리에 있다.
            const bool set = type.shape == VmValueShape::Set;
            child = VmMakeValue(*value.module, VmTypeArgument(type.text.arguments, map ? 1 : 0),
                                static_cast<BytecodeBank>(set ? buffer.keyBank : buffer.valueBank),
                                set ? element : element + buffer.keySlots,
                                set ? buffer.keySlots : buffer.valueSlots);
        }

        if (name.HasFailed()) {
            return Result<void>::Failure(name.Status().Error());
        }

        if (auto added = VmAddChild(out, name.View(), child); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> VmInstanceFields(const VmSession& session, uint64 handle,
                              Array<VmValueChild>& out) noexcept {
    out.Clear();
    const uint32 instance = session.Find(handle);
    const VmSession::FieldView storage = session.Fields(instance);
    Array<const VmLinkedModule*> modules(out.GetAllocator());
    Array<uint32> classes(out.GetAllocator());
    uint32 depth = 0;
    // 사슬이 자리보다 길 수 있으면 늘려 다시 읽는다.
    do {
        const usize room = modules.Size() + 16;
        if (auto grown = modules.TryResize(room); !grown) {
            return grown;
        }

        if (auto grown = classes.TryResize(room); !grown) {
            return grown;
        }

        depth = session.ClassChain(
            instance, Span<const VmLinkedModule*>(modules.Data(), modules.Size()),
            Span<uint32>(classes.Data(), classes.Size()));
    } while (depth == modules.Size());

    for (uint32 level = depth; level-- != 0;) {
        const BytecodeModule& module = modules[level]->Module();
        const BytecodeClass& declared = module.classes[classes[level]];
        for (uint32 index = 0; index < declared.fieldCount; ++index) {
            const uint32 number = declared.firstField + index;
            const BytecodeTypeField& field = module.classFields[number];
            VmFieldLocation at;
            if (!session.FieldLocation(*modules[level], classes[level], number, at)) {
                continue;
            }

            uint64 slots[VmMaxValueSlots] = {};
            uint32 count = at.slots < VmMaxValueSlots ? at.slots : VmMaxValueSlots;
            const auto bank = static_cast<BytecodeBank>(at.bank);
            const usize held = bank == BytecodeBank::Scalar ? storage.scalars.Size()
                               : bank == BytecodeBank::Ref  ? storage.refs.Size()
                                                            : storage.buffers.Size();
            // reload를 마치지 않은 instance면 자리가 어긋날 수 있다.
            count = uint64(at.at) + count <= held ? count : 0;
            for (uint32 slot = 0; slot < count; ++slot) {
                slots[slot] = bank == BytecodeBank::Scalar ? storage.scalars[at.at + slot]
                              : bank == BytecodeBank::Ref
                                  ? storage.refs[at.at + slot]
                                  : static_cast<uint64>(
                                        reinterpret_cast<usize>(storage.buffers[at.at + slot]));
            }

            if (auto added = VmAddChild(out, module.String(field.name),
                                        VmMakeValue(module, module.String(field.type), bank, slots,
                                                    count));
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VmParseValue(StringView text, VmValueHost& host, VmValueView& value) noexcept {
    if (value.module == nullptr || value.bank != BytecodeBank::Scalar || value.count == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const VmResolvedType type = VmResolveType(*value.module, value.type, value.bank);
    const uint32 flag = type.optional ? 1 : 0;
    const bool single = type.slots == flag + 1 && value.count == type.slots;
    if (!single || (type.shape != VmValueShape::Scalar && type.shape != VmValueShape::Enum)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (type.optional && text == "null") {
        value.slots[0] = 0;
        value.slots[1] = 0; // 없는 값의 자리는 0이다(비트 비교가 같아야 한다)
        return Result<void>::Success();
    }

    uint64 parsed = 0;
    bool valid = false;
    if (type.shape == VmValueShape::Enum) {
        const StringView name = VmShortName(text);
        for (uint32 index = 0; type.table != nullptr && index < type.table->fieldCount; ++index) {
            if (type.owner->String(type.owner->typeFields[type.table->firstField + index].name) ==
                name) {
                parsed = index;
                valid = true;
            }
        }

        valid = valid || (type.table == nullptr && host.FindEnumCase(type.text.name, name, parsed));
    } else {
        const auto kind = static_cast<ScalarKind>(type.display);
        switch (kind) {
        case ScalarKind::Bool:
            valid = text == "true" || text == "false";
            parsed = text == "true" ? 1 : 0;
            break;
        case ScalarKind::I8:
        case ScalarKind::I16:
        case ScalarKind::I32:
        case ScalarKind::I64: {
            const auto number = TryParseInt64(text);
            const uint32 bits = kind == ScalarKind::I8    ? 8
                                : kind == ScalarKind::I16 ? 16
                                : kind == ScalarKind::I32 ? 32
                                                          : 64;
            const int64 top = NumericLimits<int64>::Max() >> (64 - bits);
            valid = number && number.Value() <= top && number.Value() >= -top - 1;
            parsed = number ? static_cast<uint64>(number.Value()) : 0;
            break;
        }
        case ScalarKind::U8:
        case ScalarKind::U16:
        case ScalarKind::U32:
        case ScalarKind::U64: {
            const auto number = TryParseUInt64(text);
            const uint32 bits = kind == ScalarKind::U8    ? 8
                                : kind == ScalarKind::U16 ? 16
                                : kind == ScalarKind::U32 ? 32
                                                          : 64;
            valid = number && number.Value() <= NumericLimits<uint64>::Max() >> (64 - bits);
            parsed = number ? number.Value() : 0;
            break;
        }
        case ScalarKind::F32: {
            // float32 값도 레지스터에는 double로 있다.
            const auto number = TryParseFloat(text);
            valid = static_cast<bool>(number);
            parsed = number ? platform::BitCast<uint64>(static_cast<double>(number.Value())) : 0;
            break;
        }
        case ScalarKind::F64: {
            const auto number = TryParseDouble(text);
            valid = static_cast<bool>(number);
            parsed = number ? platform::BitCast<uint64>(number.Value()) : 0;
            break;
        }
        default:
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (type.optional) {
        value.slots[0] = 1;
    }

    value.slots[flag] = parsed;
    return Result<void>::Success();
}

Result<void> VmParseText(StringView text, StringBuilderBase& out) noexcept {
    const auto invalid = [] { return Result<void>::Failure(ErrorCode::InvalidArgument); };
    if (!text.IsValidUtf8()) {
        return invalid();
    }

    if (text.IsEmpty() || text.Data()[0] != '"') {
        return out.Append(text).Status();
    }

    const usize end = text.ByteCount() - 1;
    if (end == 0 || text.Data()[end] != '"') {
        return invalid();
    }

    usize plain = 1; // 아직 붙이지 않은 그대로의 구간의 시작
    for (usize at = 1; at < end; ++at) {
        const char c = text.Data()[at];
        if (c == '"') {
            return invalid();
        }

        if (c != '\\') {
            continue;
        }

        out.Append(text.SliceBytes(plain, at - plain));
        if (++at == end) {
            return invalid();
        }

        const char escape = text.Data()[at];
        switch (escape) {
        case 'n':
            out.Append("\n");
            break;
        case 'r':
            out.Append("\r");
            break;
        case 't':
            out.Append("\t");
            break;
        case '"':
        case '\\':
            out.Append(text.SliceBytes(at, 1));
            break;
        case 'u': {
            const usize first = at + 2;
            usize last = first;
            while (last < end && text.Data()[last] != '}') {
                ++last;
            }

            if (at + 1 >= end || text.Data()[at + 1] != '{' || last == end || last == first ||
                last - first > 6) {
                return invalid();
            }

            const auto code = TryParseUInt32(text.SliceBytes(first, last - first), 16);
            if (!code || !out.TryAppendCodePoint(code.Value())) {
                return invalid();
            }

            at = last;
            break;
        }
        default:
            return invalid();
        }

        plain = at + 1;
    }

    return out.Append(text.SliceBytes(plain, end - plain)).Status();
}

} // namespace rocks::sparks
