#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/LimbBendMemory.h>
#include <IkRig/LimbIkOptions.h>
#include <IkRig/LimbIkScratch.h>

namespace rocks {

// 관절의 위치만으로 팔다리를 푼다(Docs/Design/IkRig 3.2절 — UE AnimationCore::SolveLimb). joints는
// 엉덩이에서 발의 차례로 셋 이상이고, 첫 관절은 움직이지 않는다. 뼈의 길이는 joints에서 잰다.
// 관절이 셋이면 바로 풀고, 넷 이상이면 되풀이해 푼다. 닿지 않으면 가장 가까이 간다.
//
// startRotation은 첫 관절 본의 회전이다(options.hingeAxis가 이 본의 축이다). 사슬이 goal 쪽을
// 보도록 먼저 통째로 돌려 두면 무릎이 굽은 쪽이 더 잘 지켜진다.
//
// 관절을 고쳤으면 참이다. 거짓이면 joints는 그대로다(이미 닿아 있거나 뼈의 길이가 모두 0이다).
// memory가 null이 아니면 굽은 방향을 읽고 적는다. scratch는 관절 수만큼 Reserve한 것이어야 한다.
// 할당하지 않는다. options의 값은 유한해야 한다.
ROCKS_IKRIG_API bool SolveLimb(Span<Vec3d> joints, const Vec3d& goal, const Quatd& startRotation,
                               const LimbIkOptions& options, LimbIkScratch& scratch,
                               LimbBendMemory* memory = nullptr) noexcept;

} // namespace rocks
