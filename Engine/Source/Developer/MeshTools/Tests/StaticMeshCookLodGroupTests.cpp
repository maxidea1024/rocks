// LOD 그룹의 플랫폼 보정을 적용한 쿠킹의 시험이다(Docs/Design/MeshAnimationAssets 5.8.3절): 줄이지
// 않던 LOD, baked 원본, 차례로 줄이는 LOD, 화면 크기, 스트리밍 LOD 수, 너겟 키, 모르는 이름, 다른
// 메시의 LOD, 굽기 LOD와 같은 결과, Polyte 메시의 LOD 0.
#include "MeshCookNuggetScene.h"
#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshLodGroup.h>

using namespace rocks;
namespace static_mesh_cook_lod_group_tests_file {

namespace {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::static_mesh_cook_test::CookAndLoad;
using rocks::test::static_mesh_cook_test::CookOut;
using rocks::test::static_mesh_cook_test::CookScene;
using rocks::test::static_mesh_cook_test::CountWarnings;
using rocks::test::static_mesh_cook_test::Loaded;
using rocks::test::static_mesh_cook_test::SceneDependencies;

// 구 원본의 칸 수다.
struct Sphere {
    uint32 segments = 0;
    uint32 rings = 0;

    uint32 Triangles() const noexcept {
        return segments * (rings - 1) * 2;
    }
};

constexpr Sphere Fine{48, 24};
constexpr Sphere Coarse{24, 12};
constexpr float SphereRadius = 50.0f;

bool StoreSphere(CookScene& scene, const Sphere& sphere, MemoryBulkSource& bulk,
                 MeshSourceData& out) noexcept {
    MeshSource source(scene.allocator);
    return mesh_tools_test::BuildUvSphere(source, SphereRadius, sphere.segments, sphere.rings) &&
           source.Store(bulk, scene.names, out).IsOk();
}

// 메시가 쓰는 그룹 "Adjusted"를 프로파일에 두고 돌려준다. 이미 있으면 그것이다.
MeshLodGroup* AdjustedGroup(CookScene& scene) noexcept {
    constexpr StringView GroupName = "Adjusted";
    if (scene.profile.meshLodGroups.Find(GroupName) == nullptr) {
        String key(scene.allocator);
        if (!key.TryAssign(GroupName) ||
            !scene.profile.meshLodGroups.InsertOrAssign(Move(key), MeshLodGroup(scene.allocator))
                 .IsOk()) {
            return nullptr;
        }
    }

    return scene.profile.meshLodGroups.Find(GroupName);
}

bool UseGroup(CookScene& scene, StaticMesh& mesh) noexcept {
    auto name = scene.names.TryIntern("Adjusted");
    if (!name) {
        return false;
    }

    mesh.lodGroup = name.Value();
    return true;
}

// 원본이 구인 LOD lodCount개를 만들고 그룹을 쓴다. LOD 0은 Fine, 뒤 LOD는 Coarse다.
bool MakeSpheres(CookScene& scene, uint64 id, uint32 lodCount) noexcept {
    return AdjustedGroup(scene) != nullptr && scene.Make(id, lodCount) &&
           scene.Edit([&](StaticMesh& value) noexcept {
               for (usize lod = 0; lod < value.sourceLods.Size(); ++lod) {
                   if (!StoreSphere(scene, lod == 0 ? Fine : Coarse, scene.sourceBulk,
                                    value.sourceLods[lod].source)) {
                       return false;
                   }
               }

               return UseGroup(scene, value);
           });
}

uint32 Triangles(const StaticMeshRenderLod& lod) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

// 축소기는 목표를 조금 넘게 줄인다.
bool IsAbout(uint32 count, uint32 target) noexcept {
    return count <= target + 1 && count >= target * 9 / 10;
}

} // namespace

// 줄이지 않던 LOD는 제 원본을 줄인다. 손으로 만든 LOD 1이 LOD 0을 줄인 것으로 바뀌지 않는다.
TEST(StaticMeshCookLodGroup_ReducesAuthoredLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeSpheres(scene, 61, 2));
    MeshLodGroup* group = AdjustedGroup(scene);
    REQUIRE(group != nullptr);
    group->basePercentTrianglesScale = 0.5f;
    group->lodPercentTrianglesScale = 0.25f;
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    CHECK(out.warnings.IsEmpty());
    CHECK(IsAbout(Triangles(mesh->renderData.lods[0]), Fine.Triangles() / 2));
    CHECK(IsAbout(Triangles(mesh->renderData.lods[1]), Coarse.Triangles() / 4));
    // 보정은 쿠킹에만 있다.
    CHECK(scene.EditorUntouched());
    CHECK(scene.Edit([](StaticMesh& value) noexcept {
        return AreMeshReductionSettingsEqual(value.sourceLods[0].reduction,
                                             MeshReductionSettings{});
    }));

    // 굽기 LOD가 같은 결과다.
    Array<StaticMeshBuildResult> bakes(scene.allocator);
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        auto adjustment = FindStaticMeshLodAdjustment(scene.profile, scene.names, value);
        return adjustment && adjustment.Value().group == group &&
               BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, adjustment.Value(),
                                       bakes)
                   .IsOk();
    }));
    REQUIRE(bakes.Size() == 2);
    for (usize lod = 0; lod < 2; ++lod) {
        CHECK(bakes[lod].indices.Size() / 3 == Triangles(mesh->renderData.lods[lod]));
        CHECK(bakes[lod].VertexCount() == mesh->renderData.lods[lod].vertexCount);
    }
}

// 가져온 축소 결과(baked)에는 비율의 배수만 쓴다. 메시의 비율과 최대 수는 이미 들어 있다.
TEST(StaticMeshCookLodGroup_BakedSource) {
    CookScene scene;
    REQUIRE(scene.ready && MakeSpheres(scene, 62, 2));
    MeshLodGroup* group = AdjustedGroup(scene);
    REQUIRE(group != nullptr);
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod& lod = value.sourceLods[1];
        lod.hasSource = false;
        lod.hasBakedSource = true;
        lod.reduction.percentTriangles = 0.25f;
        lod.reduction.maxTriangles = 100;
        return StoreSphere(scene, Coarse, scene.sourceBulk, lod.bakedSource);
    }));
    group->pixelErrorBias = 1.0f;
    StaticMeshCookProcessor processor;
    {
        CookOut out(scene.allocator);
        Loaded loaded;
        const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
        CHECK(Triangles(mesh->renderData.lods[1]) == Coarse.Triangles());
    }

    CookScene scaled;
    REQUIRE(scaled.ready && MakeSpheres(scaled, 63, 2));
    MeshLodGroup* half = AdjustedGroup(scaled);
    REQUIRE(half != nullptr);
    half->lodPercentTrianglesScale = 0.5f;
    REQUIRE(scaled.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod& lod = value.sourceLods[1];
        lod.hasSource = false;
        lod.hasBakedSource = true;
        lod.reduction.percentTriangles = 0.25f;
        lod.reduction.maxTriangles = 100;
        return StoreSphere(scaled, Coarse, scaled.sourceBulk, lod.bakedSource);
    }));
    CookOut out(scaled.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scaled, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    CHECK(IsAbout(Triangles(mesh->renderData.lods[1]), Coarse.Triangles() / 2));
}

// 앞 LOD를 줄이는 LOD는 비율에 배수를 곱한다. 허용 픽셀 오차의 보정은 화면 크기를 바꾼다.
TEST(StaticMeshCookLodGroup_ReducedLods) {
    float sizes[2] = {};
    for (uint32 pass = 0; pass < 2; ++pass) {
        CookScene scene;
        REQUIRE(scene.ready && MakeSpheres(scene, 64, 2));
        REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
            value.sourceLods[1].hasSource = false;
            value.sourceLods[1].reduction.percentTriangles = 0.5f;
            return true;
        }));
        MeshLodGroup* group = AdjustedGroup(scene);
        REQUIRE(group != nullptr);
        group->lodPercentTrianglesScale = 0.5f;
        group->pixelErrorBias = pass == 0 ? 0.0f : 8.0f;
        StaticMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
        CHECK(Triangles(mesh->renderData.lods[0]) == Fine.Triangles());
        CHECK(IsAbout(Triangles(mesh->renderData.lods[1]), Fine.Triangles() / 4));
        sizes[pass] = mesh->renderData.lods[1].screenSize;
    }

    // 오차를 더 허용하면 더 큰 화면 크기(더 가까운 거리)부터 바꾼다.
    CHECK(sizes[1] > sizes[0]);
}

TEST(StaticMeshCookLodGroup_StreamedLods) {
    struct Case {
        int32 meshValue;
        bool supported;
        int32 cooked;
    };
    const Case cases[] = {{StaticMeshGroupStreamedLods, false, 0},
                          {StaticMeshGroupStreamedLods, true, 1},
                          {2, false, 2},
                          {7, false, 2}};
    for (const Case& item : cases) {
        CookScene scene;
        REQUIRE(scene.ready && MakeSpheres(scene, 65, 3));
        MeshLodGroup* group = AdjustedGroup(scene);
        REQUIRE(group != nullptr);
        group->streamedLods = 1;
        group->supportLodStreaming = item.supported;
        REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
            value.numStreamedLods.defaultValue = item.meshValue;
            return true;
        }));
        StaticMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr);
        CHECK(mesh->numStreamedLods.defaultValue == item.cooked);
        CHECK(scene.Edit([&](StaticMesh& value) noexcept {
            return value.numStreamedLods.defaultValue == item.meshValue;
        }));
    }
}

// 보정이 없는 그룹은 키를 바꾸지 않는다. 결과를 바꾸는 보정만 키를 바꾼다.
TEST(StaticMeshCookLodGroup_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready && MakeSpheres(scene, 66, 1));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-lod-group");
    REQUIRE(nuggets.ready);
    MeshLodGroup* group = AdjustedGroup(scene);
    REQUIRE(group != nullptr);
    group->lodCount = 4;
    group->basePercentTriangles = 0.5f;
    const auto cook = [&](ContentHash& key) noexcept {
        StaticMeshCookProcessor processor;
        CookOut out(scene.allocator);
        const bool cooked = scene.Cook(processor, out, nuggets.cache.Get()).IsOk();
        key = processor.LastNuggetKey();
        return cooked;
    };
    ContentHash defaults;
    REQUIRE(cook(defaults));
    group->pixelErrorBias = 2.0f;
    ContentHash pixels;
    REQUIRE(cook(pixels));
    CHECK(pixels == defaults);
    group->basePercentTrianglesScale = 0.5f;
    ContentHash scaled;
    REQUIRE(cook(scaled));
    CHECK(!(scaled == defaults));

    Name none;
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.lodGroup = none;
        return true;
    }));
    ContentHash plain;
    REQUIRE(cook(plain));
    CHECK(plain == defaults);
}

// Polyte로 그리는 메시의 LOD 0은 보정하지 않는다: Polyte 원본과 줄이지 않은 대체 메시, 굽기 LOD 0이
// 모두 원래 모양이다. 뒤 LOD는 보정한다. 프로파일이나 메시가 Polyte를 끄면 LOD 0도 보정한다.
TEST(StaticMeshCookLodGroup_PolyteKeepsBase) {
    for (uint32 pass = 0; pass < 2; ++pass) {
        const bool polyte = pass == 1;
        CookScene scene;
        REQUIRE(scene.ready && MakeSpheres(scene, 70, 2));
        MeshLodGroup* group = AdjustedGroup(scene);
        REQUIRE(group != nullptr);
        group->basePercentTrianglesScale = 0.5f;
        group->lodPercentTrianglesScale = 0.5f;
        scene.profile.polyte = polyte;
        REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
            value.virtualGeometry.enabled = true;
            value.virtualGeometry.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
            value.virtualGeometry.fallbackPercentTriangles = 1.0f;
            return true;
        }));
        StaticMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
        CHECK(mesh->polyte.IsPresent() == polyte);
        const uint32 base = Triangles(mesh->renderData.lods[0]);
        if (polyte) {
            CHECK(mesh->polyte.triangleCount == Fine.Triangles());
            CHECK(base == Fine.Triangles());
        } else {
            CHECK(IsAbout(base, Fine.Triangles() / 2));
        }

        CHECK(IsAbout(Triangles(mesh->renderData.lods[1]), Coarse.Triangles() / 2));
        Array<StaticMeshBuildResult> bakes(scene.allocator);
        REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
            auto adjustment = FindStaticMeshLodAdjustment(scene.profile, scene.names, value);
            return adjustment && adjustment.Value().keepsBase == polyte &&
                   BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, adjustment.Value(),
                                           bakes)
                       .IsOk();
        }));
        REQUIRE(bakes.Size() == 2);
        CHECK(bakes[0].indices.Size() / 3 == base);
    }
}

// 프로파일에 없는 이름은 경고하고 보정 없이 쿠킹한다.
TEST(StaticMeshCookLodGroup_UnknownName) {
    CookScene scene;
    REQUIRE(scene.ready && MakeSpheres(scene, 67, 1));
    scene.profile.meshLodGroups.Clear();
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(Triangles(mesh->renderData.lods[0]) == Fine.Triangles());
    CHECK(out.warnings.Size() == 1 &&
          CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == 1);
    REQUIRE(!out.warnings.IsEmpty());
    CHECK(out.warnings[0].setting == StaticMeshUnknownLodGroupWarningSetting);
}

// complex 충돌 메시는 그 메시의 그룹으로 보정한다.
TEST(StaticMeshCookLodGroup_ReferencedMesh) {
    uint64 sizes[2] = {};
    for (uint32 pass = 0; pass < 2; ++pass) {
        CookScene scene;
        REQUIRE(scene.ready && scene.Make(68, 1));
        const double scale = 1.0;
        REQUIRE(scene.MakeOther(69, Span<const double>(&scale, 1)));
        MeshLodGroup* group = AdjustedGroup(scene);
        REQUIRE(group != nullptr);
        group->basePercentTrianglesScale = pass == 0 ? 1.0f : 0.25f;
        REQUIRE(scene.EditOther([&](StaticMesh& value) noexcept {
            return StoreSphere(scene, Fine, scene.otherBulk, value.sourceLods[0].source) &&
                   UseGroup(scene, value);
        }));
        REQUIRE(scene.SetComplex(scene.otherMesh));
        SceneDependencies dependencies(scene);
        StaticMeshCookProcessor processor;
        CookOut out(scene.allocator);
        REQUIRE(scene.Cook(processor, out, nullptr, false, &dependencies));
        Loaded loaded;
        REQUIRE(scene.Load(out.sink.Bytes(), loaded));
        const StaticMesh* mesh = scene.LoadedMesh(loaded);
        REQUIRE(mesh != nullptr);
        sizes[pass] = mesh->cookedCollision.triangles.rawBytes;
    }

    CHECK(sizes[1] > 0 && sizes[1] < sizes[0] / 2);
}

} // namespace static_mesh_cook_lod_group_tests_file
