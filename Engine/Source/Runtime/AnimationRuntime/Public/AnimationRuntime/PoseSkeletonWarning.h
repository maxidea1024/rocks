#pragma once

#include <Base/Types.h>

namespace rocks {

// BuildPoseSkeleton이 버린 항목의 종류다(Docs/Design/AnimationRuntime 3.3절).
enum class PoseSkeletonWarningKind : uint8 {
    // 가상 본의 원본 또는 대상 본이 메시(와 앞 가상 본)에 없어 그 가상 본을 뺐다. index = 스켈레톤
    // 가상 본 번호, related = 없는 쪽(원본 0, 대상 1).
    VirtualBoneMissingBone = 0,
    // 소켓의 본이 없어 본 번호를 −1로 두었다. index = 소켓 표 번호.
    SocketMissingBone = 1
};

// 경고 하나다.
struct PoseSkeletonWarning {
    PoseSkeletonWarningKind kind = PoseSkeletonWarningKind::VirtualBoneMissingBone;
    uint32 index = 0;
    uint32 related = 0;
};

// 경고 종류의 영어 이름이다(로그용 — 예: "VirtualBoneMissingBone").
ROCKS_ANIMATIONRUNTIME_API const char*
PoseSkeletonWarningName(PoseSkeletonWarningKind kind) noexcept;

} // namespace rocks
