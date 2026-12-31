#pragma once

#include <Base/NumericLimits.h>
#include <SparksCompiler/SyntaxTree.h>
#include <SparksVm/Bytecode.h>

#include "StringLiteralReader.h"
#include "TypeChecker.h"

// attribute 인자 값의 판정이다(Docs/Design/SparksLanguage 3.13절). 인자를 읽는 파일
// (CheckContexts.cpp·CheckNetAttributes.cpp)이 같은 규칙을 쓴다.

namespace rocks::sparks::detail {

inline constexpr uint64 Int32MaxMagnitude = static_cast<uint64>(NumericLimits<int32>::Max());
inline constexpr uint64 Int32MinMagnitude = Int32MaxMagnitude + 1;

// int32 범위의 정수 값인지다(`Priority:`·`MaxCount:`·`Burst:`).
inline bool FitsInt32(const ConstantValue& value) noexcept {
    return value.kind == ConstantValue::Kind::Integer &&
           value.magnitude <= (value.negative ? Int32MinMagnitude : Int32MaxMagnitude);
}

// 범위(`@edit`·`@cvar`·`@net`의 `Min:`·`Max:`) 값이 숫자 필드 타입에 들어가는지다(ScriptRuntime
// 35장 32.107절 f3b-D2 — 정수는 비트 폭, float32는 언어의 float32 상수 변환처럼 반올림해도 유한한
// 크기). 정수 0은 부호 없이 넘어온다(리터럴 읽기와 상수 접기가 0의 부호를 지운다).
inline bool EditRangeFits(const ConstantValue& value, NumericInfo numeric) noexcept {
    if (numeric.kind == NumericKind::Float) {
        if (numeric.bits != 32) {
            return true;
        }

        const double number = value.kind == ConstantValue::Kind::Integer
                                  ? static_cast<double>(value.magnitude)
                                  : (value.real < 0.0 ? -value.real : value.real);
        return number < Float32RoundingLimit;
    }

    if (value.kind != ConstantValue::Kind::Integer || numeric.bits == 0 || numeric.bits > 64) {
        return false;
    }

    if (numeric.kind == NumericKind::Unsigned) {
        return !value.negative &&
               (numeric.bits == 64 || value.magnitude <= (uint64(1) << numeric.bits) - 1);
    }

    const uint64 limit = uint64(1) << (numeric.bits - 1);
    return value.negative ? value.magnitude <= limit : value.magnitude < limit;
}

// 정수 범위 값 left가 right보다 큰지다(정확한 비교 — float을 거치지 않는다).
inline bool EditRangeIntegerGreater(const ConstantValue& left,
                                    const ConstantValue& right) noexcept {
    if (left.negative != right.negative) {
        return right.negative;
    }

    return left.negative ? left.magnitude < right.magnitude : left.magnitude > right.magnitude;
}

// 숫자 필드 타입의 언어 이름이다(진단 글).
inline StringView EditRangeTypeName(NumericInfo numeric) noexcept {
    switch (numeric.kind) {
    case NumericKind::Signed:
        return numeric.bits == 8    ? StringView("int8")
               : numeric.bits == 16 ? StringView("int16")
               : numeric.bits == 32 ? StringView("int32")
                                    : StringView("int");
    case NumericKind::Unsigned:
        return numeric.bits == 8    ? StringView("uint8")
               : numeric.bits == 16 ? StringView("uint16")
               : numeric.bits == 32 ? StringView("uint32")
                                    : StringView("uint64");
    case NumericKind::Float:
        return numeric.bits == 32 ? StringView("float32") : StringView("float");
    default:
        return StringView();
    }
}

// attribute 범위 인자 값(정수 리터럴·const는 Integer)이다.
inline double BoundOf(const ConstantValue& value) noexcept {
    if (value.kind == ConstantValue::Kind::Integer) {
        const double magnitude = static_cast<double>(value.magnitude);
        return value.negative ? -magnitude : magnitude;
    }

    return value.real;
}

// 보간 없는 문자열 리터럴(`"..."`·`@"..."`)인지다.
inline bool PlainString(const SyntaxTree& tree, uint32 value) noexcept {
    if (value == NoNode) {
        return false;
    }

    const SyntaxKind kind = tree.Node(value).kind;
    if (kind == SyntaxKind::VerbatimString) {
        return true;
    }

    if (kind != SyntaxKind::String) {
        return false;
    }

    for (const uint32 part : tree.Children(value)) {
        if (tree.Node(part).kind == SyntaxKind::Interpolation) {
            return false;
        }
    }

    return true;
}

// 문자열 리터럴 원문의 값이 빈 글자인지다.
inline bool EmptyLiteral(StringView source) noexcept {
    StringLiteralReader reader(source);
    uint8 byte = 0;
    return !reader.Next(byte);
}

// 문자열 리터럴 원문의 값이 ASCII 식별자인지다(`Group:` — 엔진 등록의 규칙).
inline bool IdentifierLiteral(StringView source) noexcept {
    StringLiteralReader reader(source);
    uint8 byte = 0;
    bool first = true;
    while (reader.Next(byte)) {
        const bool letter =
            (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || byte == '_';
        if (!letter && (first || byte < '0' || byte > '9')) {
            return false;
        }

        first = false;
    }

    return !first;
}

} // namespace rocks::sparks::detail
