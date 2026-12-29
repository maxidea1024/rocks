#pragma once

#include "OneEuroSettings.h"

namespace rocks {

// 값 하나의 필터다(Docs/Design/PoseRetarget 4.2절 — UE FOneEuroScalarFilter).
class ROCKS_POSERETARGET_API OneEuroFilter {
public:
    void Forget() noexcept {
        *this = {};
    }

    // 다음 값을 넣고 거른 값을 준다. 처음 값은 그대로 준다. deltaSeconds가 0이면 기억을 바꾸지
    // 않고 앞의 값을 준다. 앞의 값이 없으면 value다.
    double Update(double value, double deltaSeconds, const OneEuroSettings& settings) noexcept;

private:
    bool isStarted_ = false;
    double filtered_ = 0.0;
    double raw_ = 0.0;
    double speed_ = 0.0;
};

} // namespace rocks
