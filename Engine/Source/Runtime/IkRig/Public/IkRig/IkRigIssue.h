#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// rig의 잘못 하나다(Docs/Design/IkRig 5.1절). 편집기는 이 값으로 해당 칸을 표시한다.
struct IkRigIssue {
    enum class Kind : uint8 {
        // goals[goal]의 이름이 비었다.
        EmptyGoalName,
        // goals[goal]의 이름이 앞에서도 나온다.
        RepeatedGoalName,
        // goals[goal]의 본이 비었다.
        EmptyGoalBone,
        // solvers[solver]가 비었다.
        EmptySolver,
        // solvers[solver]를 읽지 못한다.
        UnreadableSolver,
        // excludedBones[item]이 비었다.
        EmptyExcludedBone,
        // 여기부터 solvers[solver]의 field(목록이면 그 item번째)다. 본 이름을 비워 두었다.
        MissingBone,
        // 목표 이름을 비워 두었다.
        MissingGoal,
        // goals에 없는 목표다.
        UnknownGoal,
        // 항목이 하나는 있어야 하는 목록이 비었다.
        EmptyList,
        // 유한하지 않은 값이 있다.
        InvalidSetting
    };

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    Kind kind = Kind::EmptyGoalName;
    uint32 goal = None;
    uint32 solver = None;
    uint32 item = None;
    // 솔버 안의 칸 이름이다(정적 문자열). 예: "settings.startBone". 솔버의 칸이 아니면 비어 있다.
    const char* field = "";
};

// kind의 영어 설명이다(정적 문자열). 예: "the goal is not in the goal list".
ROCKS_IKRIG_API const char* DescribeIkRigIssue(IkRigIssue::Kind kind) noexcept;

} // namespace rocks
