#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Pose Retarget 노드가 원본의 자세를 받는 곳이다(Docs/Design/PoseRetarget 5.3절 — UE
// ERetargetSourceMode).
ROCKS_ENUM()
enum class RetargetSourceMode : uint8 {
    // 메시가 붙어 있는 스켈레탈 메시다. 몸에 겉모습 메시를 붙이는 보통의 쓰임이다.
    ParentMesh,
    // 게임이 컴포넌트로 정한 메시다.
    GivenMesh,
    // 노드의 입력이다. 원본과 대상이 같은 메시이고, 자기 자세의 보폭이나 골반을 고칠 때 쓴다.
    InputPose,
};

inline constexpr uint32 RetargetSourceModeCount = 3;

} // namespace rocks
