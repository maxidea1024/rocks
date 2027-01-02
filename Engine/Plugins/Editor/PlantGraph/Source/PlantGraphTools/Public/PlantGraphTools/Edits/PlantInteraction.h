#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantColliderMode.h>
#include <PlantGraphTools/Growth/PlantMesh.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

namespace rocks::plant {

// 식물이 만나는 물체 하나다.
struct PlantCollider {
    // InteractWithColliders가 끝날 때까지 산다. 앞면은 바깥을 본다.
    const PlantMesh* mesh = nullptr;
    // 배율에 0이 없다.
    Transform3d placement;
    PlantColliderMode mode = PlantColliderMode::Avoid;
    // Avoid에서 닿은 곳 앞의 점 몇 개가 함께 휘는지와 그 세기(0–1)다.
    uint32 smoothness = 0;
    float smoothnessStrength = 1.0f;
};

// 다 자란 식물을 물체에 맞춘다(Docs/Design/Foliage 16.9절 — UE PVObjectInteraction). 물체의 차례로
// 한다. 비켜 가거나(Avoid), 물체를 나가거나 들어가는 자리에서 자른다. 성장 자료가 없어도 된다.
//
// 오류: 메시가 없거나 배율이 0이거나 뼈대가 규칙을 어기면 InvalidArgument, 취소면 Cancelled, 할당
// 실패. 실패하면 skeleton은 그대로다.
//
// 사용 예(상자 안만 남긴다):
//   PlantCollider box;
//   box.mesh = &boxMesh;
//   box.placement.translation = Vec3d(0.0, 0.0, 200.0);
//   box.mode = PlantColliderMode::TrimOutside;
//   auto trimmed = InteractWithColliders(Span<const PlantCollider>(&box, 1), skeleton, cancel);
//
// 스레드: 아무 스레드에서나 부른다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
InteractWithColliders(Span<const PlantCollider> colliders, PlantSkeleton& skeleton,
                      const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
