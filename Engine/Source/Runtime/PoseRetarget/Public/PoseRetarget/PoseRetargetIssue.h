#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 리타깃 에셋의 잘못 하나다(Docs/Design/PoseRetarget 5.1절). 편집기는 step, goalStep, path로 해당
// 칸을 표시한다.
struct PoseRetargetIssue {
    enum class Kind : uint8 {
        // rig를 고르지 않았다.
        MissingRig,
        // rig를 읽지 못한다.
        UnreadableRig,
        // 리타깃 pose의 이름이 비었다.
        EmptyPoseName,
        // 앞의 리타깃 pose와 이름이 같다.
        RepeatedPoseName,
        // 없는 리타깃 pose다.
        UnknownPose,
        // 본 이름을 비워 두었다.
        MissingBone,
        // 사슬 이름을 비워 두었다.
        MissingChain,
        // rig에 없는 사슬이다.
        UnknownChain,
        // 같은 목록의 앞에 있는 사슬이다. 앞의 것을 쓴다.
        RepeatedChain,
        // step의 칸이 비었다.
        EmptyStep,
        // step을 읽지 못한다.
        UnreadableStep,
        // 앞의 step이나 목표 step과 이름이 같다.
        RepeatedStepName,
        // 커브 이름을 비워 두었다.
        MissingCurve,
        // 앞의 줄이 이미 넘기는 커브다. 앞의 것을 쓴다.
        RepeatedCurve,
        // 유한하지 않은 값이나 길이가 0인 회전이 있다.
        InvalidSetting,
    };

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit PoseRetargetIssue(Allocator& allocator) noexcept : path(allocator) {
    }

    Kind kind = Kind::MissingRig;
    // step 목록에서의 번호다. None이면 에셋의 칸이다.
    uint32 step = None;
    // step의 목표 step 목록에서의 번호다.
    uint32 goalStep = None;
    // 칸의 속성 경로다. goalStep, step, 에셋 가운데 적힌 가장 안쪽 것에서 시작한다. 예:
    // "settings.chains[1].alpha", "chainMap[2].targetChain". 칸이 비었거나 읽지 못하면 비어 있다.
    String path;
};

// kind의 영어 설명이다(정적 문자열). 예: "the chain is not in the rig".
ROCKS_POSERETARGET_API const char* DescribePoseRetargetIssue(PoseRetargetIssue::Kind kind) noexcept;

} // namespace rocks
