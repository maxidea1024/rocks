#pragma once

#include <Base/Types.h>

namespace rocks {

// 솔버를 메시에 연결하지 못한 까닭이다(Docs/Design/IkRig 2.7절).
enum class IkBindIssue : uint8 {
    None,
    // 메시에 없는 본이다(이름을 비워 둔 것도).
    MissingBone,
    // 시작 본이 끝 본의 조상이 아니다.
    NotAnAncestor,
    // 사슬의 본이 솔버가 필요한 수보다 적다.
    ChainTooShort,
    // 목록에 없는 목표다(이름을 비워 둔 것도).
    MissingGoal,
    // 가상 본은 솔버가 움직이지 못한다.
    VirtualBone,
    // 솔버에서 뺀 본이다. 전신 솔버의 맨 위 본은 뺄 수 없다.
    ExcludedBone,
    // 솔버의 사슬에 없는 본에 적은 설정이다. 그 설정만 쓰지 않는다.
    BoneNotInChain,
    // 설정에 유한하지 않은 값이 있다.
    InvalidSetting,
    // 목표는 rig에 있지만 그 본이 메시에 없다. 목표의 본도 MissingBone으로 따로 알린다.
    GoalWithoutBone,
};

// 로그에 적을 영어 문장이다. 수명은 정적이다.
ROCKS_IKRIG_API const char* DescribeIkBindIssue(IkBindIssue issue) noexcept;

} // namespace rocks
