#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class NamePool;
class StaticMesh;
struct MeshLodGroup;
struct TargetProfile;

// 정적 메시의 LOD를 만들 때 쓰는 LOD 그룹의 플랫폼 보정이다(Docs/Design/MeshAnimationAssets
// 5.8.3절). 쿠킹과 굽기가 같은 값을 써야 LOD의 모양이 같다. 기본값은 보정이 없는 것이다.
//
// group은 프로파일의 테이블을 가리키므로, 그 프로파일을 고치거나 없앨 때까지 쓸 수 있다.
struct StaticMeshLodAdjustment {
    // 메시의 LOD 그룹이다. 없거나 테이블에 없는 이름이면 null이다.
    const MeshLodGroup* group = nullptr;
    // LOD 0은 보정하지 않는다. Polyte로 그리는 메시다. 화면의 표면이 원래 LOD 0과 같고, UE도 Nanite
    // 메시의 LOD 0에는 그룹의 보정을 쓰지 않는다.
    bool keepsBase = false;

    // LOD lod에 적용할 그룹이다. 보정하지 않으면 null이다.
    const MeshLodGroup* GroupFor(uint32 lod) const noexcept {
        return lod == 0 && keepsBase ? nullptr : group;
    }
};

// profile로 쿠킹하는 mesh의 보정을 찾는다. names는 mesh를 담은 Registry의 Name pool이다. 오류: 그룹
// 이름을 읽지 못함.
//
// 사용 예:
//   auto adjustment = FindStaticMeshLodAdjustment(profile, *registry.Names(), mesh);
//   if (!adjustment) { return Result<void>::Failure(adjustment.Error()); }
//   auto built = BuildStaticMeshBakeLods(mesh, package, names, adjustment.Value(), lods);
ROCKS_MESHTOOLS_API Result<StaticMeshLodAdjustment>
FindStaticMeshLodAdjustment(const TargetProfile& profile, NamePool& names,
                            const StaticMesh& mesh) noexcept;

} // namespace rocks
