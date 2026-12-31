// 축소로 만드는 LOD의 쿠킹 시험이다(Docs/Design/MeshAnimationAssets 5.7.2절): 기준 LOD를 차례로
// 줄이기, 축소 오차로 정한 자동 화면 크기, 섹션 정보 이어받기, 굽기 LOD와 같은 결과, 너겟 적중과
// 키, 다른 메시의 줄인 LOD.
#include "MeshCookNuggetScene.h"
#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/Float16.h>
#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Platform/Memory.h>

using namespace rocks;
namespace static_mesh_cook_reduction_tests_file {

namespace {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::static_mesh_cook_test::CookAndLoad;
using rocks::test::static_mesh_cook_test::CookOut;
using rocks::test::static_mesh_cook_test::CookScene;
using rocks::test::static_mesh_cook_test::CountWarnings;
using rocks::test::static_mesh_cook_test::Loaded;
using rocks::test::static_mesh_cook_test::SceneDependencies;

constexpr float SphereRadius = 50.0f;
constexpr uint32 SphereSegments = 48;
constexpr uint32 SphereRings = 24;

// LOD 0만 구 원본을 갖고, LOD 1은 LOD 0의 절반, LOD 2는 LOD 1의 절반이다.
bool SetReducedLods(CookScene& scene, StaticMesh& value, MemoryBulkSource& bulk) noexcept {
    MeshSource sphere(scene.allocator);
    if (!mesh_tools_test::BuildUvSphere(sphere, SphereRadius, SphereSegments, SphereRings) ||
        !sphere.Store(bulk, scene.names, value.sourceLods[0].source)) {
        return false;
    }

    for (usize lod = 1; lod < value.sourceLods.Size(); ++lod) {
        value.sourceLods[lod].hasSource = false;
        value.sourceLods[lod].reduction.percentTriangles = 0.5f;
        value.sourceLods[lod].reduction.baseLod = static_cast<int32>(lod) - 1;
    }

    return true;
}

bool MakeReduced(CookScene& scene, uint64 id) noexcept {
    return scene.Make(id, 3) && scene.Edit([&](StaticMesh& value) noexcept {
        return SetReducedLods(scene, value, scene.sourceBulk);
    });
}

uint32 Triangles(const StaticMeshRenderLod& lod) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

} // namespace

TEST(StaticMeshCookReduction_ChainsLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 41));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 3);
    CHECK(CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == 0);
    const uint32 full = Triangles(mesh->renderData.lods[0]);
    const uint32 half = Triangles(mesh->renderData.lods[1]);
    const uint32 quarter = Triangles(mesh->renderData.lods[2]);
    CHECK(full == SphereSegments * (SphereRings - 1) * 2);
    CHECK(half <= full / 2 && half >= full * 45 / 100);
    CHECK(quarter <= half / 2 + 1 && quarter >= full * 22 / 100);

    // 구를 줄이면 오차가 있으므로 화면 크기가 0.75^i가 아니라 오차에서 나온다. 뒤로 갈수록 작다.
    const float nearSize = mesh->renderData.lods[1].screenSize;
    const float farSize = mesh->renderData.lods[2].screenSize;
    CHECK(nearSize != 0.75f && nearSize < 2.0f && farSize < nearSize && farSize > 0.0f);

    // 굽기 LOD는 정점 순서를 빼면 같은 결과다.
    Array<StaticMeshBuildResult> bakes(scene.allocator);
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        return BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, {}, bakes).IsOk();
    }));
    REQUIRE(bakes.Size() == 3);
    for (usize lod = 0; lod < 3; ++lod) {
        CHECK(bakes[lod].indices.Size() / 3 == Triangles(mesh->renderData.lods[lod]));
        CHECK(bakes[lod].VertexCount() == mesh->renderData.lods[lod].vertexCount);
    }

    CHECK(bakes[0].maxDeviation == 0.0f && bakes[1].maxDeviation > 0.0f);
    // UV는 축소를 마친 뒤 반올림한다.
    for (const Vec2& uv : bakes[2].texCoords) {
        CHECK(uv.x == Float16::FromFloat(uv.x).ToFloat() &&
              uv.y == Float16::FromFloat(uv.y).ToFloat());
    }
}

TEST(StaticMeshCookReduction_InheritsSections) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 42));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        if (!scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)) {
            return false;
        }

        MeshSectionInfoEntry first;
        first.info.materialIndex = 1;
        first.info.castShadow = false;
        MeshSectionInfoEntry last;
        last.lod = 2;
        last.info.materialIndex = 0;
        last.info.forceOpaque = true;
        return value.sectionInfo.TryPushBack(first).IsOk() &&
               value.sectionInfo.TryPushBack(last).IsOk();
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    const MeshRenderSection& base = mesh->renderData.lods[0].sections[0];
    const MeshRenderSection& inherited = mesh->renderData.lods[1].sections[0];
    const MeshRenderSection& own = mesh->renderData.lods[2].sections[0];
    CHECK(base.materialIndex == 1 && !base.castShadow);
    CHECK(inherited.materialIndex == 1 && !inherited.castShadow && !inherited.forceOpaque);
    CHECK(own.materialIndex == 0 && own.castShadow && own.forceOpaque);
}

// 편집 함수가 쓴 섹션 값과 LOD 수를 쿠킹이 쓴다.
TEST(StaticMeshCookReduction_UsesEditedSections) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 47));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        MeshSectionInfo info = StaticMeshSectionInfoForEdit(value, 1, 0);
        info.castShadow = false;
        auto written = SetStaticMeshSectionInfo(value, 1, 0, info);
        auto grown = ApplyStaticMeshLodSettings(value, {.lodCount = 4, .changes = {}});
        return written && written.Value() && grown && grown.Value();
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 4);
    CHECK(mesh->renderData.lods[0].sections[0].castShadow);
    CHECK(!mesh->renderData.lods[1].sections[0].castShadow);
    // LOD 2는 LOD 1을, 새 LOD는 LOD 0을 이어받는다.
    CHECK(!mesh->renderData.lods[2].sections[0].castShadow);
    CHECK(mesh->renderData.lods[3].sections[0].castShadow);
    const uint32 full = Triangles(mesh->renderData.lods[0]);
    CHECK(Triangles(mesh->renderData.lods[3]) <= full / 8 + 1);
}

TEST(StaticMeshCookReduction_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 43));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-reduction");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(processor.Builds() == 3);
    const ContentHash key = processor.LastNuggetKey();
    // 적중도 축소 오차로 정한 화면 크기까지 같은 패키지를 준다.
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 3);
    CHECK(miss.sink.Bytes().Size() == hit.sink.Bytes().Size() &&
          platform::MemoryEquals(miss.sink.Bytes().Data(), hit.sink.Bytes().Data(),
                                 miss.sink.Bytes().Size()));
    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));

    // 허용 픽셀 오차는 화면 크기만 바꾼다. 비율은 키를 바꾼다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[1].reduction.pixelError = 4.0f;
        return true;
    }));
    CookOut finer(scene.allocator);
    REQUIRE(scene.Cook(processor, finer, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() == key);
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[1].reduction.percentTriangles = 0.4f;
        return true;
    }));
    CookOut fewer(scene.allocator);
    REQUIRE(scene.Cook(processor, fewer, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != key);
}

// complex 충돌 메시의 충돌 LOD가 줄인 LOD면 기준부터 차례로 만든다. 그 메시를 직접 쿠킹한
// 삼각형과 byte가 같다.
TEST(StaticMeshCookReduction_ReferencedMeshChain) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(45, 1));
    const double scales[] = {1.0, 1.0, 1.0};
    REQUIRE(scene.MakeOther(46, Span<const double>(scales, 3)));
    REQUIRE(scene.EditOther([&](StaticMesh& value) noexcept {
        value.lodForCollision = 2;
        return SetReducedLods(scene, value, scene.otherBulk);
    }));
    REQUIRE(scene.SetComplex(scene.otherMesh));
    SceneDependencies dependencies(scene);
    StaticMeshCookProcessor processor;
    CookOut complex(scene.allocator);
    REQUIRE(scene.Cook(processor, complex, nullptr, false, &dependencies));
    Loaded complexLoaded;
    REQUIRE(scene.Load(complex.sink.Bytes(), complexLoaded));

    CookScene direct;
    REQUIRE(direct.ready && MakeReduced(direct, 47));
    REQUIRE(direct.Edit([](StaticMesh& value) noexcept {
        value.lodForCollision = 2;
        // 다른 메시를 만들 때는 라이트맵 UV를 만들지 않는다.
        for (StaticMeshSourceLod& lod : value.sourceLods) {
            lod.build.generateLightmapUVs = false;
        }

        return true;
    }));
    CookOut own(direct.allocator);
    REQUIRE(direct.Cook(processor, own));
    Loaded ownLoaded;
    REQUIRE(direct.Load(own.sink.Bytes(), ownLoaded));

    const StaticMesh* complexMesh = scene.LoadedMesh(complexLoaded);
    const StaticMesh* ownMesh = direct.LoadedMesh(ownLoaded);
    REQUIRE(complexMesh != nullptr && ownMesh != nullptr);
    auto expected = direct.LoadedPackage(ownLoaded)->BulkBytes(ownMesh->cookedCollision.triangles);
    auto actual =
        scene.LoadedPackage(complexLoaded)->BulkBytes(complexMesh->cookedCollision.triangles);
    REQUIRE(expected && actual);
    REQUIRE(!expected.Value().IsEmpty() && expected.Value().Size() == actual.Value().Size());
    CHECK(platform::MemoryEquals(expected.Value().Data(), actual.Value().Data(),
                                 actual.Value().Size()));
}

} // namespace static_mesh_cook_reduction_tests_file
