#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

// rig의 잘못 하나다(Docs/Design/IkRig 5.1절). 편집기는 이 값으로 해당 칸을 표시한다.
struct IkRigIssue {
    enum class Kind : uint8 {
        // goals[goal]의 이름이 비었다.
        EmptyGoalName,
        // goals[goal]의 이름이 앞의 쓸 수 있는 목표와 같다.
        RepeatedGoalName,
        // goals[goal]의 본이 비었다.
        EmptyGoalBone,
        // solvers[solver]가 비었다.
        EmptySolver,
        // solvers[solver]를 읽지 못한다.
        UnreadableSolver,
        // excludedBones[item]이 비었다.
        EmptyExcludedBone,
        // 어느 솔버도 goals[goal]을 쓰지 않는다.
        UnusedGoal,
        // chains[chain]의 이름이 비었다.
        EmptyChainName,
        // chains[chain]의 이름이 앞의 쓸 수 있는 사슬과 같다.
        RepeatedChainName,
        // chains[chain]의 field 본이 비었다.
        EmptyChainBone,
        // chains[chain]의 목표가 goals에 없다.
        UnknownChainGoal,
        // chains[chain]의 목표를 앞의 쓸 수 있는 사슬도 쓴다.
        SharedChainGoal,
        // 여기부터 solvers[solver]의 칸이다. 본 이름을 비워 두었다.
        MissingBone,
        // 목표 이름을 비워 두었다.
        MissingGoal,
        // goals에 없는 목표다.
        UnknownGoal,
        // 축을 정하지 않았다.
        MissingAxis,
        // 항목이 하나는 있어야 하는 목록이 비었다.
        EmptyList,
        // 유한하지 않은 값이 있다.
        InvalidSetting
    };

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    Kind kind = Kind::EmptyGoalName;
    uint32 goal = None;
    uint32 solver = None;
    uint32 chain = None;
    uint32 item = None;
    // 솔버나 사슬 안의 칸 이름이다(정적 문자열). 둘의 칸이 아니면 비어 있다. 목록이면 item이
    // 번호이고 itemField가 항목 안의 칸이다. 예: "settings.goals", 1, "pinRotation"은
    // settings.goals[1].pinRotation이다.
    const char* field = "";
    const char* itemField = "";
};

// kind의 영어 설명이다(정적 문자열). 예: "the goal is not in the goal list".
ROCKS_IKRIG_API const char* DescribeIkRigIssue(IkRigIssue::Kind kind) noexcept;

// issue가 있는 칸을 out 뒤에 적는다. 예: "goals[3]", "solvers[1].settings.bones[2].bone",
// "excludedBones[0]", "chains[2].startBone".
ROCKS_IKRIG_API void AppendIkRigIssuePlace(const IkRigIssue& issue,
                                           StringBuilderBase& out) noexcept;

} // namespace rocks
