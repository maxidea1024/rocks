#include "MeshCookNuggetScene.h"
#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <PolyteData/PolytePageView.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshTools/StaticMeshCollisionBuild.h>
#include <Platform/Memory.h>

// 정적 메시 쿠킹의 Polyte 단계 시험이다(Docs/Design/Polyte 3.6절): 만드는 조건, 로드한 데이터,
// 대체 메시, 너겟(적중·verify·손상·입력 변경), 빌드할 때 굽는 변위(9.8절).
using namespace rocks;
namespace static_mesh_cook_polyte_tests_file {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::static_mesh_cook_test::BuildSceneBounds;
using rocks::test::static_mesh_cook_test::CookAndLoad;
using rocks::test::static_mesh_cook_test::CookOut;
using rocks::test::static_mesh_cook_test::CookScene;
using rocks::test::static_mesh_cook_test::Loaded;
using rocks::test::static_mesh_cook_test::SceneDependencies;
using rocks::test::static_mesh_cook_test::SceneMeshDependencies;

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

uint32 Triangles(const StaticMesh& mesh, usize lod = 0) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : mesh.renderData.lods[lod].sections) {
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
    CHECK(polyte.fallbackError > 0.0f && polyte.fallbackError < 5.0f);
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
    CHECK(mesh->polyte.fallbackError == 0.0f);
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

// Voxelize로 쿠킹한 메시를 로드한다. 설정 여섯은 Voxelize일 때만 너겟의 키에 들고, 틀린 값은 진단을
// 남기고 실패한다(Docs/Design/Polyte 10.5절).
TEST(StaticMeshCookPolyte_Voxels) {
    CookScene scene;
    REQUIRE(scene.ready && MakePolyteSphere(scene, 76));
    scene.profile.polyte = true;
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-voxels");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    using Settings = VirtualGeometrySettings;
    const auto change = [&](void (*edit)(Settings&) noexcept) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            edit(value.virtualGeometry);
            return true;
        });
    };
    const auto cook = [&](CookOut& out) noexcept {
        return scene.Cook(processor, out, nuggets.cache.Get());
    };
    void (*const edits[])(Settings&) noexcept = {
        [](Settings& value) noexcept { value.voxelLevel = 1; },
        [](Settings& value) noexcept { value.numRays = 16; },
        [](Settings& value) noexcept { value.separable = true; },
        [](Settings& value) noexcept { value.rayBackUp = 1.0f; },
        [](Settings& value) noexcept { value.voxelNdf = false; },
        [](Settings& value) noexcept { value.voxelOpacity = true; },
    };

    // 다른 값이면 여섯 가운데 무엇을 바꿔도 같은 너겟이다.
    CookOut plain(scene.allocator);
    REQUIRE(cook(plain));
    CHECK(processor.PolyteBuilds() == 1);
    for (const auto edit : edits) {
        REQUIRE(change(edit));
    }

    CookOut unused(scene.allocator);
    REQUIRE(cook(unused));
    CHECK(processor.PolyteBuilds() == 1 && SamePackage(plain, unused));

    REQUIRE(change([](Settings& value) noexcept {
        value.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        value.voxelLevel = 0;
        value.numRays = 32;
        value.separable = false;
        value.rayBackUp = 0.0f;
        value.voxelNdf = true;
        value.voxelOpacity = false;
    }));
    uint64 builds = processor.PolyteBuilds();
    CookOut voxelized(scene.allocator);
    REQUIRE(cook(voxelized));
    CHECK(processor.PolyteBuilds() == ++builds);
    for (const auto edit : edits) {
        REQUIRE(change(edit));
        CookOut out(scene.allocator);
        REQUIRE(cook(out));
        CHECK(processor.PolyteBuilds() == ++builds);
    }

    // 광선 수는 맞춘 값이 키다.
    REQUIRE(change([](Settings& value) noexcept { value.numRays = 9; }));
    CookOut rounded(scene.allocator);
    REQUIRE(cook(rounded));
    CHECK(processor.PolyteBuilds() == builds);

    // 너겟에서 온 것도 로드한 것도 같은 수를 가진다. 대체 메시는 삼각형이다.
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* const mesh = CookAndLoad(scene, processor, out, loaded);
    const Package* const package = scene.LoadedPackage(loaded);
    REQUIRE(mesh != nullptr && package != nullptr);
    CHECK(SamePackage(rounded, out));
    const MeshPolyte& polyte = mesh->polyte;
    REQUIRE(polyte.IsPresent());
    CHECK(polyte.HasVoxels() && polyte.voxelClusterCount < polyte.clusterCount);
    CHECK(polyte.triangleCount == SphereTriangles);
    CHECK(Triangles(*mesh) != 0 && Triangles(*mesh) <= SphereTriangles / 4);
    uint32 bricks = 0;
    for (const BulkDataRef& ref : polyte.pages) {
        Array<uint32> words(scene.allocator);
        REQUIRE(ReadWords(*package, ref, words));
        auto page = PolytePageView::Open(words.View(), polyte.sectionCount);
        REQUIRE(page);
        for (uint32 index = 0; index < page.Value().ClusterCount(); ++index) {
            const PolytePageCluster cluster = page.Value().Cluster(index);
            bricks += cluster.brickCount;
            // voxelNdf는 끄고 voxelOpacity는 켰다.
            CHECK(cluster.brickCount == 0 || (!cluster.voxelRoughness && cluster.voxelCoverage));
        }
    }

    CHECK(bricks != 0 && bricks == polyte.brickCount);

    void (*const breaks[])(Settings&) noexcept = {
        [](Settings& value) noexcept { value.voxelLevel = -1; },
        [](Settings& value) noexcept {
            value.voxelLevel = 1;
            value.numRays = -1;
        },
        [](Settings& value) noexcept {
            value.numRays = 16;
            value.rayBackUp = -1.0f;
        },
        [](Settings& value) noexcept { value.rayBackUp = mesh_source_test::TestInfinity(); },
    };
    for (const auto edit : breaks) {
        REQUIRE(change(edit));
        CookOut failed(scene.allocator);
        CHECK(!cook(failed) && failed.failure.code == AssetDiagnosticCode::InvalidSetting &&
              failed.failure.error == ErrorCode::InvalidArgument);
    }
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

namespace {

constexpr uint32 MapWidth = 32;
constexpr uint32 MapHeight = 16;
// 구의 반지름은 50이고 높이 1을 2 cm 바깥으로 민다.
constexpr float PushMagnitude = 4.0f;
constexpr float PushCenter = 0.5f;
constexpr double PushedRadius = 52.0;

// 고른 높이거나 울퉁불퉁한 높이다. 양쪽 끝의 열이 같아 구의 이음매에서도 값이 이어진다.
bool FillHeights(Array<float>& out, bool bumpy) noexcept {
    for (uint32 y = 0; y < MapHeight; ++y) {
        for (uint32 x = 0; x < MapWidth; ++x) {
            const bool low = bumpy && x != 0 && x + 1 != MapWidth && ((x / 4 + y / 4) & 1) != 0;
            if (!out.TryPushBack(low ? 0.0f : 1.0f)) {
                return false;
            }
        }
    }

    return true;
}

// 높이 텍스처를 쓰는 Polyte 구다. 대체 메시는 자른 계층보다 더 줄이지 않는다.
bool MakeDisplacedSphere(CookScene& scene, uint64 id, bool bumpy) noexcept {
    Array<float> heights(scene.allocator);
    scene.profile.polyte = true;
    return MakePolyteSphere(scene, id) && FillHeights(heights, bumpy) &&
           scene.MakeHeightTexture(id + 100, MapWidth, MapHeight, heights.View()) &&
           scene.Edit([](StaticMesh& value) noexcept {
               value.virtualGeometry.fallbackPercentTriangles = 1.0f;
               value.virtualGeometry.trimRelativeError = 0.02f;
               return true;
           }) &&
           scene.SetDisplacement(0, scene.otherTexture, PushMagnitude, PushCenter);
}

bool Near(double value, double expected, double tolerance) noexcept {
    return value >= expected - tolerance && value <= expected + tolerance;
}

// LOD의 정점 하나에서 가장 먼 x다. 읽을 수 없으면 0이다.
double FarthestX(const Package& package, const StaticMeshRenderLod& lod) noexcept {
    auto bytes = package.BulkBytes(lod.data);
    if (!bytes || lod.vertexCount == 0) {
        return 0.0;
    }

    const auto stride = static_cast<usize>(lod.positions.byteSize / lod.vertexCount);
    double farthest = 0.0;
    for (uint32 vertex = 0; vertex < lod.vertexCount; ++vertex) {
        Vec3 position;
        platform::MemoryCopy(&position,
                             bytes.Value().Data() + lod.positions.offset + usize{vertex} * stride,
                             sizeof(position));
        farthest = position.x > farthest ? position.x : farthest;
    }

    return farthest;
}

usize CountDisplacementWarnings(const CookOut& out, uint32 setting) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == AssetDiagnosticCode::PolyteDisplacement && warning.warning &&
                         warning.setting == setting
                     ? 1
                     : 0;
    }

    return count;
}

} // namespace

// 민 모양이 계층, 대체 메시, 충돌, bounds에 들어간다. 쿠킹한 패키지는 텍스처를 가리키지
// 않는다(가리키면 로드가 실패한다).
TEST(StaticMeshCookPolyte_DisplacesTheMesh) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 66, false));
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    const auto cook = [&](CookOut& out, Loaded& loaded) noexcept -> const StaticMesh* {
        return scene.Cook(processor, out, nullptr, false, &dependencies) &&
                       scene.Load(out.sink.Bytes(), loaded)
                   ? scene.LoadedMesh(loaded)
                   : nullptr;
    };
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = cook(out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(out.warnings.IsEmpty() && dependencies.opens != 0);
    CHECK(Near(mesh->renderData.box.max.x, PushedRadius, 0.1) &&
          Near(mesh->renderData.box.min.z, -PushedRadius, 0.1) &&
          Near(mesh->renderData.sphereRadius, PushedRadius, 0.1));
    // 고르게 밀면 나눌 것이 없고, 대체 메시는 목표 오차로 자른 계층만큼만 남는다.
    CHECK(Triangles(*mesh) <= mesh->polyte.triangleCount);
    const uint32 smoothLeaves = mesh->polyte.triangleCount;
    const uint64 collisionBytes = mesh->cookedCollision.triangles.rawBytes;

    // 울퉁불퉁한 높이는 삼각형을 나누고 충돌도 그 모양이다.
    Array<float> heights(scene.allocator);
    REQUIRE(FillHeights(heights, true) && scene.SetHeights(MapWidth, MapHeight, heights.View()));
    CookOut bumpy(scene.allocator);
    Loaded bumpyLoaded;
    mesh = cook(bumpy, bumpyLoaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(mesh->polyte.triangleCount > SphereTriangles &&
          mesh->polyte.triangleCount > smoothLeaves);
    CHECK(mesh->cookedCollision.triangles.rawBytes > collisionBytes);
    const uint32 fallback = Triangles(*mesh);
    const ContentHash collision = mesh->cookedCollision.triangles.hash;

    // Polyte를 쓰지 않는 프로파일도 같은 모양의 대체 메시와 충돌을 갖는다.
    scene.profile.polyte = false;
    CookOut unsupported(scene.allocator);
    Loaded unsupportedLoaded;
    mesh = cook(unsupported, unsupportedLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && Triangles(*mesh) == fallback);
    CHECK(mesh->cookedCollision.triangles.hash == collision);
    CHECK(Near(mesh->renderData.box.max.x, PushedRadius, 0.1));

    // 메시가 Polyte를 끄면 텍스처를 열지 않고 밀지도 않는다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.enabled = false;
        return true;
    }));
    SceneDependencies unused(scene);
    CookOut plain(scene.allocator);
    Loaded plainLoaded;
    REQUIRE(scene.Cook(processor, plain, nullptr, false, &unused) &&
            scene.Load(plain.sink.Bytes(), plainLoaded));
    mesh = scene.LoadedMesh(plainLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(unused.opens == 0 && !mesh->polyte.IsPresent());
    CHECK(Near(mesh->renderData.box.max.x, 50.0, 0.1));
}

// 쿠킹하지 않고 구한 상자도 민 모양을 담고 쿠킹한 값과 bit까지 같다(BuildStaticMeshBounds).
TEST(StaticMeshCookPolyte_BuildsDisplacedBounds) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 72, true));
    StaticMeshCookProcessor processor;
    for (const bool isPushed : {true, false}) {
        REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.enabled = isPushed;
            return true;
        }));
        SceneDependencies dependencies(scene);
        CookOut out(scene.allocator);
        Loaded loaded;
        REQUIRE(scene.Cook(processor, out, nullptr, false, &dependencies) &&
                scene.Load(out.sink.Bytes(), loaded));
        const StaticMesh* mesh = scene.LoadedMesh(loaded);
        REQUIRE(mesh != nullptr);

        SceneMeshDependencies opener(scene, dependencies);
        auto built = BuildSceneBounds(scene, opener);
        REQUIRE(built);
        const StaticMeshRenderData& data = mesh->renderData;
        CHECK(built.Value().boxMin == data.box.min && built.Value().boxMax == data.box.max);
        CHECK(built.Value().sphereRadius == data.sphereRadius);
        CHECK((built.Value().boxMax.x > 50.5) == isPushed);
    }
}

// 줄여서 만드는 뒤 LOD는 민 대체 메시를 줄이고, 자기 원본을 가진 LOD는 밀지 않는다. 장치가 없는
// 프로파일의 bounds와 충돌도 같다.
TEST(StaticMeshCookPolyte_DisplacedLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 70, false));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod reduced(scene.allocator);
        reduced.hasSource = false;
        reduced.reduction.percentTriangles = 0.5f;
        StaticMeshSourceLod own(scene.allocator);
        MeshSource sphere(scene.allocator);
        own.hasSource = true;
        return mesh_tools_test::BuildUvSphere(sphere, 50.0f, 24, 12) &&
               sphere.Store(scene.sourceBulk, scene.names, own.source).IsOk() &&
               value.sourceLods.TryPushBack(Move(reduced)).IsOk() &&
               value.sourceLods.TryPushBack(Move(own)).IsOk();
    }));
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(scene.Cook(processor, out, nullptr, false, &dependencies) &&
            scene.Load(out.sink.Bytes(), loaded));
    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE(mesh != nullptr && package != nullptr && mesh->renderData.lods.Size() == 3);
    CHECK(Near(FarthestX(*package, mesh->renderData.lods[0]), PushedRadius, 0.5));
    CHECK(Near(FarthestX(*package, mesh->renderData.lods[1]), PushedRadius, 0.5));
    CHECK(Near(FarthestX(*package, mesh->renderData.lods[2]), 50.0, 0.1));
    CHECK(Triangles(*mesh, 1) <= Triangles(*mesh) / 2 + 1);
    const ContentHash collision = mesh->cookedCollision.triangles.hash;

    scene.profile.graphicsBackends.Clear();
    CookOut server(scene.allocator);
    Loaded serverLoaded;
    REQUIRE(scene.Cook(processor, server, nullptr, false, &dependencies) &&
            scene.Load(server.sink.Bytes(), serverLoaded));
    mesh = scene.LoadedMesh(serverLoaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    CHECK(!mesh->polyte.IsPresent() && mesh->renderData.lods[0].data.IsEmpty() &&
          mesh->renderData.lods[0].positions.byteSize == 0);
    CHECK(Near(mesh->renderData.box.max.x, PushedRadius, 0.1));
    CHECK(mesh->cookedCollision.triangles.hash == collision);
}

namespace {

// 충돌 삼각형이 쿠킹한 렌더 LOD의 것과 bit까지 같은지다.
bool MatchesCookedLod(CookScene& scene, const StaticMeshCollisionBuild& built,
                      const Package& package, const StaticMeshRenderLod& lod) noexcept {
    auto bytes = package.BulkBytes(lod.data);
    Array<Vec3d> vertices(scene.allocator);
    Array<uint32> indices(scene.allocator);
    if (!built.triangles || !bytes ||
        !ExtractStaticMeshCollisionTriangles(lod, bytes.Value(), vertices, indices)) {
        return false;
    }

    const TriangleMeshData& mesh = *built.triangles;
    bool same = !vertices.IsEmpty() && mesh.vertices.Size() == vertices.Size() &&
                mesh.indices.Size() == indices.Size();
    for (usize index = 0; same && index < vertices.Size(); ++index) {
        same = mesh.vertices[index] == vertices[index];
    }

    for (usize index = 0; same && index < indices.Size(); ++index) {
        same = mesh.indices[index] == indices[index];
    }

    return same;
}

} // namespace

// 쿠킹 중에 만드는 충돌 소스(휘는 메시의 충돌)는 쿠킹한 메시와 정점과 삼각형의 순서까지 같다. 배포
// 빌드가 메시의 모서리 UV를 삼각형 번호로 찾기 때문이다. 상자는 충돌 LOD와 관계없이 쿠킹한 상자다.
// 미는 메시면 줄여서 만드는 충돌 LOD는 민 대체 메시를 줄이고, 자기 원본을 가진 충돌 LOD는 밀지
// 않는다. 높이 그림의 경고는 메시를 쿠킹할 때만 나온다.
TEST(StaticMeshCookPolyte_BuildsCookedCollision) {
    for (const bool isPushed : {true, false}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeDisplacedSphere(scene, 73, true));
        REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
            value.srgb = 1;
            return true;
        }));
        REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.enabled = isPushed;
            // 라이트맵 UV의 이음매가 뒤 LOD의 축소를 바꾼다.
            value.sourceLods[0].build.generateLightmapUVs = true;
            StaticMeshSourceLod reduced(scene.allocator);
            reduced.hasSource = false;
            reduced.reduction.percentTriangles = 0.5f;
            StaticMeshSourceLod own(scene.allocator);
            MeshSource sphere(scene.allocator);
            own.hasSource = true;
            return mesh_tools_test::BuildUvSphere(sphere, 50.0f, 24, 12) &&
                   sphere.Store(scene.sourceBulk, scene.names, own.source).IsOk() &&
                   value.sourceLods.TryPushBack(Move(reduced)).IsOk() &&
                   value.sourceLods.TryPushBack(Move(own)).IsOk();
        }));
        StaticMeshCookProcessor processor;
        SceneDependencies dependencies(scene);
        CookOut out(scene.allocator);
        Loaded loaded;
        REQUIRE(scene.Cook(processor, out, nullptr, false, &dependencies) &&
                scene.Load(out.sink.Bytes(), loaded));
        const StaticMesh* mesh = scene.LoadedMesh(loaded);
        const Package* package = scene.LoadedPackage(loaded);
        REQUIRE(mesh != nullptr && package != nullptr && mesh->renderData.lods.Size() == 3);
        CHECK(CountDisplacementWarnings(out, 1) == (isPushed ? 1u : 0u));
        SceneMeshDependencies opener(scene, dependencies);
        for (const int32 lod : {0, 1, 2}) {
            REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
                value.lodForCollision = lod;
                return true;
            }));
            CookOut level(scene.allocator);
            CookContext context = scene.MakeContext(level, &opener);
            StaticMeshCollisionBuild built(scene.allocator);
            REQUIRE(BuildStaticMeshCollision(context, scene.asset, built));
            CHECK(level.warnings.IsEmpty());
            const StaticMeshRenderData& data = mesh->renderData;
            CHECK(built.box.min == data.box.min && built.box.max == data.box.max);
            CHECK(built.sphereRadius == data.sphereRadius);
            CHECK((built.box.max.x > 50.5) == isPushed);
            CHECK(MatchesCookedLod(scene, built, *package, data.lods[static_cast<usize>(lod)]));
        }
    }
}

// 다른 메시의 복잡 충돌로 쓰는 미는 메시도 자기를 쿠킹할 때와 같은 민 모양이다(UE도 그 메시의 렌더
// 데이터를 쓴다). 그 높이 그림이 바뀌면 쓰는 메시도 다시 만든다. 틀린 높이 그림은 미는 메시를
// 가리키며 실패한다.
TEST(StaticMeshCookPolyte_ComplexCollisionUsesTheDisplacedShape) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 74, true));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-displaced-complex");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    const auto collision = [&](CookOut& out) noexcept {
        Loaded loaded;
        if (!scene.Cook(processor, out, nuggets.cache.Get(), false, &dependencies) ||
            !scene.Load(out.sink.Bytes(), loaded)) {
            return ContentHash{};
        }

        const StaticMesh* mesh = scene.LoadedMesh(loaded);
        return mesh != nullptr ? mesh->cookedCollision.triangles.hash : ContentHash{};
    };
    CookOut own(scene.allocator);
    const ContentHash expected = collision(own);
    REQUIRE(expected != ContentHash{});

    // 같은 구와 높이 그림을 가진 형제 메시를 만들고, 이 메시는 밀지 않으면서 형제를 복잡 충돌로
    // 쓴다.
    const ObjectHandle sibling = scene.MakeSibling(1.0);
    REQUIRE(!sibling.IsNull());
    VirtualGeometrySettings settings;
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        settings = value.virtualGeometry;
        value.virtualGeometry.enabled = false;
        return true;
    }));
    {
        MeshSource sphere(scene.allocator);
        auto borrowed = scene.editor->ResolveForWrite<StaticMesh>(scene.EditorAccess(), sibling);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        StaticMesh& other = *value.Value();
        REQUIRE(scene.editor->AddElement(scene.EditorAccess(), sibling, other.displacementMaps));
        REQUIRE((mesh_tools_test::BuildUvSphere(sphere, 50.0f, Segments, Rings) &&
                 sphere.Store(scene.sourceBulk, scene.names, other.sourceLods[0].source)));
        other.virtualGeometry = settings;
        other.displacementMaps[0].magnitude = PushMagnitude;
        other.displacementMaps[0].center = PushCenter;
        REQUIRE(scene.editor->SetElementReference(
            scene.EditorAccess(), sibling, other.displacementMaps, 0,
            other.displacementMaps[0].texture, scene.otherTexture));
    }

    CookOut plain(scene.allocator);
    const ContentHash flat = collision(plain);
    CHECK(flat != ContentHash{} && flat != expected);
    REQUIRE(scene.SetComplex(sibling));
    CookOut complex(scene.allocator);
    CHECK(collision(complex) == expected);

    Array<float> heights(scene.allocator);
    REQUIRE(FillHeights(heights, false) && scene.SetHeights(MapWidth, MapHeight, heights.View()));
    CookOut smooth(scene.allocator);
    const ContentHash changed = collision(smooth);
    CHECK(changed != ContentHash{} && changed != expected && changed != flat);

    REQUIRE(scene.SetHeights(0, 0, {}));
    CookOut failed(scene.allocator);
    CHECK(!scene.Cook(processor, failed, nullptr, false, &dependencies));
    CHECK(failed.failure.code == AssetDiagnosticCode::InvalidSource &&
          failed.failure.related == scene.otherAsset);
}

// 높이 원본, 주소 방식, 크기와 중심이 바뀌면 다시 만든다. 그 밖에는 적중하고 결과가 같다.
TEST(StaticMeshCookPolyte_DisplacementNuggets) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 67, true));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-displacement");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    const auto cook = [&](CookOut& out) noexcept {
        return scene.Cook(processor, out, nuggets.cache.Get(), false, &dependencies).IsOk();
    };
    CookOut first(scene.allocator);
    REQUIRE(cook(first));
    uint64 lodBuilds = processor.Builds();
    CookOut second(scene.allocator);
    REQUIRE(cook(second));
    CHECK(processor.PolyteBuilds() == 1 && processor.Builds() == lodBuilds &&
          SamePackage(first, second));
    // 둘 다 있을 때 다시 만들어도 같다.
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true, &dependencies));
    CHECK(processor.PolyteBuilds() == 2 && SamePackage(first, verified));
    lodBuilds = processor.Builds();

    const auto rebuilds = [&](uint64 builds) noexcept {
        CookOut changed(scene.allocator);
        // 충돌 삼각형이 민 모양이라 LOD 너겟도 다시 만든다.
        return cook(changed) && processor.PolyteBuilds() == builds &&
               processor.Builds() == ++lodBuilds && !SamePackage(first, changed);
    };
    REQUIRE(scene.SetDisplacement(0, scene.otherTexture, PushMagnitude * 0.5f, PushCenter));
    CHECK(rebuilds(3));
    REQUIRE(scene.SetDisplacement(0, scene.otherTexture, PushMagnitude, 0.0f));
    CHECK(rebuilds(4));
    REQUIRE(scene.SetDisplacement(0, scene.otherTexture, PushMagnitude, PushCenter));
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.addressY = TextureAddress::Mirror;
        return true;
    }));
    CHECK(rebuilds(5));
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        // 양쪽 끝의 열이 같아 Mirror로는 모양이 바뀌지 않는다. Border는 끝에서 0과 섞는다.
        value.addressX = TextureAddress::Border;
        value.addressY = TextureAddress::Wrap;
        return true;
    }));
    CHECK(rebuilds(6));
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.addressX = TextureAddress::Wrap;
        return true;
    }));
    const auto useChannel = [&](int32 channel) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.displacementUvChannel = channel;
            return true;
        });
    };
    // 채널 1은 만든 라이트맵 UV다.
    REQUIRE(useChannel(1));
    CHECK(rebuilds(7));
    REQUIRE(useChannel(0));
    Array<float> flat(scene.allocator);
    REQUIRE(FillHeights(flat, false) && scene.SetHeights(MapWidth, MapHeight, flat.View()));
    CHECK(rebuilds(8));

    // 크기가 0이면 밀지 않는 메시다.
    REQUIRE(scene.SetDisplacement(0, scene.otherTexture, 0.0f, PushCenter));
    CHECK(rebuilds(9));
    REQUIRE(scene.SetDisplacement(0, ObjectHandle{}, PushMagnitude, PushCenter));
    CookOut empty(scene.allocator);
    REQUIRE(cook(empty));
    CHECK(processor.PolyteBuilds() == 9 && processor.Builds() == lodBuilds);
}

// 경고는 너겟이 적중해도 나온다. 목표 오차가 없으면 밀지 않는다.
TEST(StaticMeshCookPolyte_DisplacementWarnings) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 68, false));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-displacement-warnings");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.srgb = 1;
        return true;
    }));
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    for (uint32 pass = 0; pass < 2; ++pass) {
        CookOut out(scene.allocator);
        REQUIRE(scene.Cook(processor, out, nuggets.cache.Get(), false, &dependencies));
        CHECK(processor.PolyteBuilds() == 1 && out.warnings.Size() == 1 &&
              CountDisplacementWarnings(out, 1) == 1);
    }

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.trimRelativeError = 0.0f;
        return true;
    }));
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(scene.Cook(processor, out, nuggets.cache.Get(), false, &dependencies) &&
            scene.Load(out.sink.Bytes(), loaded));
    const StaticMesh* mesh = scene.LoadedMesh(loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(out.warnings.Size() == 1 && CountDisplacementWarnings(out, 0) == 1);
    CHECK(Near(mesh->renderData.box.max.x, 50.0, 0.1));
}

// Polyte에 담을 수 없는 메시는 밀지 않은 모양으로 남고 그것도 경고한다.
TEST(StaticMeshCookPolyte_DisplacementIsLostWithThePolyte) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 71, false));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(1.0e13, 1.0e13, 1.0e13);
        return true;
    }));
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    CookOut out(scene.allocator);
    REQUIRE(scene.Cook(processor, out, nullptr, false, &dependencies));
    usize tooLarge = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        tooLarge += warning.code == AssetDiagnosticCode::PolyteTooLarge ? 1 : 0;
    }

    CHECK(tooLarge == 1 && CountDisplacementWarnings(out, 3) == 1);
}

// 열 수 없는 텍스처, 원본이 없거나 2D가 아닌 텍스처, 없는 UV 채널, 유한하지 않은 값은 실패한다.
TEST(StaticMeshCookPolyte_DisplacementFailures) {
    CookScene scene;
    REQUIRE(scene.ready && MakeDisplacedSphere(scene, 69, false));
    StaticMeshCookProcessor processor;
    SceneDependencies dependencies(scene);
    const auto fails = [&](AssetDiagnosticCode code, AssetId related,
                           CookDependencyOpener* opener) noexcept {
        CookOut out(scene.allocator);
        return !scene.Cook(processor, out, nullptr, false, opener) && out.failure.code == code &&
               out.failure.related == related;
    };
    CHECK(fails(AssetDiagnosticCode::MissingDependency, scene.otherAsset, nullptr));

    const auto useChannel = [&](int32 channel) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.displacementUvChannel = channel;
            return true;
        });
    };
    for (const int32 channel : {-1, 7}) {
        REQUIRE(useChannel(channel));
        CHECK(fails(AssetDiagnosticCode::InvalidSetting, AssetId{}, &dependencies));
    }

    REQUIRE(useChannel(0));
    REQUIRE(scene.SetDisplacement(0, scene.otherTexture, mesh_source_test::TestInfinity(), 0.0f));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, AssetId{}, &dependencies));
    REQUIRE(scene.SetDisplacement(0, scene.otherTexture, PushMagnitude, PushCenter));
    const auto useSlices = [&](uint32 slices) noexcept {
        return scene.EditTexture([&](Texture2D& value) noexcept {
            value.source.numSlices = slices;
            return true;
        });
    };
    REQUIRE(useSlices(6));
    CHECK(fails(AssetDiagnosticCode::InvalidSource, scene.otherAsset, &dependencies));
    REQUIRE(useSlices(1));
    // 원본이 적힌 크기보다 짧다.
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.source.sizeY = MapHeight + 1;
        return true;
    }));
    CHECK(fails(AssetDiagnosticCode::InvalidSource, scene.otherAsset, &dependencies));
    REQUIRE(scene.SetHeights(0, 0, {}));
    CHECK(fails(AssetDiagnosticCode::InvalidSource, scene.otherAsset, &dependencies));
}

} // namespace static_mesh_cook_polyte_tests_file
