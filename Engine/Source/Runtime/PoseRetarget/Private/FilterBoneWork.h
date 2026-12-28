#pragma once

#include "OneEuroRotationFilter.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 필터 step이 캐릭터마다 갖는 것이다.
class FilterBoneWork final : public RetargetStepWork {
public:
    explicit FilterBoneWork(Allocator& allocator) noexcept : filters(allocator) {
    }

    void Forget() noexcept override {
        for (OneEuroRotationFilter& filter : filters) {
            filter.Forget();
        }
    }

    // step의 본과 같은 차례다.
    Array<OneEuroRotationFilter> filters;
};

} // namespace rocks
