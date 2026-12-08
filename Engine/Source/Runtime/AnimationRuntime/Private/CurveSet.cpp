#include "CurveSetAccess.h"
#include <AnimationRuntime/CurveSet.h>

namespace rocks {

namespace {

// 이름 순서의 묶음 번호다(None 계열 → 일반 → 구조가 틀린 이름).
constexpr uint32 CurveNameRankNone = 0;
constexpr uint32 CurveNameRankNormal = 1;
constexpr uint32 CurveNameRankInvalid = 2;

uint32 CurveNameRank(const Name& name) noexcept {
    if (!name.IsValid()) {
        return CurveNameRankInvalid;
    }

    return name.kind == NameKind::Normal ? CurveNameRankNormal : CurveNameRankNone;
}

// 이름 순 자리(name 이상인 첫 칸)다.
usize CurveLowerBound(Span<const CurveValue> values, Name name) noexcept {
    usize low = 0;
    usize high = values.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (animation_runtime_detail::CurveNameLess(values[middle].name, name)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

} // namespace

namespace animation_runtime_detail {

bool CurveNameLess(Name left, Name right) noexcept {
    const uint32 leftRank = CurveNameRank(left);
    const uint32 rightRank = CurveNameRank(right);
    if (leftRank != rightRank) {
        return leftRank < rightRank;
    }

    switch (leftRank) {
    case CurveNameRankNone:
        return left.number < right.number;
    case CurveNameRankNormal:
        if (left.domain != right.domain) {
            return left.domain < right.domain;
        }

        if (left.id != right.id) {
            return left.id < right.id;
        }

        return left.number < right.number;
    default:
        break;
    }

    if (left.domain != right.domain) {
        return left.domain < right.domain;
    }

    if (left.id != right.id) {
        return left.id < right.id;
    }

    if (left.displayId != right.displayId) {
        return left.displayId < right.displayId;
    }

    if (left.number != right.number) {
        return left.number < right.number;
    }

    return static_cast<uint32>(left.kind) < static_cast<uint32>(right.kind);
}

} // namespace animation_runtime_detail

CurveSet::CurveSet(Allocator& allocator) noexcept : values_(allocator) {
}

float CurveSet::Get(Name name, float fallback) const noexcept {
    const usize index = CurveLowerBound(values_.View(), name);
    return index < values_.Size() && values_[index].name == name ? values_[index].value : fallback;
}

bool CurveSet::Contains(Name name) const noexcept {
    const usize index = CurveLowerBound(values_.View(), name);
    return index < values_.Size() && values_[index].name == name;
}

Result<void> CurveSet::TrySet(Name name, float value) noexcept {
    const usize index = CurveLowerBound(values_.View(), name);
    if (index < values_.Size() && values_[index].name == name) {
        values_[index].value = value;
        return Result<void>::Success();
    }

    CurveValue entry;
    entry.name = name;
    entry.value = value;
    return values_.TryInsert(entry, index);
}

void CurveSet::Remove(Name name) noexcept {
    const usize index = CurveLowerBound(values_.View(), name);
    if (index < values_.Size() && values_[index].name == name) {
        (void)values_.TryRemoveAt(index);
    }
}

} // namespace rocks
