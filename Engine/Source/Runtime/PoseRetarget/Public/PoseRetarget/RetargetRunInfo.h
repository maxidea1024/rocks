#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetResult.h>

namespace rocks {

// 러너가 마지막 Run에서 한 일이다(Docs/Design/PoseRetarget 5.3절 — RetargetRunner::Describe).
// 디버그 표시와 편집기가 읽는다. 배열을 다시 쓰도록 들고 있는다.
struct RetargetRunInfo {
    static constexpr uint32 NoGoalStep = NumericLimits<uint32>::Max();

    enum class RestReason : uint8 {
        // 메시의 LOD가 step의 lodLimit보다 크다.
        PastLod,
        // 이은 커브나 게임 값이 isEnabled를 껐다.
        TurnedOff,
        // 입력이 IK를 껐다(RetargetInput::isIkEnabled). IK step은 IK를 풀지 않고 MoveBones만 한다.
        IkOff
    };

    // 이번에 쉰 step이다. 메시 짝 때문에 늘 쉬는 것은 RetargetBinding::Issues에 있다.
    struct RestingStep {
        // 에셋의 step 목록에서의 번호다.
        uint32 step = 0;
        // 목표 step이면 그 목록에서의 번호다.
        uint32 goalStep = NoGoalStep;
        RestReason reason = RestReason::PastLod;
    };

    // IK를 풀 때 쓴 목표다. 자리는 대상의 component 공간이다. 계산이 잘못되면 유한하지 않을 수
    // 있다.
    struct Goal {
        Name name;
        // 이 목표를 움직인 대상 사슬이다. 없으면 빈 이름이고 목표는 본의 자리에 있다.
        Name chain;
        // 목표를 놓은 대상 본이다.
        uint32 bone = 0;
        // 에셋의 step 목록에서의 IK step의 번호다.
        uint32 step = 0;
        Vec3d position = Vec3d::Zero();
        Quatd rotation;
        bool isEnabled = false;
        // 발 고정 step이 땅의 한자리에 붙들고 있다.
        bool isPlanted = false;
    };

    explicit RetargetRunInfo(Allocator& allocator) noexcept : resting(allocator), goals(allocator) {
    }

    void Clear() noexcept {
        hasRun = false;
        result = {};
        resting.Clear();
        goals.Clear();
    }

    // 연결한 뒤로 돌았는지다. 거짓이면 나머지는 비어 있다.
    bool hasRun = false;
    RetargetResult result;
    // step이 도는 차례다.
    Array<RestingStep> resting;
    Array<Goal> goals;
};

} // namespace rocks
