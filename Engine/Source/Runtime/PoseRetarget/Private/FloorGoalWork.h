#pragma once

#include "OneEuroFilter.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 바닥 step이 캐릭터마다 갖는 것이다.
class FloorGoalWork final : public RetargetStepWork {
public:
    explicit FloorGoalWork(Allocator& allocator) noexcept : toeAngles(allocator) {
    }

    void Forget() noexcept override {
        for (OneEuroFilter& angle : toeAngles) {
            angle.Forget();
        }
    }

    // 연결한 발가락과 같은 차례다.
    Array<OneEuroFilter> toeAngles;
};

} // namespace rocks
