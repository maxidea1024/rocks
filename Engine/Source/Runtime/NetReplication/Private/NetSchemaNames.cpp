#include "NetExactReals.h"
#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetStateTextParts.h"
#include "NetStateWire.h"
#include "NetTokenTable.h"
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
//   field := text u8(NetValueForm) u8(FieldWay) [value | members]
//   members := u8(NetDelta의 단위 수) u32(멤버 수) (u8(단위) field)*
//   value := u8(NetMathType) u8(ValueKind)
//            [range | choices | encoding(조종하는 연결) encoding(나머지)]
//   range := u64(최솟값) u64(폭)
//   choices := u32(값의 수) i64(값)*. 작은 것부터다. 수가 0이면 flag 묶음이고 range가 뒤따른다.
//   text  := u32(byte 수) byte*
namespace rocks::net {
namespace {

using scalar_cell::IntegerBytes;

constexpr uint32 MaxShownBits = NetMaxFieldBits;
// 파일은 믿을 수 없으므로 재귀의 깊이를 묶는다. 쓰는 쪽은 더 깊은 struct의 멤버를 적지 않는다.
constexpr uint32 MaxMemberDepth = 16;

// 필드의 값을 어떻게 푸는가.
enum class FieldWay : uint8 {
    Unreadable,
    Value,
    Members
};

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

// unitCount는 NetDelta 필드의 것이다. 나머지와 멤버는 0이다.
void WriteField(ByteWriter& writer, const NetSchema& schema, StringView name,
                const NetValueNode& node, uint8 unitCount, uint32 depth) noexcept {
    WriteText(writer, name);
    writer.WriteU8(static_cast<uint8>(node.form));
    const FieldWay way = IsReadableForm(node.form) ? FieldWay::Value
                         : node.form == NetValueForm::Struct && depth < MaxMemberDepth
                             ? FieldWay::Members
                             : FieldWay::Unreadable;
    writer.WriteU8(static_cast<uint8>(way));
    if (way == FieldWay::Unreadable) {
        return;
    }

    if (way == FieldWay::Members) {
        writer.WriteU8(unitCount);
        writer.WriteU32LE(node.childCount);
        for (const NetValueNode& member : schema.Nodes().Slice(node.firstChild, node.childCount)) {
            writer.WriteU8(member.unit);
            WriteField(writer, schema, member.name, member, 0, depth + 1);
        }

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

Result<void> ReadField(ByteReader& reader, NetNamedType& type, NetNamedField& field,
                       uint32 depth) noexcept;

// 수를 믿고 자리를 잡지 않는다.
Result<void> ReadMembers(ByteReader& reader, NetNamedType& type, NetNamedField& field,
                         uint32 depth) noexcept {
    field.unitCount = reader.ReadU8();
    const uint32 count = reader.ReadU32LE();
    // 단위가 하나면 나누지 않은 것이다. 만드는 쪽은 0으로 적는다.
    if (field.unitCount == 1 || field.unitCount > NetMaxDeltaUnits || depth >= MaxMemberDepth) {
        reader.MarkFailed();
    }

    Array<NetNamedField> members(NetAllocator());
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        NetNamedField member;
        member.unit = reader.ReadU8();
        if (auto read = ReadField(reader, type, member, depth + 1); !read) {
            return read;
        }

        if (field.unitCount != 0 && member.unit >= field.unitCount) {
            reader.MarkFailed();
        }

        if (auto added = members.TryPushBack(member); !added) {
            return added;
        }
    }

    // 옮겨도 멤버가 있는 블록은 그대로다.
    field.members = members.View();
    field.isReadable = true;
    return type.members.TryPushBack(Move(members));
}

Result<void> ReadField(ByteReader& reader, NetNamedType& type, NetNamedField& field,
                       uint32 depth) noexcept {
    field.name = ReadText(reader);
    const uint8 form = reader.ReadU8();
    const uint8 way = reader.ReadU8();
    if (form > static_cast<uint8>(NetValueForm::KeyedSet) ||
        way > static_cast<uint8>(FieldWay::Members)) {
        reader.MarkFailed();
        return Result<void>::Success();
    }

    field.form = static_cast<NetValueForm>(form);
    const bool isFit = way == static_cast<uint8>(FieldWay::Members)
                           ? field.form == NetValueForm::Struct
                           : way == 0 || IsReadableForm(field.form);
    if (!isFit) {
        reader.MarkFailed();
        return Result<void>::Success();
    }

    switch (static_cast<FieldWay>(way)) {
    case FieldWay::Value:
        return ReadValue(reader, field, type);
    case FieldWay::Members:
        return ReadMembers(reader, type, field, depth);
    default:
        return Result<void>::Success();
    }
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
            NetNamedField read;
            if (auto done = ReadField(reader, named, read, 0); !done) {
                return done;
            }

            if (auto added = named.fields.TryPushBack(read); !added) {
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

// 쪽지 하나의 값을 앞에서부터 글로 쓴다.
class NoteValueText {
public:
    NoteValueText(Span<const uint8> content, const NetStateNote& note,
                  StringBuilderBase& out) noexcept
        : reader_(content), note_(note), end_(usize{note.start} + note.bits), out_(out) {
        reader_.SkipBits(note.start);
    }

    // 쪽지의 길이만큼 읽었거나, 풀 수 없는 것을 만나 나머지를 16진수로 썼는지다.
    bool Write(const NetNamedField& field) noexcept {
        Append(field);
        return !reader_.HasFailed() && reader_.BitPosition() == end_;
    }

private:
    void Append(const NetNamedField& field) noexcept {
        if (!field.isReadable) {
            AppendUnreadable(field.form);
        } else if (field.form == NetValueForm::Struct) {
            AppendMembers(field);
        } else {
            AppendValue(note_.isController ? field.controller : field.observer);
        }
    }

    void AppendMembers(const NetNamedField& field) noexcept {
        uint64 units = NetAllUnits;
        if (field.unitCount != 0 && note_.action == NetNotedAction::Update) {
            units = ReadFieldMask(reader_, field.unitCount).words[0];
        }

        out_.Append("{");
        bool isFirst = true;
        for (const NetNamedField& member : field.members) {
            if (isDone_ || reader_.HasFailed()) {
                break;
            }

            if (field.unitCount != 0 && (units >> member.unit & 1) == 0) {
                continue;
            }

            out_.AppendFormat("{}{}: ", isFirst ? "" : ", ", member.name);
            isFirst = false;
            Append(member);
        }

        out_.Append("}");
    }

    void AppendValue(const NetValueNode& node) noexcept {
        alignas(NetStateAlignment) uint8 cell[real_cell::MaxBytes] = {};
        const NetValueContext context{};
        WithExactReals([&]() noexcept {
            NetValueOps ops(Span<const NetValueNode>(&node, 1), NetAllocator(), context);
            if (ops.Read(node, reader_, cell, NetAudience::Controller) && !reader_.HasFailed()) {
                DescribeNodeValue(node, cell, out_);
            } else {
                reader_.MarkFailed();
            }
        });
    }

    // 비어 있는 참조와 이름은 표 없이도 안다. 나머지는 길이를 몰라 뒤의 멤버도 풀 수 없다.
    void AppendUnreadable(NetValueForm form) noexcept {
        NetBitReader ahead = reader_;
        const bool isToken = form == NetValueForm::Name || form == NetValueForm::Asset ||
                             form == NetValueForm::Class;
        const bool isReference = form == NetValueForm::Object || form == NetValueForm::SoftObject;
        const bool isNull =
            isToken ? ahead.ReadBits(NetTokenFormBits) == static_cast<uint8>(NetTokenForm::Null)
                    : isReference && !ahead.ReadBool();
        if (isNull && !ahead.HasFailed()) {
            reader_ = ahead;
            out_.Append(form == NetValueForm::Name ? "None"
                                                   : "null"); // DescribeValue와 같은 글이다
            return;
        }

        const usize start = reader_.BitPosition();
        if (reader_.HasFailed() || start > end_) {
            reader_.MarkFailed();
            return;
        }

        const usize left = end_ - start;
        const auto shown = static_cast<uint32>(left < MaxShownBits ? left : MaxShownBits);
        out_.AppendFormat("0x{:x}{}", shown != 0 ? reader_.ReadBits(shown) : uint64{0},
                          shown < left ? "..." : "");
        reader_.SkipBits(left - shown);
        isDone_ = true;
    }

    NetBitReader reader_;
    const NetStateNote& note_;
    usize end_;
    StringBuilderBase& out_;
    bool isDone_ = false;
};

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
            WriteField(writer, schema, schema.Fields()[field].name, schema.FieldNode(field),
                       schema.Fields()[field].unitCount, 0);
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

    // 도중에 어긋나면 쓴 것을 버려야 하므로 따로 모은다.
    StringBuilder<256> text(NetAllocator());
    NoteValueText value(content, note, text);
    const bool isSound = value.Write(field);
    if (auto made = text.Status(); !made) {
        return made;
    }

    if (!isSound) {
        return DescribeNetNoteBits(note, content, out);
    }

    out.Append(text.View());
    return out.Status();
}

} // namespace rocks::net
