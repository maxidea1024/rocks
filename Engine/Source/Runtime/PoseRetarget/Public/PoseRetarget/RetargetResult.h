#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 한 프레임의 결과다. 부르는 쪽은 처음 생긴 잘못만 로그로 낸다.
struct RetargetResult {
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // 계산이 유한하지 않아 옮기지 못한 본이 있는 첫 step이다(에셋의 step 목록에서의 번호).
    uint32 rejectedStep = None;
    // 값이 유한하지 않은 첫 원본 본이다. 그 본은 값이 없는 본으로 본다.
    uint32 invalidSourceBone = None;
    // componentMotion이 유한하지 않아 움직이지 않은 것으로 봤는지다.
    bool hasInvalidMotion = false;
};

} // namespace rocks
