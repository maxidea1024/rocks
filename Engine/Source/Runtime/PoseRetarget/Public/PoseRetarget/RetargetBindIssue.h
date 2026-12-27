#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks {

// 리타깃을 메시 짝에 연결하면서 쓰지 못하게 된 것 하나다(Docs/Design/PoseRetarget 2.1절).
struct RetargetBindIssue {
    enum class Kind : uint8 {
        // 메시에 없는 본이다(이름을 비워 둔 것도). name은 본이다.
        MissingBone,
        // 시작 본이 끝 본의 조상이 아니다. name은 사슬이다.
        NotAnAncestor,
        // 가상 본은 움직이지 못한다. name은 본이다.
        VirtualBone,
        // rig에 없는 사슬이다. name은 사슬이다.
        MissingChain,
        // 두 사슬에 든 본이다. 뒤에 도는 사슬이 이긴다. name은 본이다.
        SharedBone,
        // 짝지은 사슬이 하나도 없다.
        NoChains,
        // 골반이 바닥에 있어 키 비율을 구할 수 없다. 비율을 1로 둔다. name은 본이다.
        PelvisOnFloor,
        // 유한하지 않거나 쓸 수 없는 값이다. name은 본이나 사슬이다. 없으면 step의 설정이다.
        InvalidSetting,
    };

    // step이 아니라 rig나 사슬 짝의 까닭이다.
    static constexpr uint32 NoStep = NumericLimits<uint32>::Max();

    Kind kind = Kind::MissingBone;
    RetargetSide side = RetargetSide::Target;
    Name name;
    // 에셋의 step 목록에서의 번호다.
    uint32 step = NoStep;
    // step이 이 메시 짝에서 쉬는지다. 거짓이면 name의 본이나 사슬만 쓰지 않는다.
    bool isResting = false;
};

// 까닭을 설명하는 영어 문장이다.
ROCKS_POSERETARGET_API const char* DescribeRetargetBindIssue(RetargetBindIssue::Kind kind) noexcept;

} // namespace rocks
