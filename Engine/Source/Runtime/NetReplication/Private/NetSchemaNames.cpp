#include "NetExactReals.h"
#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetStateTextParts.h"
#include "NetValueOps.h"

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchemaNames.h>

// 이름 표의 형식이다. 수는 little-endian이다.
//
//   names := u32(타입 수) type*
//   type  := text u32(필드 수) field* u32(RPC 수) text*
//   field := text u8(NetValueForm) u8(값 푸는 법이 있음) [value]
//   value := u8(NetMathType) u8(ValueKind)
//            [range | choices | encoding(조종하는 연결) encoding(나머지)]
//   range := u64(최솟값) u64(폭)
//   choices := u32(값의 수) i64(값)*. 작은 것부터다. 수가 0이면 flag 묶음이고 range가 뒤따른다.
//   text  := u32(byte 수) byte*
namespace rocks::net {
namespace {

using scalar_cell::IntegerBytes;

constexpr uint32 MaxShownBits = NetMaxFieldBits;

bool IsReal(NetValueForm form) noexcept {
    return form == NetValueForm::Real || form == NetValueForm::Vector ||
           form == NetValueForm::Rotation || form == NetValueForm::Angles;
}

bool IsRanged(NetValueForm form) noexcept {
    return form == NetValueForm::RangedInteger || form == NetValueForm::Enumeration;
}

bool IsReadableForm(NetValueForm form) noexcept {
    return form == NetValueForm::Bool || form == NetValueForm::Integer || IsRanged(form) ||
           IsReal(form) || form == NetValueForm::Guid;
}

void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

StringView ReadText(ByteReader& reader) noexcept {
    const Span<const uint8> bytes = reader.Take(reader.ReadU32LE());
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!text.IsValidUtf8()) {
        reader.MarkFailed();
        return {};
    }

    return text;
}

void WriteEncoding(ByteWriter& writer, const NetEncoding& encoding) noexcept {
    writer.WriteU8(static_cast<uint8>(encoding.kind));
    switch (encoding.kind) {
    case NetEncodingKind::Fixed:
        writer.WriteF64LE(encoding.range.minimum);
        writer.WriteF64LE(encoding.range.maximum);
        writer.WriteF64LE(encoding.range.precision);
        return;
    case NetEncodingKind::Step:
        writer.WriteF64LE(encoding.precision);
        return;
    case NetEncodingKind::Direction:
    case NetEncodingKind::Smallest:
        writer.WriteU8(static_cast<uint8>(encoding.bits));
        return;
    default:
        return;
    }
}

NetEncoding ReadEncoding(ByteReader& reader) noexcept {
    NetEncoding encoding;
    const uint8 kind = reader.ReadU8();
    if (kind > static_cast<uint8>(NetEncodingKind::Scale)) {
        reader.MarkFailed();
        return encoding;
    }

    encoding.kind = static_cast<NetEncodingKind>(kind);
    switch (encoding.kind) {
    case NetEncodingKind::Fixed:
        encoding.range.minimum = reader.ReadF64LE();
        encoding.range.maximum = reader.ReadF64LE();
        encoding.range.precision = reader.ReadF64LE();
        break;
    case NetEncodingKind::Step:
        encoding.precision = reader.ReadF64LE();
        break;
    case NetEncodingKind::Direction:
    case NetEncodingKind::Smallest:
        encoding.bits = reader.ReadU8();
        break;
    default:
        break;
    }

    return encoding;
}

// 읽기 함수가 전제하는 것이다. 만드는 쪽은 NetSchemaBuilder가 지키지만 파일은 믿을 수 없다.
bool IsSound(const NetEncoding& encoding, NetValueForm form) noexcept {
    const bool hasBits =
        encoding.bits >= NetMinComponentBits && encoding.bits <= NetMaxComponentBits;
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        return true;
    case NetEncodingKind::Fixed:
        return form == NetValueForm::Real && encoding.range.IsValid();
    case NetEncodingKind::Step:
        return (form == NetValueForm::Real || form == NetValueForm::Vector) &&
               math::IsFinite(encoding.precision) && encoding.precision > 0.0;
    case NetEncodingKind::Direction:
        return form == NetValueForm::Vector && hasBits;
    case NetEncodingKind::Smallest:
        return form == NetValueForm::Rotation && hasBits;
    case NetEncodingKind::Short:
        return form == NetValueForm::Angles;
    case NetEncodingKind::Scale:
        return form == NetValueForm::Vector;
    }

    return false;
}

bool IsSoundReal(const NetValueNode& node) noexcept {
    switch (node.form) {
    case NetValueForm::Real:
        return node.math == NetMathType::None &&
               (node.kind == ValueKind::Float32 || node.kind == ValueKind::Float64);
    case NetValueForm::Vector:
        return node.math == NetMathType::Vec3 || node.math == NetMathType::Vec3d;
    case NetValueForm::Rotation:
        return node.math == NetMathType::Quat || node.math == NetMathType::Quatd;
    case NetValueForm::Angles:
        return node.math == NetMathType::Rotator || node.math == NetMathType::Rotatord;
    default:
        return false;
    }
}

void WriteField(ByteWriter& writer, const NetSchema& schema, usize field) noexcept {
    const NetValueNode& node = schema.FieldNode(field);
    WriteText(writer, schema.Fields()[field].name);
    writer.WriteU8(static_cast<uint8>(node.form));
    const bool isReadable = IsReadableForm(node.form);
    writer.WriteU8(isReadable ? 1 : 0);
    if (!isReadable) {
        return;
    }

    writer.WriteU8(static_cast<uint8>(node.math));
    // 열거형은 숫자로 보인다. 숫자의 부호는 바탕 타입이 정한다.
    const bool isEnumeration = node.form == NetValueForm::Enumeration;
    writer.WriteU8(static_cast<uint8>(isEnumeration ? node.enumeration->underlying : node.kind));
    if (isEnumeration) {
        writer.WriteU32LE(static_cast<uint32>(node.choices.Size()));
        for (const int64 value : node.choices) {
            writer.WriteU64LE(static_cast<uint64>(value));
        }
    }

    if (IsRanged(node.form) && node.choices.IsEmpty()) {
        writer.WriteU64LE(node.minimum);
        writer.WriteU64LE(node.span);
    } else if (IsReal(node.form)) {
        WriteEncoding(writer, node.stored);
        WriteEncoding(writer, node.observed);
    }
}

// 마디 하나는 한 가지로만 쓴다. 그래서 상태에 담는 방식과 wire가 같다.
NetValueNode NodeWith(NetValueNode node, const NetEncoding& encoding) noexcept {
    node.stored = encoding;
    node.observed = encoding;
    node.stateSize = real_cell::StateBytes(node, encoding);
    return node;
}

bool IsKnownKind(ValueKind kind) noexcept {
    return IntegerBytes(kind) != 0;
}

// 열거형의 값 표다. 작은 것부터이고 겹치지 않아야 한다. 수를 믿고 자리를 잡지 않는다.
Result<void> ReadChoices(ByteReader& reader, uint32 count, NetValueNode& node,
                         NetNamedType& type) noexcept {
    Array<int64> values(NetAllocator());
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        const auto value = static_cast<int64>(reader.ReadU64LE());
        if (!values.IsEmpty() && value <= values.Last()) {
            reader.MarkFailed();
        }

        if (auto added = values.TryPushBack(value); !added) {
            return added;
        }
    }

    // 옮겨도 값이 있는 블록은 그대로다.
    node.choices = values.View();
    node.span = count - 1;
    node.stateSize = scalar_cell::BytesForRange(node.span);
    return type.choices.TryPushBack(Move(values));
}

Result<void> ReadValue(ByteReader& reader, NetNamedField& field, NetNamedType& type) noexcept {
    NetValueNode node;
    node.form = field.form;
    const uint8 math = reader.ReadU8();
    const uint8 kind = reader.ReadU8();
    // 모르는 값이면 아래에서 풀 수 없는 것이 된다.
    node.math = static_cast<NetMathType>(math);
    node.kind = static_cast<ValueKind>(kind);
    const uint32 choiceCount = field.form == NetValueForm::Enumeration ? reader.ReadU32LE() : 0;
    if (choiceCount != 0) {
        if (auto read = ReadChoices(reader, choiceCount, node, type); !read) {
            return read;
        }

        field.isReadable = IsKnownKind(node.kind);
    } else if (IsRanged(field.form)) {
        node.form = NetValueForm::RangedInteger;
        node.minimum = reader.ReadU64LE();
        node.span = reader.ReadU64LE();
        node.stateSize = scalar_cell::BytesForRange(node.span);
        field.isReadable = IsKnownKind(node.kind);
    } else if (IsReal(field.form)) {
        const NetEncoding stored = ReadEncoding(reader);
        const NetEncoding observed = ReadEncoding(reader);
        field.isReadable =
            IsSoundReal(node) && IsSound(stored, node.form) && IsSound(observed, node.form);
        if (field.isReadable) {
            field.controller = NodeWith(node, stored);
            field.observer = NodeWith(node, observed);
        }

        return Result<void>::Success();
    } else if (field.form == NetValueForm::Integer) {
        node.stateSize = IntegerBytes(node.kind);
        field.isReadable = IsKnownKind(node.kind);
    } else {
        field.isReadable = true;
    }

    field.controller = node;
    field.observer = node;
    return Result<void>::Success();
}

Result<void> ReadField(ByteReader& reader, NetNamedType& type) noexcept {
    NetNamedField field;
    field.name = ReadText(reader);
    const uint8 form = reader.ReadU8();
    const uint8 hasValue = reader.ReadU8();
    if (form > static_cast<uint8>(NetValueForm::KeyedSet) || hasValue > 1) {
        reader.MarkFailed();
        return Result<void>::Success();
    }

    field.form = static_cast<NetValueForm>(form);
    if (hasValue == 1 && !IsReadableForm(field.form)) {
        reader.MarkFailed();
    } else if (hasValue == 1) {
        if (auto read = ReadValue(reader, field, type); !read) {
            return read;
        }
    }

    return type.fields.TryPushBack(field);
}

Result<void> ReadTypes(ByteReader& reader, Array<NetNamedType>& types) noexcept {
    const uint32 typeCount = reader.ReadU32LE();
    // 수를 믿고 자리를 잡지 않는다. 짧은 파일이 큰 수를 적어도 그 전에 읽기가 끝난다.
    for (uint32 type = 0; type < typeCount && !reader.Failed(); ++type) {
        if (auto added = types.TryPushBack(NetNamedType(NetAllocator())); !added) {
            return added;
        }

        NetNamedType& named = types.Last();
        named.name = ReadText(reader);
        const uint32 fieldCount = reader.ReadU32LE();
        if (fieldCount > NetMaxSchemaFields) {
            reader.MarkFailed();
        }

        for (uint32 field = 0; field < fieldCount && !reader.Failed(); ++field) {
            if (auto added = ReadField(reader, named); !added) {
                return added;
            }
        }

        const uint32 rpcCount = reader.ReadU32LE();
        for (uint32 rpc = 0; rpc < rpcCount && !reader.Failed(); ++rpc) {
            if (auto added = named.rpcs.TryPushBack(ReadText(reader)); !added) {
                return added;
            }
        }
    }

    return reader.AtEnd() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<SharedPtr<const NetCaptureNames>>
TryMakeNetCaptureNames(const NetSchemaTable& table) noexcept {
    using Made = Result<SharedPtr<const NetCaptureNames>>;
    Array<uint8> bytes(NetAllocator());
    ByteWriter writer(bytes);
    writer.WriteU32LE(table.Count());
    for (uint32 number = 0; number < table.Count(); ++number) {
        const NetTypeSchema& type = *table.At(number);
        const NetSchema& schema = type.Schema();
        WriteText(writer, schema.Name());
        writer.WriteU32LE(static_cast<uint32>(schema.Fields().Size()));
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            WriteField(writer, schema, field);
        }

        writer.WriteU32LE(static_cast<uint32>(type.Rpcs().Size()));
        for (const NetRpcSchema& rpc : type.Rpcs()) {
            WriteText(writer, rpc.FullName());
        }
    }

    if (writer.Failed()) {
        return Made::Failure(writer.Error());
    }

    if (bytes.Size() > NetMaxCaptureNamesBytes) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto names = SharedPtr<NetCaptureNames>::TryMake(NetAllocator(), Move(bytes));
    return names ? Made::Success(Move(names.Value())) : Made::Failure(names.Error());
}

NetSchemaNames::NetSchemaNames() noexcept : types_(NetAllocator()) {
}

Result<void> NetSchemaNames::TryRead(Span<const uint8> content) noexcept {
    types_.Clear();
    if (content.Size() > NetMaxCaptureNamesBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    ByteReader reader(content);
    auto done = ReadTypes(reader, types_);
    if (!done) {
        types_.Clear();
    }

    return done;
}

Result<void> DescribeNetNoteBits(const NetStateNote& note, Span<const uint8> content,
                                 StringBuilderBase& out) noexcept {
    const usize contentBits = content.Size() * NetBitsPerByte;
    const usize left = note.start < contentBits ? contentBits - note.start : 0;
    const usize whole = note.bits < left ? note.bits : left;
    const auto shown = static_cast<uint32>(whole < MaxShownBits ? whole : MaxShownBits);
    NetBitReader reader(content);
    reader.SkipBits(note.start < contentBits ? note.start : contentBits);
    out.AppendFormat("0x{:x}{}", shown != 0 ? reader.ReadBits(shown) : uint64{0},
                     shown < note.bits ? "..." : "");
    return out.Status();
}

Result<void> DescribeNetNoteValue(const NetNamedField& field, const NetStateNote& note,
                                  Span<const uint8> content, StringBuilderBase& out) noexcept {
    const usize contentBits = content.Size() * NetBitsPerByte;
    if (!field.isReadable || note.start > contentBits || note.bits > contentBits - note.start) {
        return DescribeNetNoteBits(note, content, out);
    }

    const NetValueNode& node = note.isController ? field.controller : field.observer;
    alignas(NetStateAlignment) uint8 cell[real_cell::MaxBytes] = {};
    NetBitReader reader(content);
    reader.SkipBits(note.start);
    const NetValueContext context{};
    bool isRead = false;
    WithExactReals([&]() noexcept {
        NetValueOps ops(Span<const NetValueNode>(&node, 1), NetAllocator(), context);
        isRead = ops.Read(node, reader, cell, NetAudience::Controller).IsOk();
    });
    if (!isRead || reader.HasFailed() || reader.BitPosition() != usize{note.start} + note.bits) {
        return DescribeNetNoteBits(note, content, out);
    }

    WithExactReals([&]() noexcept { DescribeNodeValue(node, cell, out); });
    return out.Status();
}

} // namespace rocks::net
