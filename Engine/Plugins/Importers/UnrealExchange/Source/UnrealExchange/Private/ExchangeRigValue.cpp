#include "ExchangeRigValue.h"

#include "ExchangeMeshCommon.h"

#include <ControlRig/RigArray.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace rocks::exchange_detail {

namespace exchange_rig_value {

// RigElementKind의 차례다.
constexpr StringView KindNames[] = {"Bone", "Null", "Control", "Curve", "Socket", "Connector"};
static_assert(sizeof(KindNames) / sizeof(KindNames[0]) == RigElementKeyKindCount &&
                  static_cast<usize>(RigElementKind::Pivot) == 1 &&
                  static_cast<usize>(RigElementKind::Connector) == 5,
              "the Unreal element types must follow the order of RigElementKind");

constexpr StringView VectorKeys[] = {"X", "Y", "Z"};
constexpr StringView RotatorKeys[] = {"Pitch", "Yaw", "Roll"};
constexpr StringView ColorKeys[] = {"R", "G", "B", "A"};

} // namespace exchange_rig_value

Result<Array<uint8>> WriteExchangeRigValue(const ControlRigValue& value, NamePool& pool,
                                           Allocator& allocator) noexcept {
    Array<NameLease> leases(allocator);
    Array<StringView> names(allocator);
    for (const Name name : value.names) {
        // 빈 이름은 글이 없다.
        if (name.IsNone()) {
            if (auto added = names.TryPushBack(StringView()); !added) {
                return Result<Array<uint8>>::Failure(added.Error());
            }

            continue;
        }

        auto lease = pool.Acquire(name);
        if (!lease) {
            return Result<Array<uint8>>::Failure(lease.Error());
        }

        if (auto added = names.TryPushBack(lease.Value().View()); !added) {
            return Result<Array<uint8>>::Failure(added.Error());
        }

        if (auto kept = leases.TryPushBack(Move(lease.Value())); !kept) {
            return Result<Array<uint8>>::Failure(kept.Error());
        }
    }

    return WriteControlRigValueRecord(value.numbers.View(), names.View(), allocator);
}

bool FindExchangeRigKind(StringView name, RigElementKind& out) noexcept {
    const usize found = FindName(exchange_rig_value::KindNames, name);
    if (found >= RigElementKeyKindCount) {
        return false;
    }

    out = static_cast<RigElementKind>(found);
    return true;
}

bool ReadExchangeRigRotation(JsonValue value, Quatd& out) noexcept {
    Quatd read;
    if (!value.IsValid() || !OptQuat(value, read)) {
        return false;
    }

    const auto unit = read.TryNormalize();
    if (!unit) {
        return false;
    }

    out = unit.Value();
    return true;
}

Result<bool> ExchangeRigValueReader::Read(JsonValue value, const ExchangeRigCell& cell,
                                          ControlRigValue& out) noexcept {
    out.numbers.Clear();
    out.names.Clear();
    hasOldName_ = false;
    if (!value.IsValid()) {
        return Result<bool>::Success(true);
    }

    if (cell.leaf == ExchangeRigLeaf::Pose || cell.leaf == ExchangeRigLeaf::Spline) {
        // UE는 둘을 실행 중에만 만든다. 저장된 값은 언제나 비어 있다.
        return Result<bool>::Success(true);
    }

    isExact_ = true;
    const StringView path = cell.path.View();
    if (!cell.isArray) {
        const auto added = AppendLeaf(At(value, path), cell, out);
        return added ? Result<bool>::Success(isExact_) : Result<bool>::Failure(added.Error());
    }

    JsonValue items = At(value, path.SliceBytes(0, cell.arrayBytes));
    if (cell.leaf == ExchangeRigLeaf::ElementList) {
        items = Member(items, "Keys");
    }

    // 배열 뒤에 자리가 더 있으면 '.'이 하나 있다. 배열이 값의 뿌리면 없다.
    usize first = cell.arrayBytes;
    if (first != 0 && first < path.ByteCount()) {
        ++first;
    }

    const StringView inItem = path.SliceBytes(first, path.ByteCount() - first);
    if (!items.IsArray() || items.Size() > RigArray::MaxCount) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < items.Size(); ++index) {
        if (auto added = AppendLeaf(At(items.At(index), inItem), cell, out); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(isExact_);
}

JsonValue ExchangeRigValueReader::At(JsonValue value, StringView path) noexcept {
    while (!path.IsEmpty()) {
        StringView key;
        StringView rest;
        if (!path.Split(".", key, rest)) {
            return DumpedMember(value, path);
        }

        value = DumpedMember(value, key);
        path = rest;
    }

    return value;
}

Result<void> ExchangeRigValueReader::AppendLeaf(JsonValue value, const ExchangeRigCell& cell,
                                                ControlRigValue& out) noexcept {
    using namespace exchange_rig_value;
    using Leaf = ExchangeRigLeaf;
    switch (cell.leaf) {
    case Leaf::Bool: {
        bool isOn = false;
        isExact_ = ReadBool(value, isOn) && isExact_;
        return out.numbers.TryPushBack(isOn ? 1.0 : 0.0);
    }
    case Leaf::Int:
        return out.numbers.TryPushBack(ReadInteger(value));
    case Leaf::Enum:
        return out.numbers.TryPushBack(ReadEnumerator(value, cell.enumValues));
    case Leaf::Float:
        return out.numbers.TryPushBack(ReadNumber(value, 0.0));
    case Leaf::Name:
    case Leaf::Text: {
        auto added = AppendName(value, out);
        hasOldName_ =
            hasOldName_ || (added && elements_.IsOldName(out.names[out.names.Size() - 1]));
        return added;
    }
    case Leaf::Vec2:
        return AppendMembers(value, Span<const StringView>(VectorKeys, 2), out);
    case Leaf::Vec3:
        return AppendMembers(value, Span<const StringView>(VectorKeys), out);
    case Leaf::Rotator:
        return AppendMembers(value, Span<const StringView>(RotatorKeys), out);
    case Leaf::Color:
        return AppendMembers(value, Span<const StringView>(ColorKeys), out);
    case Leaf::Quaternion: {
        Quatd rotation = Quatd::Identity();
        isExact_ = ReadExchangeRigRotation(value, rotation) && isExact_;
        const double numbers[] = {rotation.x, rotation.y, rotation.z, rotation.w};
        return out.numbers.TryAppend(Span<const double>(numbers));
    }
    case Leaf::Transform:
        return AppendTransform(value, false, out);
    case Leaf::EulerTransform:
        return AppendTransform(value, true, out);
    case Leaf::Element:
    case Leaf::ElementList:
        return AppendElement(value, out);
    case Leaf::Pose:
    case Leaf::Spline:
        break;
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigValueReader::AppendName(JsonValue value, ControlRigValue& out) noexcept {
    StringView text;
    Name name;
    if (ReadString(value, text)) {
        const auto interned = pool_.TryIntern(text);
        if (!interned && interned.Error() != ErrorCode::InvalidArgument) {
            return Result<void>::Failure(interned.Error());
        }

        name = interned ? interned.Value() : Name{};
        isExact_ = interned.IsOk() && isExact_;
    } else {
        isExact_ = false;
    }

    return out.names.TryPushBack(name);
}

Result<void> ExchangeRigValueReader::AppendElement(JsonValue value, ControlRigValue& out) noexcept {
    if (auto added = AppendName(Member(value, "Name"), out); !added) {
        return added;
    }

    // 종류가 None이면 없는 요소다. 이름만 남아 있어도 UE가 찾지 않는다.
    StringView type;
    RigElementKey key;
    key.name = out.names[out.names.Size() - 1];
    const bool isRead = ReadString(Member(value, "Type"), type);
    if (!isRead || !FindExchangeRigKind(type, key.kind)) {
        isExact_ = isExact_ && isRead && (type == NoneName || key.name.IsNone());
        key = RigElementKey{};
    }

    out.names[out.names.Size() - 1] = elements_.Find(key);
    return out.numbers.TryPushBack(static_cast<double>(key.kind));
}

Result<void> ExchangeRigValueReader::AppendTransform(JsonValue value, bool isEuler,
                                                     ControlRigValue& out) noexcept {
    Quatd rotation = Quatd::Identity();
    const JsonValue turn = Member(value, "Rotation");
    if (isEuler) {
        const Rotator<double> angles(ReadNumber(Member(turn, "Pitch"), 0.0),
                                     ReadNumber(Member(turn, "Yaw"), 0.0),
                                     ReadNumber(Member(turn, "Roll"), 0.0));
        rotation = angles.ToQuaternion();
        isExact_ = isExact_ && math::Abs(angles.pitch) <= 180.0 && math::Abs(angles.yaw) <= 180.0 &&
                   math::Abs(angles.roll) <= 180.0;
    } else {
        isExact_ = ReadExchangeRigRotation(turn, rotation) && isExact_;
    }

    const JsonValue place = Member(value, isEuler ? "Location" : "Translation");
    const JsonValue size = Member(value, isEuler ? "Scale" : "Scale3D");
    double numbers[] = {rotation.x, rotation.y, rotation.z, rotation.w, 0.0,
                        0.0,        0.0,        1.0,        1.0,        1.0};
    for (usize axis = 0; axis < 3; ++axis) {
        const StringView key = exchange_rig_value::VectorKeys[axis];
        numbers[4 + axis] = ReadNumber(Member(place, key), 0.0);
        numbers[7 + axis] = ReadNumber(Member(size, key), 1.0);
    }

    return out.numbers.TryAppend(Span<const double>(numbers));
}

Result<void> ExchangeRigValueReader::AppendMembers(JsonValue value, Span<const StringView> keys,
                                                   ControlRigValue& out) noexcept {
    for (const StringView key : keys) {
        if (auto added = out.numbers.TryPushBack(ReadNumber(Member(value, key), 0.0)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

double ExchangeRigValueReader::ReadNumber(JsonValue value, double fallback) noexcept {
    double number = 0.0;
    if (!Number(value, number) || !math::IsFinite(number)) {
        isExact_ = false;
        return fallback;
    }

    return number;
}

double ExchangeRigValueReader::ReadInteger(JsonValue value) noexcept {
    int32 number = 0;
    isExact_ = ReadInt32(value, number) && isExact_;
    return static_cast<double>(number);
}

double ExchangeRigValueReader::ReadEnumerator(JsonValue value, JsonValue values) noexcept {
    // 열거자가 아닌 수는 덤프도 수로 적는다.
    StringView name;
    if (!ReadString(value, name)) {
        return ReadInteger(value);
    }

    for (usize index = 0; index < values.Size(); ++index) {
        StringView known;
        if (ReadString(Member(values.At(index), "name"), known) && known == name) {
            return ReadInteger(Member(values.At(index), "value"));
        }
    }

    isExact_ = false;
    return 0.0;
}

} // namespace rocks::exchange_detail
