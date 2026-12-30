#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <SkeletonView/MeshWire.h>

// 스켈레톤 viewport가 그리는 도형의 선이다(Docs/Design/MeshEditor 17.5절 3 — UE
// SkeletalDebugRendering DrawWireBoneAdvanced). 모두 out 뒤에 더한다. 오류는 할당 실패뿐이고,
// 그때까지 더한 것은 남는다.
namespace rocks::editor {

// 관절 구의 원 하나의 각 수와 구의 선 수다.
inline constexpr uint32 BoneSphereSides = 10;
inline constexpr usize BoneSphereLines = 30;
// 뿔의 선 수다(옆 모서리 넷, 밑면 넷).
inline constexpr usize BoneConeLines = 8;

// 관절의 선 구다. 원이 rotation의 축을 따른다.
ROCKS_SKELETONVIEW_API Result<void> AppendBoneSphereWire(const Vec3d& center, const Quatd& rotation,
                                                         double radius,
                                                         Array<MeshWireLine>& out) noexcept;

// from의 구에서 to로 좁아지는 네모뿔이다. beforeSphere면 to에도 반지름 radius의 구가 있어 그
// 앞에서 끝난다. 두 자리가 같거나 뿔의 길이가 0이면 아무것도 더하지 않는다.
ROCKS_SKELETONVIEW_API Result<void> AppendBoneConeWire(const Vec3d& from, const Vec3d& to,
                                                       double radius, bool beforeSphere,
                                                       Array<MeshWireLine>& out) noexcept;

} // namespace rocks::editor
