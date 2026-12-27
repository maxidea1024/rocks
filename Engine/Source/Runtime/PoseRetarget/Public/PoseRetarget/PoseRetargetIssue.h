#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>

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
        // 본 이름을 비워 두었다. 비우면 rig의 골반이나 루트를 쓰는 칸은 rig에도 없을 때다.
        MissingBone,
        // 같은 pose의 앞에서 이미 돌린 본이다. 뒤의 것을 쓴다.
        RepeatedBone,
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
        // step이 스스로 찾은 잘못이다. message에 설명이 있다.
        StepProblem,
        // 유한하지 않은 값이나 길이가 0인 회전이 있다.
        InvalidSetting,
        // 프로필의 이름이 비었다.
        EmptyProfileName,
        // 앞의 프로필과 이름이 같다.
        RepeatedProfileName,
        // parent인 프로필이 없다.
        UnknownProfile,
        // parent를 따라가면 자신으로 돌아온다.
        RecursiveProfile,
        // 프로필이 적은 step이 없다.
        UnknownStep,
        // step의 목록에 그 사슬의 줄이 없다.
        UnknownChainRow,
        // step에 없는 칸이다.
        UnknownField,
        // 프로필이 바꿀 수 없는 칸이다.
        LockedField,
        // 그 칸의 값으로 읽지 못하는 글자이거나, 그 값을 담은 구조체가 받지 않는 값이다.
        InvalidValue,
        // 게임 값의 이름이 비었다.
        EmptyGameValueName,
        // 앞의 게임 값과 이름이 같다. 앞의 것을 쓴다.
        RepeatedGameValueName,
        // gameValues에 없는 게임 값이다.
        UnknownGameValue,
        // 커브나 게임 값에 이을 수 없는 칸이다.
        UndrivableField,
        // 커브를 이을 수 없는 칸이다. 벡터와 회전 전체에는 게임 값만 잇는다.
        MismatchedCurve,
        // 칸이 받지 않는 종류의 게임 값이다.
        MismatchedGameValue,
        // 프로필의 값을 쓸 사본을 만들지 못한다. 거의 언제나 step이 지운 객체를 가리킬 때다.
        // 프로필의 값은 쓰지 않는다.
        UncopiedStep,
    };

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit PoseRetargetIssue(Allocator& allocator) noexcept
        : path(allocator), message(allocator) {
    }

    Kind kind = Kind::MissingRig;
    // step 목록에서의 번호다. None이면 에셋의 칸이다.
    uint32 step = None;
    // step의 목표 step 목록에서의 번호다.
    uint32 goalStep = None;
    // 이 번호의 프로필(과 그 parent)을 켰을 때만 step에 생기는 잘못이다. 프로필 자신의 잘못은
    // None이고 path가 프로필의 칸이다. 예: "profiles[1].overrides[2].value".
    uint32 profile = None;
    // 칸의 속성 경로다. goalStep, step, 에셋 가운데 적힌 가장 안쪽 것에서 시작한다. 예:
    // "settings.chains[1].alpha", "chainMap[2].targetChain". 칸이 비었거나 읽지 못하면 비어 있다.
    String path;
    // StepProblem의 영어 설명이다. 다른 kind면 비어 있다.
    String message;
};

// "설명 (자리)"를 out 끝에 더한다. 예: "the chain is not in the IK Rig (steps[1].settings.chains[2]
// .chain)". 목록을 보여 주거나 로그에 적을 때 쓴다.
//
//   StringBuilder<128> text(allocator);
//   AppendPoseRetargetIssue(issue, text);
ROCKS_POSERETARGET_API void AppendPoseRetargetIssue(const PoseRetargetIssue& issue,
                                                    StringBuilderBase& out) noexcept;

// kind의 영어 설명이다(정적 문자열). 예: "the chain is not in the IK Rig".
ROCKS_POSERETARGET_API const char* DescribePoseRetargetIssue(PoseRetargetIssue::Kind kind) noexcept;

} // namespace rocks
