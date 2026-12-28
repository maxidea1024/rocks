#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <IkRig/IkBindIssue.h>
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
        // 사슬에 적은 목표가 IK step의 rig에 없거나, 목표의 본이 메시에 없다. name은 목표다.
        MissingGoal,
        // 목표가 사슬의 끝 본에 있지 않다. 돌기는 한다. name은 사슬이다.
        GoalNotOnChainEnd,
        // 원본 사슬의 본이 하나이거나 사슬의 길이가 0이라, 원본에서 목표를 만들 수 없다. 목표는
        // 본의 자리에 머문다. name은 사슬이다.
        ShortChain,
        // 목표를 만들지 않는 사슬에 적은 설정이다. rig에 없거나, 목표를 적지 않았거나, 원본 사슬과
        // 짝짓지 않았다. name은 사슬이다.
        ChainWithoutGoal,
        // 손에 놓인 목표가 없다. name은 손의 본이다.
        HandWithoutGoal,
        // 바닥 step의 chains에 적지 않은 사슬의 발가락이다. 적지 않은 사슬은 꺼져 있다. name은
        // 사슬이다.
        ToeWithoutChain,
        // 원본의 사슬이 필요한 step에 적은 사슬이 원본과 짝짓지 않았거나, 메시에서 풀리지 않았거나,
        // rig에 없다. name은 사슬이다.
        UnmappedChain,
        // 본이 하나이거나 길이가 없어 step이 쓸 수 없는 사슬이다. name은 사슬이다.
        ChainTooShort,
        // 두 메시에 이름이 같은 본이 하나도 없다. name은 시작 본이다.
        NoSharedBones,
        // rig의 목표 가운데 이 메시에서 쓸 것이 하나도 없다.
        NoGoals,
        // IK step의 rig에서 쓰지 못하는 목표나 솔버다. 까닭은 ikIssue이고 name은 그 까닭의
        // 이름이다.
        IkRig,
    };

    // step이 아니라 rig나 사슬 짝의 까닭이다.
    static constexpr uint32 NoStep = NumericLimits<uint32>::Max();

    Kind kind = Kind::MissingBone;
    RetargetSide side = RetargetSide::Target;
    Name name;
    // 에셋의 step 목록에서의 번호다.
    uint32 step = NoStep;
    // step에 든 목표 step의 까닭이면, 그 목록에서의 번호다.
    uint32 goalStep = NoStep;
    // step(goalStep이 있으면 목표 step, ikSolver가 있으면 솔버)이 이 메시 짝에서 쉬는지다. 거짓이면
    // name의 본이나 사슬만 쓰지 않는다.
    bool isResting = false;
    // kind가 IkRig일 때의 까닭과, rig의 솔버 목록에서의 번호다. 목표의 까닭이면 NoStep이다.
    IkBindIssue ikIssue = IkBindIssue::None;
    uint32 ikSolver = NoStep;
};

// 까닭을 설명하는 영어 문장이다.
ROCKS_POSERETARGET_API const char* DescribeRetargetBindIssue(RetargetBindIssue::Kind kind) noexcept;

} // namespace rocks
