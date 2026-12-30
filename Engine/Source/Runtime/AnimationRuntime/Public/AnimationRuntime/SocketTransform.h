#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class PoseSkeleton;

// 소켓의 component 공간 변환이다(Docs/Design/AnimationRuntime 9.1절, UE
// USkinnedMeshComponent::GetSocketTransform — 소켓 local × 본 component). 붙은 본이 없으면
// 항등이다. component는 pose 본 수 길이이고 socket은 skeleton.Sockets() 범위 안이어야 한다(계약 —
// assert).
//
// 사용 예:
//   const int32 socket = skeleton.FindSocket(name);
//   if (socket >= 0) { hand = SocketComponentTransform(skeleton, component, uint32(socket)); }
ROCKS_ANIMATIONRUNTIME_API Transform3f SocketComponentTransform(const PoseSkeleton& skeleton,
                                                                Span<const Transform3f> component,
                                                                uint32 socket) noexcept;

} // namespace rocks
