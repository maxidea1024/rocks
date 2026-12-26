#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 수치를 값과 견주는 법이다(UE EWaitAttributeChangeComparison). 수치가 왼쪽이다.
ROCKS_ENUM(ScriptType)
enum class AttributeComparison : uint8 {
    Less,
    LessOrEqual,
    Greater,
    GreaterOrEqual,
    Equal,
    NotEqual,
};

// value가 limit에 대해 comparison인지다.
//
// 사용 예:
//   const bool low = Compares(health, AttributeComparison::Less, 20.0f);
constexpr bool Compares(float value, AttributeComparison comparison, float limit) noexcept {
    switch (comparison) {
    case AttributeComparison::Less:
        return value < limit;
    case AttributeComparison::LessOrEqual:
        return value <= limit;
    case AttributeComparison::Greater:
        return value > limit;
    case AttributeComparison::GreaterOrEqual:
        return value >= limit;
    case AttributeComparison::Equal:
        return value == limit;
    case AttributeComparison::NotEqual:
        return value != limit;
    }

    return false;
}

} // namespace rocks
