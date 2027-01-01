#include "MeshCookVersions.h"

#include <MeshRepresentation/MeshCardBuild.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/SkinnedMeshBones.h>
#include <MeshTools/SkinnedMeshReduction.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshCook.h>
#include <MeshTools/StaticMeshReduction.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteEncode.h>

#include "MeshAssemblyCollect.h"
#include "SkeletalMeshClothCook.h"
#include "StaticMeshCookReference.h"

// 메시 쿠킹의 빌드 규칙 버전 테이블이다(MeshCookVersions.h).
namespace rocks::mesh_cook {

namespace {

namespace mesh_cook_versions {

constexpr MeshCookVersion StaticMeshVersions[] = {
    {"StaticMeshBuildVersion", StaticMeshBuildVersion},
    {"MeshMikkTSpacePatchVersion", MeshMikkTSpacePatchVersion},
    {"MeshBuildThresholdVersion", MeshBuildThresholdVersion},
    {"MeshLightmapUvLayoutVersion", MeshLightmapUvLayoutVersion},
    {"StaticMeshReductionVersion", StaticMeshReductionVersion},
    {"StaticMeshVertexOrderVersion", StaticMeshVertexOrderVersion},
    {"PolyteBuildVersion", PolyteBuildVersion},
    {"PolytePageLayoutVersion", PolytePageLayoutVersion},
    {"MeshAssemblyVersion", MeshAssemblyVersion},
    {"ReferencedMeshVersion", ReferencedMeshVersion},
    {"MeshDistanceFieldBuildVersion", MeshDistanceFieldBuildVersion},
    {"MeshCardBuildVersion", MeshCardBuildVersion},
};

// 정적 메시 부품의 LOD 0은 줄인 것일 수 있어 정적 축소 버전도 든다.
constexpr MeshCookVersion SkeletalMeshVersions[] = {
    {"StaticMeshBuildVersion", StaticMeshBuildVersion},
    {"SkinnedMeshBuildVersion", SkinnedMeshBuildVersion},
    {"MeshMikkTSpacePatchVersion", MeshMikkTSpacePatchVersion},
    {"MeshBuildThresholdVersion", MeshBuildThresholdVersion},
    {"SkinnedMeshReductionVersion", SkinnedMeshReductionVersion},
    {"SkinnedMeshBonesVersion", SkinnedMeshBonesVersion},
    {"ClothCookVersion", skeletal_mesh_cloth_cook::ClothCookVersion},
    {"PolyteBuildVersion", PolyteBuildVersion},
    {"PolytePageLayoutVersion", PolytePageLayoutVersion},
    {"MeshAssemblyVersion", MeshAssemblyVersion},
    {"StaticMeshReductionVersion", StaticMeshReductionVersion},
};

// 조립 메시의 펼친 삼각형과 미는 메시의 삼각형은 Polyte 축소가 정한다. 라이트맵 UV의 이음매는 축소
// 결과와 삼각형 순서를 바꾼다.
constexpr MeshCookVersion CollisionVersions[] = {
    {"StaticMeshBuildVersion", StaticMeshBuildVersion},
    {"MeshMikkTSpacePatchVersion", MeshMikkTSpacePatchVersion},
    {"MeshBuildThresholdVersion", MeshBuildThresholdVersion},
    {"StaticMeshReductionVersion", StaticMeshReductionVersion},
    {"StaticMeshVertexOrderVersion", StaticMeshVertexOrderVersion},
    {"PolyteBuildVersion", PolyteBuildVersion},
    {"MeshAssemblyVersion", MeshAssemblyVersion},
    {"ReferencedMeshVersion", ReferencedMeshVersion},
    {"MeshLightmapUvLayoutVersion", MeshLightmapUvLayoutVersion},
};

} // namespace mesh_cook_versions

} // namespace

Span<const MeshCookVersion> StaticMeshCookVersions() noexcept {
    return mesh_cook_versions::StaticMeshVersions;
}

Span<const MeshCookVersion> SkeletalMeshCookVersions() noexcept {
    return mesh_cook_versions::SkeletalMeshVersions;
}

Span<const MeshCookVersion> StaticMeshCollisionVersions() noexcept {
    return mesh_cook_versions::CollisionVersions;
}

void WriteMeshCookVersions(NuggetKeyWriter& writer, Span<const MeshCookVersion> versions) noexcept {
    for (const MeshCookVersion& version : versions) {
        writer.WriteU32(version.value);
    }
}

} // namespace rocks::mesh_cook
