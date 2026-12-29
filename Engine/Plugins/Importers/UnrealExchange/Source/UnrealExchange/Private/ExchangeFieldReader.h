#pragma once

#include "ExchangeMeshCommon.h"

#include <Core/Containers/Span.h>
#include <Base/TypeTraits.h>
#include <Core/Math/Quaternion.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>

namespace rocks::exchange_detail {

// ExchangeField가 받는 수의 범위다. 양 끝을 포함한다.
struct ExchangeFieldRange {
    double minimum = -NumericLimits<double>::Max();
    double maximum = NumericLimits<double>::Max();
};

constexpr ExchangeFieldRange AtLeast(double minimum) noexcept {
    return {minimum, NumericLimits<double>::Max()};
}

constexpr ExchangeFieldRange Between(double minimum, double maximum) noexcept {
    return {minimum, maximum};
}

inline constexpr ExchangeFieldRange UnitRange{0.0, 1.0};

// 덤프 객체의 키 하나를 어디에 어떻게 읽을지다(Docs/Design/UnrealExchange 25.4절).
class ExchangeField {
public:
    enum class Kind : uint8 {
        Ignored,
        Bool,
        InvertedBool,
        Int32,
        Float,
        Name,
        Bone,
        Vector,
        Rotator,
        Quaternion,
        UnitScale,
        Enum,
        // 안쪽 구조다. 칸이 Fields()에 있다.
        Group
    };

    ExchangeField(StringView key, bool& value) noexcept : ExchangeField(key, Kind::Bool, &value) {
    }

    ExchangeField(StringView key, int32& value, ExchangeFieldRange range = {}) noexcept
        : ExchangeField(key, Kind::Int32, &value) {
        range_ = range;
    }

    ExchangeField(StringView key, float& value, ExchangeFieldRange range = {}) noexcept
        : ExchangeField(key, Kind::Float, &value) {
        range_ = range;
    }

    ExchangeField(StringView key, Name& value) noexcept : ExchangeField(key, Kind::Name, &value) {
    }

    // UE FVector다. range는 축마다 본다.
    ExchangeField(StringView key, Vec3& value, ExchangeFieldRange range = {}) noexcept
        : ExchangeField(key, Kind::Vector, &value) {
        range_ = range;
    }

    // names는 UE 값 이름이고, 차례가 E의 값이다. unsupported는 Rocks에 없는 UE 값이다. 이 값이면
    // 경고하고 앞의 값을 둔다. 둘 다 정적 수명이어야 한다.
    template <class E, usize Count>
        requires(IsEnumV<E> && sizeof(E) == sizeof(uint8))
    ExchangeField(StringView key, E& value, const StringView (&names)[Count],
                  Span<const StringView> unsupported = {}) noexcept
        : ExchangeField(key, Kind::Enum, &value) {
        names_ = Span<const StringView>(names);
        unsupported_ = unsupported;
    }

    // UE 구조 안의 칸이다. fields는 이 객체보다 오래 살아야 한다.
    ExchangeField(StringView key, Span<const ExchangeField> fields) noexcept
        : ExchangeField(key, Kind::Group, nullptr) {
        fields_ = fields;
    }

    // UE의 뜻이 Rocks와 반대인 참·거짓이다.
    static ExchangeField Inverted(StringView key, bool& value) noexcept {
        return ExchangeField(key, Kind::InvertedBool, &value);
    }

    // UE FRotator({Pitch, Yaw, Roll}, 도)다.
    static ExchangeField Rotator(StringView key, Quatd& value) noexcept {
        return ExchangeField(key, Kind::Rotator, &value);
    }

    // UE FQuat다. 길이를 1로 맞춘다. 길이가 0이면 경고하고 앞의 값을 둔다.
    static ExchangeField Quaternion(StringView key, Quatd& value) noexcept {
        return ExchangeField(key, Kind::Quaternion, &value);
    }

    // Rocks에 둘 곳이 없는 크기다. 1이 아니면 경고한다.
    static ExchangeField UnitScale(StringView key) noexcept {
        return ExchangeField(key, Kind::UnitScale, nullptr);
    }

    // UE FBoneReference({BoneName})다.
    static ExchangeField Bone(StringView key, Name& value) noexcept {
        return ExchangeField(key, Kind::Bone, &value);
    }

    // 알고 있지만 옮기지 않거나 따로 읽는 키다. 경고하지 않는다.
    static ExchangeField Ignored(StringView key) noexcept {
        return ExchangeField(key, Kind::Ignored, nullptr);
    }

    // UE 값에 factor를 곱해 읽는다(실수 칸). 범위는 곱하기 전의 값에 건다. 예: 초 → ms.
    ExchangeField Times(double factor) const noexcept {
        ExchangeField scaled = *this;
        scaled.factor_ = factor;
        return scaled;
    }

    // 값이 들어가는 Rocks 칸의 경로다. 프로필의 값(26.5절)이 쓴다. 열거 칸이면 enumType도 준다.
    ExchangeField At(StringView path, TypeId enumType = {}) const noexcept {
        ExchangeField placed = *this;
        placed.path_ = path;
        placed.enumType_ = enumType;
        return placed;
    }

    StringView Key() const noexcept {
        return key_;
    }

    Kind ValueKind() const noexcept {
        return kind_;
    }

    const void* Value() const noexcept {
        return value_;
    }

    StringView Path() const noexcept {
        return path_;
    }

    TypeId EnumType() const noexcept {
        return enumType_;
    }

    // FBoneReference의 BoneName만 부르는 칸이다. Bone에만 쓴다.
    ExchangeField BoneName() const noexcept {
        ExchangeField name = *this;
        name.kind_ = Kind::Name;
        return name;
    }

    double Factor() const noexcept {
        return factor_;
    }

    Span<const ExchangeField> Fields() const noexcept {
        return fields_;
    }

    // fields에서 key인 칸이다. 없으면 null이다.
    static const ExchangeField* Find(Span<const ExchangeField> fields, StringView key) noexcept;

private:
    friend class ExchangeFieldReader;

    ExchangeField(StringView key, Kind kind, void* value) noexcept
        : key_(key), kind_(kind), value_(value) {
    }

    StringView key_;
    Kind kind_;
    void* value_;
    ExchangeFieldRange range_;
    double factor_ = 1.0;
    Span<const StringView> names_;
    Span<const StringView> unsupported_;
    Span<const ExchangeField> fields_;
    StringView path_;
    TypeId enumType_;
};

// UPROPERTY 덤프 객체 하나를 Rocks 값에 바로 읽는다(Docs/Design/UnrealExchange 25.4절). 없는 키는
// 값을 그대로 둔다. 범위를 벗어난 수는 자르고, 목록에 없는 키는 건너뛴다. 둘 다 경고
// UnsupportedSetting이다. 유한하지 않은 수는 값을 그대로 두고 경고한다.
//
//   ExchangeFieldReader reader(context, asset.objectPath, row, "solvers[0]");
//   const ExchangeField fields[] = {
//       {"StartBone", settings.startBone},
//       {"Alpha", settings.alpha, UnitRange},
//       {"HingeRotationAxis", settings.hingeAxis, AxisNames},
//       ExchangeField::Ignored("BoneName"),
//   };
//   if (auto read = reader.Read(object, fields); !read) { return read; }
class ROCKS_UNREALEXCHANGE_API ExchangeFieldReader {
public:
    // detail은 경고와 오류의 번호다. asset과 place는 로그에 적을 글이고, 이 객체보다 오래 살아야
    // 한다.
    ExchangeFieldReader(ExchangeMeshContext& context, StringView asset, uint64 detail,
                        StringView place) noexcept
        : context_(context), asset_(asset), detail_(detail), unknownDetail_(detail), place_(place) {
    }

    // 목록에 없는 키의 경고 번호를 따로 정한다.
    void SetUnknownDetail(uint64 detail) noexcept {
        unknownDetail_ = detail;
    }

    // 오류: object가 객체가 아님, 값의 종류가 다름, names에 없는 열거 이름, 이름으로 쓸 수 없는
    // 글자는 CorruptBundle / CorruptData다. OutOfMemory. 실패하면 앞의 칸은 이미 바뀌었을 수 있다.
    // shared는 여러 구조가 함께 갖는 칸이다. fields에 없는 키를 여기서 찾는다.
    Result<void> Read(JsonValue object, Span<const ExchangeField> fields,
                      Span<const ExchangeField> shared = {}) noexcept;

    // value가 배열이면 원소마다 read(원소, 번호) -> Result<void>를 부른다. 없는 값은 빈 배열이다.
    // 배열이 아니면 CorruptBundle / CorruptData다. key는 로그에 적을 이름이다.
    template <class Function>
    Result<void> ReadList(JsonValue value, StringView key, Function&& read) noexcept {
        if (!OptArray(value)) {
            return CorruptField(ExchangeField::Ignored(key));
        }

        for (usize index = 0; value.IsValid() && index < value.Size(); ++index) {
            if (auto done = read(value.At(index), index); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    // 칸 하나의 값을 읽는다. value는 field.Key()의 값이다. 오류는 Read와 같다.
    Result<void> ReadField(JsonValue value, const ExchangeField& field) noexcept;

    // 쓸 수 없는 값이라 경고하고 앞의 값을 둔 칸의 수다. ReadField 앞뒤로 견주면 그 칸을 썼는지
    // 안다. 둘 곳이 없는 크기(UnitScale)는 세지 않는다.
    usize KeptCount() const noexcept {
        return keptCount_;
    }

private:
    // value가 객체면 members에 없는 키마다 경고한다.
    Result<void> CheckMembers(JsonValue value, Span<const StringView> members) noexcept;
    Result<void> ReadName(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> ReadEnum(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> ReadInteger(JsonValue value, const ExchangeField& field) noexcept;
    // value를 field의 범위로 잘라 out에 둔다.
    Result<void> ReadFloat(JsonValue value, const ExchangeField& field, float& out) noexcept;
    Result<void> ReadVector(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> ReadRotation(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> CheckUnitScale(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> WarnUnknown(StringView key) noexcept;
    Result<void> WarnUnused(const ExchangeField& field) noexcept;
    Result<void> WarnClamped(const ExchangeField& field, double from, double to) noexcept;
    Result<void> CorruptField(const ExchangeField& field) noexcept;

    ExchangeMeshContext& context_;
    StringView asset_;
    uint64 detail_;
    uint64 unknownDetail_;
    StringView place_;
    usize keptCount_ = 0;
};

} // namespace rocks::exchange_detail
