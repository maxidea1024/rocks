#pragma once

#include "ExchangeMeshCommon.h"

#include <Core/Containers/Span.h>
#include <Base/TypeTraits.h>
#include <Core/Text/Name.h>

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

// 덤프 객체의 키 하나를 어디에 어떻게 읽을지다(Docs/Design/UnrealExchange 24.4절).
class ExchangeField {
public:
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

    // names는 UE 값 이름이고, 차례가 E의 값이다. names는 정적 수명이어야 한다.
    template <class E, usize Count>
        requires(IsEnumV<E> && sizeof(E) == sizeof(uint8))
    ExchangeField(StringView key, E& value, const StringView (&names)[Count]) noexcept
        : ExchangeField(key, Kind::Enum, &value) {
        names_ = Span<const StringView>(names);
    }

    // UE FBoneReference({BoneName})다.
    static ExchangeField Bone(StringView key, Name& value) noexcept {
        return ExchangeField(key, Kind::Bone, &value);
    }

    // 알고 있지만 옮기지 않거나 따로 읽는 키다. 경고하지 않는다.
    static ExchangeField Ignored(StringView key) noexcept {
        return ExchangeField(key, Kind::Ignored, nullptr);
    }

private:
    friend class ExchangeFieldReader;

    enum class Kind : uint8 {
        Ignored,
        Bool,
        Int32,
        Float,
        Name,
        Bone,
        Vector,
        Enum
    };

    ExchangeField(StringView key, Kind kind, void* value) noexcept
        : key_(key), kind_(kind), value_(value) {
    }

    StringView key_;
    Kind kind_;
    void* value_;
    ExchangeFieldRange range_;
    Span<const StringView> names_;
};

// UPROPERTY 덤프 객체 하나를 Rocks 값에 바로 읽는다(Docs/Design/UnrealExchange 24.4절). 없는 키는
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
class ExchangeFieldReader {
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
    Result<void> Read(JsonValue object, Span<const ExchangeField> fields) noexcept;

private:
    static const ExchangeField* Find(Span<const ExchangeField> fields, StringView key) noexcept;
    Result<void> ReadField(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> ReadName(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> ReadEnum(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> ReadInteger(JsonValue value, const ExchangeField& field) noexcept;
    // value를 field의 범위로 잘라 out에 둔다.
    Result<void> ReadFloat(JsonValue value, const ExchangeField& field, float& out) noexcept;
    Result<void> ReadVector(JsonValue value, const ExchangeField& field) noexcept;
    Result<void> WarnClamped(const ExchangeField& field, double from, double to) noexcept;
    Result<void> CorruptField(const ExchangeField& field) noexcept;

    ExchangeMeshContext& context_;
    StringView asset_;
    uint64 detail_;
    uint64 unknownDetail_;
    StringView place_;
};

} // namespace rocks::exchange_detail
