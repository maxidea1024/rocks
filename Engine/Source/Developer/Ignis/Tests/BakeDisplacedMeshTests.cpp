// 높이 그림으로 미는 보통 메시의 굽기 추출 시험이다(Docs/Design/Ignis 14.8.10절 — IG3g): 민 모양과
// 라이트맵, 물체 경계, 나눠 쓰는 LOD의 UV 대조, 간직한 추출, 쥐거나 없는 높이 그림, 휘는 메시.
// 편집기의 판정은 IgnisValidityDisplacedTests.cpp에 있다.
#include "../Private/Extract/Cache/ExtractMadeCounts.h"
#include "ExtractBothWays.h"
#include "IgnisDisplacedMeshFixture.h"
#include "IgnisSplineMeshFixture.h"

#include <MeshTools/LightmapUvLodCompare.h>

using namespace rocks;
namespace bake_displaced_mesh_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using bake_extract::ExtractMadeCounts;

namespace {

constexpr float BentTolerance = 1.0e-2f;

// 육면체의 바깥으로 가장 멀리 뻗은 거리다.
float Reach(const BakeMesh& mesh) noexcept {
    float reach = 0.0f;
    for (const Vec3& position : mesh.positions) {
        reach = math::Max(reach, math::Abs(position.x));
        reach = math::Max(reach, math::Abs(position.y));
        reach = math::Max(reach, math::Abs(position.z));
    }

    return reach;
}

bool Extract(SavedDisplacedScene& scene, BakeExtractResult& out) noexcept {
    return MatchesFresh(scene.fixture.GetWorld(), scene.fixture.Options(), scene.fixture.cache,
                        out);
}

} // namespace

// 쿠킹한 메시처럼 민 모양을 굽고 라이트맵도 받는다. 물체 경계도 민 모양을 담는다.
TEST(BakeDisplacedMesh_UsesPushedShape) {
    DisplacedScene scene;
    REQUIRE(scene.ready);
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    const BakeInstance* block = FindInstance(result, scene.PartKey(CornellPart::ShortBlock));
    REQUIRE(block != nullptr);
    CHECK(block->allocation != BakeNoAllocation);
    const BakeMesh& mesh = result.scene.meshes[block->mesh];
    CHECK((mesh.asset == scene.assets.mesh && mesh.lod == 0));
    CHECK(TriangleCount(&mesh) > CubeTriangles);
    const float reach = Reach(mesh);
    CHECK(reach > 0.5f + HeightMagnitude * 0.5f);
    CHECK(mesh.lightmapUvs.Size() == mesh.positions.Size());
    const bake_extract::MeshBuild* kept = scene.cache.meshes.Items().Find(scene.assets.mesh);
    REQUIRE(kept != nullptr);
    const Vec3d high = kept->materialBounds.boxMax;
    const Vec3d low = kept->materialBounds.boxMin;
    const double farthest = math::Max(math::Max(math::Max(high.x, high.y), high.z),
                                      -math::Min(math::Min(low.x, low.y), low.z));
    CHECK(farthest >= static_cast<double>(reach) - 1.0e-6);
}

// 줄인 LOD는 민 LOD 0이 아니라 대체 메시를 줄인 것이다. 그 메시와 대조하므로 멀쩡한 메시에 IGN009가
// 붙지 않는다.
TEST(BakeDisplacedMesh_ComparesReducedLods) {
    BakeTestMeshSpec spec;
    spec.reducedLods = 1;
    spec.uvs = BakeTestUvs::Sphere;
    spec.lightMapResolution = StaticMeshComponent::MaxOverriddenLightMapRes;
    DisplacedScene scene(spec);
    REQUIRE(scene.ready);
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::LodLightmapUvMismatch) == 0);
    CHECK(InstanceCount(result, scene.PartKey(CornellPart::ShortBlock)) == 1);
    const bake_extract::MeshBuild* kept = scene.cache.meshes.Items().Find(scene.assets.mesh);
    REQUIRE((kept != nullptr && kept->lods.Size() == 2 && kept->isCompared.Size() == 2));
    CHECK((kept->isCompared[1] != 0 && !kept->reductionBase.indices.IsEmpty()));
    CHECK(kept->reductionBase.indices.Size() < kept->lods[0].indices.Size());
    // 민 LOD 0과 바로 대조하면 어긋난다고 나온다.
    auto direct = CompareSharedLodLightmapUvs(kept->lods[0], kept->lods[1], kept->lightmapChannel,
                                              kept->resolution);
    CHECK((direct && direct.Value()));
}

// 높이 그림이나 배율을 고치면 그 메시만 다시 짓는다. 칸을 비우면 밀기 전 모양이다.
TEST(BakeDisplacedMesh_CacheFollowsHeight) {
    DisplacedScene scene;
    REQUIRE(scene.ready);
    const auto remakes = [&](const ExtractMadeCounts& expected) noexcept {
        return RemakesOnly(scene.GetWorld(), scene.Options(), scene.cache, expected);
    };
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    REQUIRE(result.status == BakeExtractStatus::Ok);
    CHECK(remakes({}));
    REQUIRE(scene.set.MarkDirty(scene.assets.height).IsOk());
    CHECK(remakes({.meshes = 1, .meshChecks = 1}));
    REQUIRE(ScaleDisplacement(scene, scene.assets.mesh, HeightMagnitude * 2.0f));
    CHECK(remakes({.meshes = 1, .meshChecks = 1}));
    BakeExtractResult farther;
    REQUIRE(scene.Extract(farther).IsOk());
    const BakeMesh* before = FindMesh(result, scene.assets.mesh);
    const BakeMesh* after = FindMesh(farther, scene.assets.mesh);
    REQUIRE((before != nullptr && after != nullptr));
    CHECK(Reach(*after) > Reach(*before) + HeightMagnitude * 0.5f);

    // 텍스처를 정하지 않은 칸은 실패가 아니다.
    auto mesh = MainObject(scene.set, scene.assets.mesh);
    REQUIRE(static_cast<bool>(mesh));
    bool isCleared = false;
    REQUIRE(EditAsset<StaticMesh>(scene, scene.assets.mesh, [&](StaticMesh& value) noexcept {
        isCleared =
            scene.set.Registry()
                .SetElementReference(scene.set.Access(), mesh.Value(), value.displacementMaps, 0,
                                     value.displacementMaps[0].texture, ObjectHandle{})
                .IsOk();
    }));
    REQUIRE(isCleared);
    BakeExtractResult flat;
    REQUIRE(scene.Extract(flat).IsOk());
    REQUIRE(flat.status == BakeExtractStatus::Ok);
    CHECK(TriangleCount(FindMesh(flat, scene.assets.mesh)) == CubeTriangles);
    // 이제 읽지 않는 높이 그림은 상관이 없다.
    REQUIRE(scene.set.MarkDirty(scene.assets.height).IsOk());
    CHECK(remakes({}));
}

// 다른 프로그램이 높이 그림의 파일을 쥐고 있으면 잠깐의 실패이고, 없거나 손상되었으면 쿠킹처럼
// 실패해 막는다. 밀지 않은 모양으로 굽지 않는다.
TEST(BakeDisplacedMesh_UnreadableHeight) {
    SavedDisplacedScene scene("ignis-displaced-files");
    REQUIRE(scene.ready);
    BakeExtractResult whole;
    REQUIRE(Extract(scene, whole));
    REQUIRE(whole.status == BakeExtractStatus::Ok);
    CHECK(TriangleCount(FindMesh(whole, scene.assets.mesh)) > CubeTriangles);
    const auto isRestored = [&]() noexcept {
        BakeExtractResult again;
        return Extract(scene, again) && again.status == BakeExtractStatus::Ok &&
               RevisionOf(again) == RevisionOf(whole);
    };

    scene.fixture.cache.Trim(0);
    scene.Hold("AssemblyHeight.rasset");
    BakeExtractResult held;
    CHECK(Extract(scene, held));
    CHECK((held.status == BakeExtractStatus::Blocked && held.hasPassingFailure));
    scene.Hold(nullptr);
    CHECK(isRestored());

    REQUIRE(scene.RemoveFile(AssemblyHeightName));
    BakeExtractResult missing;
    CHECK(Extract(scene, missing));
    CHECK((missing.status == BakeExtractStatus::Blocked && !missing.hasPassingFailure));
    CHECK(CountCode(missing, IgnisDiagnosticCode::MeshSourceUnavailable) == 1);
    REQUIRE(scene.RestoreFile(AssemblyHeightName));
    CHECK(isRestored());

    REQUIRE(scene.DamageFile(AssemblyHeightName));
    BakeExtractResult damaged;
    CHECK(Extract(scene, damaged));
    CHECK((damaged.status == BakeExtractStatus::Blocked && !damaged.hasPassingFailure));
}

// 상한을 넘으면 미는 메시도 조립 메시처럼 보통 메시보다 나중에 버린다.
TEST(BakeDisplacedMesh_TrimmedLast) {
    DisplacedScene scene;
    REQUIRE(scene.ready);
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    const auto keeps = [&](AssetId mesh) noexcept {
        return scene.cache.meshes.Items().Contains(mesh);
    };
    REQUIRE((keeps(scene.mesh) && keeps(scene.assets.mesh)));
    constexpr uint64 Step = 64;
    for (uint64 limit = 1024 * 1024; keeps(scene.mesh); limit -= Step) {
        REQUIRE(limit > Step);
        scene.cache.Trim(limit);
    }

    CHECK(keeps(scene.assets.mesh));
}

// 휘는 메시는 민 정점을 휜다. 곧은 메시와 같은 라이트맵 UV를 쓴다.
TEST(BakeDisplacedMesh_Bends) {
    DisplacedScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle spline =
        SpawnSplineMesh(scene, scene.scene, RampSpline(), 1, scene.assets.mesh);
    REQUIRE(!spline.IsNull());
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    const BakeInstance* block = FindInstance(result, scene.PartKey(CornellPart::ShortBlock));
    const BakeInstance* instance = FindInstance(result, scene.KeyOf(spline));
    REQUIRE((block != nullptr && instance != nullptr));
    CHECK(instance->allocation != BakeNoAllocation);
    const BakeMesh& straight = result.scene.meshes[block->mesh];
    const BakeMesh& bent = result.scene.meshes[instance->mesh];
    REQUIRE((bent.variant != 0 && bent.positions.Size() == straight.positions.Size()));
    CHECK(bent.lightmapUvs.Size() == bent.positions.Size());
    const bake_extract::MeshBuild* kept = scene.cache.meshes.Items().Find(scene.assets.mesh);
    REQUIRE(kept != nullptr);
    ComponentBounds box;
    box.origin = (kept->materialBounds.boxMin + kept->materialBounds.boxMax) * 0.5;
    box.boxExtent = (kept->materialBounds.boxMax - kept->materialBounds.boxMin) * 0.5;
    box.sphereRadius = kept->materialBounds.sphereRadius;
    auto curve = scene.GetWorld().With<SplineMeshComponent>(
        spline, [&](SplineMeshComponent& value) noexcept { return value.CurveFor(box, box); });
    REQUIRE(static_cast<bool>(curve));
    bool isSame = true;
    for (usize vertex = 0; vertex < bent.positions.Size(); ++vertex) {
        const Vec3 expected(curve.Value().DeformPoint(Vec3d(straight.positions[vertex])));
        isSame = isSame && (bent.positions[vertex] - expected).Length() < BentTolerance;
    }

    CHECK(isSame);
}

} // namespace bake_displaced_mesh_tests_file
