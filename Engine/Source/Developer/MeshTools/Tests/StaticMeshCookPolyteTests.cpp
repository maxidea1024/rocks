#include "MeshCookNuggetScene.h"
#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetNugget/NuggetScc.h>
#include <PolyteData/PolytePageView.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Platform/Memory.h>

// 정적 메시 쿠킹의 Polyte 단계 시험이다(Docs/Design/Polyte 3.6절): 만드는 조건, 로드한 데이터,
// 대체 메시, 너겟(적중·verify·손상·입력 변경).
using namespace rocks;
namespace static_mesh_cook_polyte_tests_file {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::static_mesh_cook_test::CookAndLoad;
using rocks::test::static_mesh_cook_test::CookOut;
using rocks::test::static_mesh_cook_test::CookScene;
using rocks::test::static_mesh_cook_test::Loaded;

namespace {

constexpr uint32 Segments = 96;
constexpr uint32 Rings = 48;
constexpr uint32 SphereTriangles = Segments * (Rings - 1) * 2;

// Polyte를 켠 구 하나다. 대체 메시는 원본의 1/4이다.
bool MakePolyteSphere(CookScene& scene, uint64 id) noexcept {
    return scene.Make(id) && scene.Edit([&](StaticMesh& value) noexcept {
        MeshSource sphere(scene.allocator);
        value.virtualGeometry.enabled = true;
        value.virtualGeometry.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
        value.virtualGeometry.fallbackPercentTriangles = 0.25f;
        return mesh_tools_test::BuildUvSphere(sphere, 50.0f, Segments, Rings) &&
               sphere.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    });
}

uint32 Triangles(const StaticMesh& mesh) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : mesh.renderData.lods[0].sections) {
        count += section.triangleCount;
    }

    return count;
}

bool SamePackage(const CookOut& left, const CookOut& right) noexcept {
    const Span<const uint8> a = left.sink.Bytes();
    const Span<const uint8> b = right.sink.Bytes();
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

bool ReadWords(const Package& package, const BulkDataRef& ref, Array<uint32>& out) noexcept {
    auto bytes = package.BulkBytes(ref);
    if (!bytes || bytes.Value().Size() % sizeof(uint32) != 0 ||
        !out.TryResize(bytes.Value().Size() / sizeof(uint32))) {
        return false;
    }

    platform::MemoryCopy(out.Data(), bytes.Value().Data(), bytes.Value().Size());
    return true;
}

} // namespace

// 프로파일과 메시가 모두 켜고 장치가 있어야 만든다.
TEST(StaticMeshCookPolyte_Conditions) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 61));
    StaticMeshCookProcessor processor;
    CookOut off(scene.allocator);
    Loaded offLoaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, off, offLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && processor.PolyteBuilds() == 0);
    CHECK(Triangles(*mesh) == SphereTriangles);

    scene.profile.polyte = true;
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.enabled = false;
        return true;
    }));
    CookOut disabled(scene.allocator);
    Loaded disabledLoaded;
    mesh = CookAndLoad(scene, processor, disabled, disabledLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && processor.PolyteBuilds() == 0);

    CookScene server("");
    REQUIRE(server.ready && MakePolyteSphere(server, 62));
    server.profile.polyte = true;
    CookOut headless(server.allocator);
    Loaded headlessLoaded;
    mesh = CookAndLoad(server, processor, headless, headlessLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && processor.PolyteBuilds() == 0);
}

// 쿠킹한 표와 page를 로드한 패키지에서 읽는다. LOD 0은 줄인 대체 메시이고 bounds와 충돌은 원래 LOD
// 0의 것이다.
TEST(StaticMeshCookPolyte_LoadsTheCookedData) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 63));
    StaticMeshCookProcessor processor;
    CookOut plain(scene.allocator);
    Loaded plainLoaded;
    const StaticMesh* before = CookAndLoad(scene, processor, plain, plainLoaded);
    REQUIRE(before != nullptr);
    const Box<double> box = before->renderData.box;
    const uint64 collisionBytes = before->cookedCollision.triangles.rawBytes;

    scene.profile.polyte = true;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(mesh != nullptr && package != nullptr);
    CHECK(out.warnings.IsEmpty() && scene.EditorUntouched());
    CHECK(scene.Edit([](StaticMesh& value) noexcept { return !value.polyte.IsPresent(); }));

    const MeshPolyte& polyte = mesh->polyte;
    REQUIRE(polyte.IsPresent());
    CHECK(polyte.triangleCount == SphereTriangles && polyte.sectionCount == 1);
    // 원본 UV와 만든 lightmap UV다.
    CHECK(polyte.texCoordChannels == 2 && polyte.tangentBits == 0);
    // 반지름 50인 구의 넓이를 단위 정사각형 UV가 덮으므로 약 177이다. 없는 채널은 0이다.
    REQUIRE(polyte.uvDensities.Size() == 4);
    CHECK(polyte.uvDensities[0] > 170.0f && polyte.uvDensities[0] < 185.0f);
    CHECK(polyte.uvDensities[1] > 0.0f);
    CHECK(polyte.uvDensities[2] == 0.0f && polyte.uvDensities[3] == 0.0f);
    Array<uint32> tableWords(scene.allocator);
    REQUIRE(ReadWords(*package, polyte.tables, tableWords));
    auto tables = PolyteTablesView::Open(tableWords.View(), polyte.TableCounts());
    REQUIRE(tables);
    uint32 clusters = 0;
    for (usize index = 0; index < polyte.pages.Size(); ++index) {
        Array<uint32> words(scene.allocator);
        REQUIRE(ReadWords(*package, polyte.pages[index], words));
        auto page = PolytePageView::Open(words.View(), polyte.sectionCount);
        REQUIRE(page);
        CHECK(page.Value().ClusterCount() ==
              tables.Value().Page(static_cast<uint32>(index)).clusterCount);
        clusters += page.Value().ClusterCount();
    }

    CHECK(clusters == polyte.clusterCount);
    const uint32 fallback = Triangles(*mesh);
    CHECK(fallback <= SphereTriangles / 4 && fallback >= SphereTriangles / 5);
    CHECK(mesh->renderData.lods[0].sections.Size() == 1 &&
          mesh->renderData.lods[0].screenSize == before->renderData.lods[0].screenSize);
    CHECK(mesh->renderData.box.min.x == box.min.x && mesh->renderData.box.max.z == box.max.z);
    CHECK(mesh->cookedCollision.triangles.rawBytes == collisionBytes);

    // 줄이지 않는 설정이면 LOD 0도 원본이다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.fallbackPercentTriangles = 1.0f;
        return true;
    }));
    CookOut whole(scene.allocator);
    Loaded wholeLoaded;
    mesh = CookAndLoad(scene, processor, whole, wholeLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->polyte.IsPresent() && Triangles(*mesh) == SphereTriangles);
}

// Polyte는 렌더 데이터와 다른 너겟이다. Polyte 설정만 바꾸면 LOD 너겟은 적중하고, 이때 LOD 0을 다시
// 빌드해도 결과가 같다.
TEST(StaticMeshCookPolyte_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 64));
    scene.profile.polyte = true;
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-polyte");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 1);
    const uint64 lodBuilds = processor.Builds();
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 1 && processor.Builds() == lodBuilds);
    CHECK(SamePackage(first, second));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true));
    CHECK(processor.PolyteBuilds() == 2 && SamePackage(first, verified));

    const auto usePercent = [&](float percent) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.fallbackPercentTriangles = percent;
            return true;
        });
    };
    REQUIRE(usePercent(0.5f));
    const uint64 before = processor.Builds();
    CookOut changed(scene.allocator);
    REQUIRE(scene.Cook(processor, changed, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 3 && processor.Builds() == before);
    CHECK(!SamePackage(first, changed));
    CookOut fresh(scene.allocator);
    REQUIRE(scene.Cook(processor, fresh));
    CHECK(SamePackage(changed, fresh));
    REQUIRE(usePercent(0.25f));
    CookOut back(scene.allocator);
    REQUIRE(scene.Cook(processor, back, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == 4 && SamePackage(first, back));
}

// 섹션 정보와 머티리얼 슬롯은 대체 메시에도 남는다.
TEST(StaticMeshCookPolyte_FallbackKeepsSectionInfo) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 65));
    scene.profile.polyte = true;
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.materialIndex = 1;
        entry.info.castShadow = false;
        entry.info.forceOpaque = true;
        return scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
                   .IsOk() &&
               value.sectionInfo.TryPushBack(entry).IsOk();
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    const MeshRenderSection& section = mesh->renderData.lods[0].sections[0];
    CHECK(section.materialIndex == 1 && !section.castShadow && section.forceOpaque);
}

} // namespace static_mesh_cook_polyte_tests_file
