#include "ExchangeFieldReader.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// UPROPERTY 덤프 객체를 칸 목록으로 읽는다(Docs/Design/UnrealExchange 25.4절).

namespace rocks::exchange_detail {

namespace exchange_field_reader {

inline constexpr LogCategory LogUnrealExchangeFields{"UnrealExchangeFields"};

constexpr StringView BoneMembers[] = {"BoneName"};
constexpr StringView VectorMembers[] = {"X", "Y", "Z"};
constexpr StringView RotatorMembers[] = {"Pitch", "Yaw", "Roll"};
constexpr StringView QuaternionMembers[] = {"X", "Y", "Z", "W"};

// UE 구조 하나를 값 하나로 읽는 종류의 키다. 다른 종류는 비어 있다.
Span<const StringView> MembersOf(ExchangeField::Kind kind) noexcept {
    using Kind = ExchangeField::Kind;
    switch (kind) {
    case Kind::Bone:
        return BoneMembers;
    case Kind::Vector:
    case Kind::UnitScale:
        return VectorMembers;
    case Kind::Rotator:
        return RotatorMembers;
    case Kind::Quaternion:
        return QuaternionMembers;
    default:
        return {};
    }
}

} // namespace exchange_field_reader

const ExchangeField* ExchangeField::Find(Span<const ExchangeField> fields,
                                         StringView key) noexcept {
    for (const ExchangeField& field : fields) {
        if (field.key_ == key) {
            return &field;
        }
    }

    return nullptr;
}

Result<void> ExchangeFieldReader::Read(JsonValue object, Span<const ExchangeField> fields,
                                       Span<const ExchangeField> shared) noexcept {
    using namespace exchange_field_reader;
    if (!object.IsObject()) {
        Log::Error(LogUnrealExchangeFields, "Unreal asset {Asset}: {Place} is not a JSON object",
                   asset_, place_);
        return context_.Corrupt(detail_);
    }

    for (usize index = 0; index < object.Size(); ++index) {
        const StringView key = object.KeyAt(index);
        const ExchangeField* field = ExchangeField::Find(fields, key);
        if (field == nullptr) {
            field = ExchangeField::Find(shared, key);
        }

        if (field == nullptr) {
            if (auto warned = WarnUnknown(key); !warned) {
                return warned;
            }

            continue;
        }

        if (auto read = ReadField(object.ValueAt(index), *field); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeFieldReader::ReadField(JsonValue value, const ExchangeField& field) noexcept {
    using namespace exchange_field_reader;
    using Kind = ExchangeField::Kind;
    if (const Span<const StringView> members = MembersOf(field.kind_); !members.IsEmpty()) {
        if (auto checked = CheckMembers(value, members); !checked) {
            return checked;
        }
    }

    switch (field.kind_) {
    case Kind::Ignored:
        return Result<void>::Success();
    case Kind::Bool:
        return ReadBool(value, *static_cast<bool*>(field.value_)) ? Result<void>::Success()
                                                                  : CorruptField(field);
    case Kind::InvertedBool: {
        bool flag = false;
        if (!ReadBool(value, flag)) {
            return CorruptField(field);
        }

        *static_cast<bool*>(field.value_) = !flag;
        return Result<void>::Success();
    }
    case Kind::Int32:
        return ReadInteger(value, field);
    case Kind::Float:
        return ReadFloat(value, field, *static_cast<float*>(field.value_));
    case Kind::Name:
        return ReadName(value, field);
    case Kind::Bone:
        return ReadName(Member(value, "BoneName"), field);
    case Kind::Vector:
        return ReadVector(value, field);
    case Kind::Rotator:
    case Kind::Quaternion:
        return ReadRotation(value, field);
    case Kind::UnitScale:
        return CheckUnitScale(value, field);
    case Kind::Enum:
        return ReadEnum(value, field);
    case Kind::Group:
        return Read(value, field.fields_);
    }

    return CorruptField(field);
}

Result<void> ExchangeFieldReader::CheckMembers(JsonValue value,
                                               Span<const StringView> members) noexcept {
    for (usize index = 0; value.IsObject() && index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        bool known = false;
        for (const StringView member : members) {
            known = known || member == key;
        }

        if (known) {
            continue;
        }

        if (auto warned = WarnUnknown(key); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeFieldReader::ReadName(JsonValue value, const ExchangeField& field) noexcept {
    StringView text;
    if (!ReadString(value, text)) {
        return CorruptField(field);
    }

    auto interned = context_.names.TryIntern(text);
    if (!interned) {
        return interned.Error() == ErrorCode::InvalidArgument
                   ? CorruptField(field)
                   : Result<void>::Failure(interned.Error());
    }

    *static_cast<Name*>(field.value_) = interned.Value();
    return Result<void>::Success();
}

Result<void> ExchangeFieldReader::ReadEnum(JsonValue value, const ExchangeField& field) noexcept {
    StringView text;
    if (!ReadString(value, text)) {
        return CorruptField(field);
    }

    for (usize index = 0; index < field.names_.Size(); ++index) {
        if (field.names_[index] == text) {
            *static_cast<uint8*>(field.value_) = static_cast<uint8>(index);
            return Result<void>::Success();
        }
    }

    for (const StringView name : field.unsupported_) {
        if (name == text) {
            return WarnUnused(field);
        }
    }

    return CorruptField(field);
}

Result<void> ExchangeFieldReader::ReadInteger(JsonValue value,
                                              const ExchangeField& field) noexcept {
    int32 number = 0;
    if (!ReadInt32(value, number)) {
        return CorruptField(field);
    }

    const double clamped =
        math::Clamp(static_cast<double>(number), field.range_.minimum, field.range_.maximum);
    *static_cast<int32*>(field.value_) = static_cast<int32>(clamped);
    return clamped == static_cast<double>(number)
               ? Result<void>::Success()
               : WarnClamped(field, static_cast<double>(number), clamped);
}

Result<void> ExchangeFieldReader::ReadFloat(JsonValue value, const ExchangeField& field,
                                            float& out) noexcept {
    using namespace exchange_field_reader;
    double number = 0.0;
    if (!Number(value, number)) {
        return CorruptField(field);
    }

    if (!math::IsFinite(number)) {
        ++keptCount_;
        Log::Warning(LogUnrealExchangeFields,
                     "Unreal asset {Asset}: {Place}.{Key} is not a finite number; the default "
                     "{Default} is used",
                     asset_, place_, field.key_, out);
        return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, detail_, field.key_);
    }

    constexpr double Largest = NumericLimits<float>::Max();
    const double clamped = math::Clamp(number, math::Max(field.range_.minimum, -Largest),
                                       math::Min(field.range_.maximum, Largest));
    out = static_cast<float>(clamped * field.factor_);
    return clamped == number ? Result<void>::Success() : WarnClamped(field, number, clamped);
}

Result<void> ExchangeFieldReader::ReadVector(JsonValue value, const ExchangeField& field) noexcept {
    Vec3& out = *static_cast<Vec3*>(field.value_);
    const struct {
        StringView key;
        float& value;
    } axes[] = {{"X", out.x}, {"Y", out.y}, {"Z", out.z}};
    for (const auto& axis : axes) {
        if (auto read = ReadFloat(Member(value, axis.key), field, axis.value); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeFieldReader::ReadRotation(JsonValue value,
                                               const ExchangeField& field) noexcept {
    Quatd read;
    if (field.kind_ == ExchangeField::Kind::Rotator) {
        rocks::Rotator<double> angles;
        if (!value.IsValid() || !OptRotator(value, angles)) {
            return CorruptField(field);
        }

        if (!angles.IsFinite()) {
            return WarnUnused(field);
        }

        read = angles.ToQuaternion();
    } else if (!value.IsValid() || !OptQuat(value, read)) {
        return CorruptField(field);
    }

    // UE FQuat::Normalize의 하한이다.
    constexpr double SmallestLengthSquared = 1.0e-8;
    const double lengthSquared =
        read.x * read.x + read.y * read.y + read.z * read.z + read.w * read.w;
    if (!math::IsFinite(lengthSquared) || lengthSquared < SmallestLengthSquared) {
        return WarnUnused(field);
    }

    // 이미 1인 길이는 그대로 둔다. 다시 읽어도 값이 같다.
    constexpr double UnitTolerance = 1.0e-15;
    const double scale =
        math::Abs(lengthSquared - 1.0) <= UnitTolerance ? 1.0 : 1.0 / math::Sqrt(lengthSquared);
    *static_cast<Quatd*>(field.value_) =
        Quatd(read.x * scale, read.y * scale, read.z * scale, read.w * scale);
    return Result<void>::Success();
}

Result<void> ExchangeFieldReader::CheckUnitScale(JsonValue value,
                                                 const ExchangeField& field) noexcept {
    Vec3d scale;
    if (!value.IsValid() || !OptVector(value, scale)) {
        return CorruptField(field);
    }

    return scale == Vec3d::One() ? Result<void>::Success() : WarnUnused(field);
}

Result<void> ExchangeFieldReader::WarnUnknown(StringView key) noexcept {
    using namespace exchange_field_reader;
    Log::Warning(LogUnrealExchangeFields,
                 "Unreal asset {Asset}: {Place} has the unknown property {Key}; it is not imported",
                 asset_, place_, key);
    return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, unknownDetail_, key);
}

Result<void> ExchangeFieldReader::WarnUnused(const ExchangeField& field) noexcept {
    using namespace exchange_field_reader;
    keptCount_ += field.kind_ == ExchangeField::Kind::UnitScale ? 0 : 1;
    Log::Warning(LogUnrealExchangeFields,
                 "Unreal asset {Asset}: {Place}.{Key} has a value Rocks does not support; it is "
                 "not imported",
                 asset_, place_, field.key_);
    return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, detail_, field.key_);
}

Result<void> ExchangeFieldReader::WarnClamped(const ExchangeField& field, double from,
                                              double to) noexcept {
    using namespace exchange_field_reader;
    Log::Warning(LogUnrealExchangeFields,
                 "Unreal asset {Asset}: {Place}.{Key} is {Value}, outside the range Rocks "
                 "supports; {Clamped} is used",
                 asset_, place_, field.key_, from, to);
    return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, detail_, field.key_);
}

Result<void> ExchangeFieldReader::CorruptField(const ExchangeField& field) noexcept {
    using namespace exchange_field_reader;
    Log::Error(LogUnrealExchangeFields, "Unreal asset {Asset}: {Place}.{Key} has an invalid value",
               asset_, place_, field.key_);
    return context_.Corrupt(detail_);
}

} // namespace rocks::exchange_detail
