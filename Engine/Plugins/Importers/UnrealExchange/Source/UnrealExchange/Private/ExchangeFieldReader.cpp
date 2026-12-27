#include "ExchangeFieldReader.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// UPROPERTY 덤프 객체를 칸 목록으로 읽는다(Docs/Design/UnrealExchange 24.4절).

namespace rocks::exchange_detail {

namespace exchange_field_reader {

inline constexpr LogCategory LogUnrealExchangeFields{"UnrealExchangeFields"};

} // namespace exchange_field_reader

const ExchangeField* ExchangeFieldReader::Find(Span<const ExchangeField> fields,
                                               StringView key) noexcept {
    for (const ExchangeField& field : fields) {
        if (field.key_ == key) {
            return &field;
        }
    }

    return nullptr;
}

Result<void> ExchangeFieldReader::Read(JsonValue object,
                                       Span<const ExchangeField> fields) noexcept {
    using namespace exchange_field_reader;
    if (!object.IsObject()) {
        Log::Error(LogUnrealExchangeFields, "Unreal asset {Asset}: {Place} is not a JSON object",
                   asset_, place_);
        return context_.Corrupt(detail_);
    }

    for (usize index = 0; index < object.Size(); ++index) {
        const StringView key = object.KeyAt(index);
        const ExchangeField* field = Find(fields, key);
        if (field == nullptr) {
            Log::Warning(LogUnrealExchangeFields,
                         "Unreal asset {Asset}: {Place} has the unknown property {Key}; it is not "
                         "imported",
                         asset_, place_, key);
            if (auto warned =
                    context_.Warn(AssetDiagnosticCode::UnsupportedSetting, unknownDetail_, key);
                !warned) {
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
    using Kind = ExchangeField::Kind;
    switch (field.kind_) {
    case Kind::Ignored:
        return Result<void>::Success();
    case Kind::Bool:
        return ReadBool(value, *static_cast<bool*>(field.value_)) ? Result<void>::Success()
                                                                  : CorruptField(field);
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
    case Kind::Enum:
        return ReadEnum(value, field);
    }

    return CorruptField(field);
}

Result<void> ExchangeFieldReader::ReadName(JsonValue value, const ExchangeField& field) noexcept {
    StringView text;
    if (!ReadString(value, text)) {
        return CorruptField(field);
    }

    auto interned = context_.names.TryIntern(text);
    if (!interned) {
        return interned.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : CorruptField(field);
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
        Log::Warning(LogUnrealExchangeFields,
                     "Unreal asset {Asset}: {Place}.{Key} is not a finite number; the default "
                     "{Default} is used",
                     asset_, place_, field.key_, out);
        return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, detail_, field.key_);
    }

    constexpr double Largest = NumericLimits<float>::Max();
    const double clamped = math::Clamp(number, math::Max(field.range_.minimum, -Largest),
                                       math::Min(field.range_.maximum, Largest));
    out = static_cast<float>(clamped);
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
