#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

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
    // deltaSeconds가 음수이거나 유한하지 않아 0으로 봤는지다.
    bool hasInvalidTime = false;
    // step이 찾았으나 입력에 없는 첫 커브다. 비어 있으면 모두 있다. 커브가 없는 클립도 있으므로
    // 잘못이 아닐 수 있다. 편집기와 디버그 표시가 보여 준다.
    Name missingCurve = {};
    // 켠 프로필이 찾았으나 입력에 없는 첫 게임 값이다. 종류가 다르거나 쓸 수 없는 값도 없는 것이다.
    // 그 칸은 프로필의 value나 에셋의 값을 썼다.
    Name missingGameValue = {};
};

} // namespace rocks
