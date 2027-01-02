#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantCollisionMode.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 나무의 충돌 캡슐이다(Docs/Design/Foliage 19.6절).
namespace rocks::plant {

// 가지 한 구간의 캡슐이다. 자리는 나무의 공간이다.
struct PlantCapsule {
    // 이보다 가는 구간은 만들지 않는다(cm).
    static constexpr float MinRadius = 0.5f;

    // 구간의 두 끝이다. 겹치지 않는다.
    Vec3 start;
    Vec3 end;
    float radius = 0.0f;
    // PlantBody::skeleton의 가지와, 그 가지에서 start가 몇째 점인지다.
    uint32 branch = 0;
    uint32 pointInBranch = 0;

    bool operator==(const PlantCapsule& other) const noexcept = default;
};

// 가지를 따라 캡슐을 놓아 capsules를 바꾼다. 자식이 나는 점에서 나누고, 굽은 구간은 가운데 선이
// 캡슐의 축에서 굵기의 반보다 멀지 않을 때까지 더 나눈다. 가지의 차례이고 가지마다 밑동부터다.
//
// tree: body.skeleton의 관계다.
//
// 오류: 할당 실패. 실패하면 capsules는 그대로다.
//
// 스레드: 아무 스레드에서나 부른다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> BuildPlantCapsules(PlantCollisionMode mode,
                                                          const PlantBody& body,
                                                          const PlantSkeletonTree& tree,
                                                          Array<PlantCapsule>& capsules) noexcept;

} // namespace rocks::plant
