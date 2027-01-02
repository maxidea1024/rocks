#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 목표 하나의 본에서 벗어난 만큼이다(IkRigGoalPreview의 positionOffset과 rotationOffset).
struct IkRigGoalOffset {
    Name goal{};
    // 메시의 축으로 잰 거리(cm)다.
    Vec3d position = Vec3d::Zero();
    Quatd rotation = Quatd::Identity();
};

// bone에서 차이만큼 벗어난 자리다(Docs/Design/IkRig 6.3절). 뷰포트의 상자, 세부 창의 Transforms,
// 솔버에 줄 목표가 모두 이것을 쓴다. 회전의 크기가 1이 아니면 회전하지 않는다.
//
// 사용 예:
//   const Transform3d goal =
//       PlaceIkRigGoal(hierarchy.ReferenceComponent(bone), preview.positionOffset,
//                      preview.rotationOffset);
inline Transform3d PlaceIkRigGoal(const Transform3d& bone, const Vec3d& position,
                                  const Quatd& rotation) noexcept {
    Transform3d placed = bone;
    placed.translation += position;
    if (const auto unit = rotation.TryNormalize()) {
        placed.rotation = unit.Value() * bone.rotation;
    }

    return placed;
}

} // namespace rocks::editor
