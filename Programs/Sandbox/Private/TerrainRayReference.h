#pragma once

#include "MaterialSceneTerrainContent.h"
#include "RaySceneReference.h"

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 장면 RT(MaterialSceneTerrainRay.h)의 지형을 한 LOD의 삼각형으로 펴고 CPU에서 광선을 쏜다.
// 머티리얼의 구멍은 모른다.
//
// 사용 예:
//   TerrainRayReference reference(allocator);
//   if (reference.Build(1)) {
//       const RayTestHit hit = reference.Trace(run.camera, direction);
//   }
namespace sandbox {

class TerrainRayReference {
public:
    explicit TerrainRayReference(rocks::Allocator& allocator) noexcept;

    TerrainRayReference(const TerrainRayReference&) = delete;
    TerrainRayReference& operator=(const TerrainRayReference&) = delete;

    // 한 번만 부른다. 할당에 실패하면 거짓이다.
    bool Build(rocks::uint32 lod) noexcept;

    // direction은 길이가 1이 아니어도 된다. 맞은 거리는 cm다.
    RayTestHit Trace(const rocks::Vec3d& start, const rocks::Vec3d& direction) const noexcept;

    // 월드 자리의 격자 좌표(지형 원점부터의 칸)다.
    static rocks::Vec2d GridOf(const rocks::Vec3d& world) noexcept;

private:
    static constexpr rocks::uint32 Components =
        TerrainSceneComponentGrid * TerrainSceneComponentGrid;

    RayTestMesh meshes_[Components];
    RayTestInstance instances_[Components];
};

} // namespace sandbox
