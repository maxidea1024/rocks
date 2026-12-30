#pragma once

#include <Platform/Fatal.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

constexpr bool StateTreeIsKnown(StateTreeComparisonOperator comparison) noexcept {
    return comparison <= StateTreeComparisonOperator::Greater;
}

// `left (comparison) right`다(UE CompareNumbers). comparison은 컴파일이 확인한 값이다.
template <class T>
bool StateTreeCompare(T left, T right, StateTreeComparisonOperator comparison) noexcept {
    switch (comparison) {
    case StateTreeComparisonOperator::Less:
        return left < right;
    case StateTreeComparisonOperator::LessOrEqual:
        return left <= right;
    case StateTreeComparisonOperator::Equal:
        return left == right;
    case StateTreeComparisonOperator::NotEqual:
        return left != right;
    case StateTreeComparisonOperator::GreaterOrEqual:
        return left >= right;
    case StateTreeComparisonOperator::Greater:
        return left > right;
    }

    platform::Fatal("StateTree comparison operator is unknown");
}

} // namespace rocks
