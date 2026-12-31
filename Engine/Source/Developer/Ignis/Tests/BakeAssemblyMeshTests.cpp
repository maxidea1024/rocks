// 조립 메시의 굽기 추출 시험이다(Docs/Design/Ignis 14.8.9절 — IG3f): 부품까지 펼친 모양, 라이트맵
// 없음과 IGN046, 빈 바탕, 틀린 부품, 간직한 추출, 쥐거나 없는 파일, 휘는 메시와 ISM과 하늘, bounds
// 확장. 편집기의 판정은 IgnisValidityAssemblyTests.cpp에 있다.
#include "../Private/Extract/Cache/ExtractMadeCounts.h"
#include "ExtractBothWays.h"
#include "IgnisAssemblyMeshFixture.h"
#include "IgnisMaterialExtractFixture.h"
#include "IgnisSkyCaptureFixture.h"
#include "IgnisSplineMeshFixture.h"
#include "SavedAssetFixture.h"

#include <Base/InitializerList.h>
#include <World/Primitives/LightmapType.h>

using namespace rocks;
namespace bake_assembly_mesh_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using bake_extract::ExtractMadeCounts;

namespace {

constexpr AssetId SizeMaterial = TestMaterialId(500);
constexpr AssetId GlowId = TestMaterialId(501);
constexpr LinearColor WallGlow(3.0f, 2.0f, 1.0f, 1.0f);
constexpr uint64 BuildFailed = 2;
constexpr float BentTolerance = 1.0e-2f;

// ShortBlock이 조립 메시를 쓰는 Cornell box다.
struct AssemblyScene : Fixture {
    explicit AssemblyScene(const AssemblyMeshSpec& spec = {}) noexcept {
        ready = ready && Build() && MakeAssemblyMesh(*this, assets, spec) &&
                UseMesh(*this, CornellPart::ShortBlock, assets.root);
    }

    bool Remakes(const ExtractMadeCounts& expected) noexcept {
        return RemakesOnly(GetWorld(), Options(), cache, expected);
    }

    AssemblyMeshAssets assets;
};

// 파일로 저장해 닫아 둔 조립 메시를 쓰는 Cornell box다. 조립 메시와 부품만 닫아 둔다.
struct SavedAssemblyScene : SavedAssetFixture {
    explicit SavedAssemblyScene(const char* tag, const AssemblyMeshSpec& spec = {}) noexcept
        : SavedAssetFixture(tag) {
        ready = ready && fixture.Build() && MakeAssemblyMesh(fixture, assets, spec) &&
                UseMesh(fixture, CornellPart::ShortBlock, assets.root);
        const AssetId files[] = {assets.root, assets.part, assets.height};
        ready = ready && Store(Span<const AssetId>(files, spec.displacedPart ? 3 : 2));
    }

    // name의 파일을 다른 프로그램이 쥔 것처럼 한다. 비면 놓는다.
    void Hold(const char* fileName) noexcept {
        MemoryFaults& faults = fixture.project.files.faults;
        faults.openRead = fileName != nullptr ? MemoryBusy : platform::FileStatus{};
        faults.readSuffix = fileName;
    }

    // 간직한 것을 쓴 추출이 처음부터 한 추출과 같다.
    bool Extract(BakeExtractResult& out) noexcept {
        return MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, out);
    }

    AssemblyMeshAssets assets;
};

const BakeInstance* BlockOf(Fixture& fixture, const BakeExtractResult& result) noexcept {
    return FindInstance(result, fixture.PartKey(CornellPart::ShortBlock));
}

bool HasAssemblyWarning(const BakeExtractResult& result, const LightBakeKey& object) noexcept {
    return CountCode(result, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 1 &&
           HasDiagnostic(result, IgnisDiagnosticCode::AssemblyWithoutLightmap, 0,
                         IgnisDiagnosticSeverity::Warning, object);
}

ComponentBounds Union(const Vec3d& low, const Vec3d& high) noexcept {
    ComponentBounds bounds;
    bounds.origin = (low + high) * 0.5;
    bounds.boxExtent = (high - low) * 0.5;
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

bool SetExtension(Fixture& fixture, AssetId mesh, double size) noexcept {
    return EditAsset<StaticMesh>(fixture, mesh, [size](StaticMesh& value) noexcept {
        value.positiveBoundsExtension = Vec3d(size, 0.0, 0.0);
        value.negativeBoundsExtension = Vec3d(0.0, size * 0.5, 0.0);
    });
}

bool StopDisplacing(Fixture& fixture, AssetId mesh) noexcept {
    auto target = MainObject(fixture.set, mesh);
    if (!target) {
        return false;
    }

    ObjectRegistry& registry = fixture.set.Registry();
    bool isCleared = false;
    return EditAsset<StaticMesh>(fixture, mesh,
                                 [&](StaticMesh& value) noexcept {
                                     isCleared =
                                         registry
                                             .ClearElements(fixture.set.Access(), target.Value(),
                                                            value.displacementMaps)
                                             .IsOk();
                                 }) &&
           isCleared;
}

} // namespace

// 부품까지 펼친 메시 하나다. 라이트맵은 할당하지 않고 볼륨 라이트맵을 받는다. 다른 물체는 그대로다.
TEST(BakeAssemblyMesh_ExpandsParts) {
    Fixture plain;
    REQUIRE((plain.ready && plain.Build()));
    BakeExtractResult before;
    REQUIRE(plain.Extract(before).IsOk());

    AssemblyScene scene;
    REQUIRE(scene.ready);
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    const BakeInstance* block = BlockOf(scene, result);
    REQUIRE(block != nullptr);
    CHECK(InstanceCount(result, block->key) == 1);
    CHECK(block->allocation == BakeNoAllocation);
    CHECK(HasFlag(*block, BakeInstanceFlags::ForceVolumetric));
    CHECK(!HasFlag(*block, BakeInstanceFlags::OccluderOnly));
    const BakeMesh& mesh = result.scene.meshes[block->mesh];
    CHECK((mesh.asset == scene.assets.root && mesh.lod == 0));
    CHECK(TriangleCount(&mesh) == CubeTriangles * 2);
    CHECK((mesh.lightmapUvs.IsEmpty() && !mesh.uv0.IsEmpty()));
    float right = 0.0f;
    for (const Vec3& position : mesh.positions) {
        right = math::Max(right, position.x);
    }

    CHECK(Near(right, static_cast<float>(AssemblyPartPlace.x) + 0.5f));
    CHECK(HasAssemblyWarning(result, block->key));
    // 부품은 물체가 아니라 장면의 메시로 들지 않는다.
    CHECK(FindMesh(result, scene.assets.part) == nullptr);
    CHECK(result.scene.meshes.Size() == 2);
    CHECK(result.scene.allocations.Size() + 1 == before.scene.allocations.Size());
    CHECK(result.diagnostics.Size() == before.diagnostics.Size() + 1);
}

// IGN046은 메시마다 한 번이고 object는 키가 가장 작은 컴포넌트다. 라이트맵을 원하지 않는 물체만
// 쓰면 내지 않는다.
TEST(BakeAssemblyMesh_WarnsOncePerMesh) {
    AssemblyScene scene;
    REQUIRE(scene.ready);
    REQUIRE(UseMesh(scene, CornellPart::TallBlock, scene.assets.root));
    const LightBakeKey shortKey = scene.PartKey(CornellPart::ShortBlock);
    const LightBakeKey tallKey = scene.PartKey(CornellPart::TallBlock);
    const bool isShortFirst = LightBakeKeyLess(shortKey, tallKey);
    const CornellPart firstPart = isShortFirst ? CornellPart::ShortBlock : CornellPart::TallBlock;
    const CornellPart lastPart = isShortFirst ? CornellPart::TallBlock : CornellPart::ShortBlock;
    const auto forceVolume = [&](CornellPart part) noexcept {
        return scene.EditPart(part, [](StaticMeshComponent& mesh) noexcept {
            mesh.SetLightmapType(LightmapType::ForceVolumetric);
        });
    };
    {
        BakeExtractResult result;
        REQUIRE(scene.Extract(result).IsOk());
        CHECK(HasAssemblyWarning(result, scene.PartKey(firstPart)));
    }

    REQUIRE(forceVolume(firstPart));
    {
        BakeExtractResult result;
        REQUIRE(scene.Extract(result).IsOk());
        CHECK(HasAssemblyWarning(result, scene.PartKey(lastPart)));
    }

    // ISM은 라이트맵을 받지 않는다.
    REQUIRE(forceVolume(lastPart));
    const Transform one[] = {Transform(Quatd::Identity(), Vec3d(), Vec3d::One())};
    const ObjectHandle ism =
        scene.SpawnIsm(scene.scene.level, IsmPlace, one, ComponentMobility::Static, Vec3d::One(),
                       scene.assets.root);
    REQUIRE(!ism.IsNull());
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    CHECK(CountCode(result, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 0);
    const BakeInstance* instance = FindInstance(result, scene.KeyOf(ism));
    REQUIRE(instance != nullptr);
    CHECK(TriangleCount(&result.scene.meshes[instance->mesh]) == CubeTriangles * 2);
}

// 굽기 집합 밖의 조립 메시는 가리기만 하고 진단이 없다.
TEST(BakeAssemblyMesh_OutsideBuildSet) {
    AssemblyScene scene;
    REQUIRE(scene.ready);
    auto other = scene.GetWorld().CreateLevel("Other");
    REQUIRE(static_cast<bool>(other));
    BakeExtractResult result;
    REQUIRE(scene.Extract(result, Span<const ObjectHandle>(&other.Value(), 1)).IsOk());
    const BakeInstance* block = BlockOf(scene, result);
    REQUIRE(block != nullptr);
    CHECK(HasFlag(*block, BakeInstanceFlags::OccluderOnly));
    CHECK(TriangleCount(&result.scene.meshes[block->mesh]) == CubeTriangles * 2);
    CHECK(CountCode(result, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 0);
}

// 라이트맵 해상도가 틀려도 받지 않으므로 막지 않는다.
TEST(BakeAssemblyMesh_IgnoresResolution) {
    AssemblyScene scene;
    REQUIRE(scene.ready);
    for (const int32 resolution :
         {ZeroResolution, SmallResolution, NegativeResolution, HugeResolution}) {
        REQUIRE(scene.OverrideResolution(CornellPart::ShortBlock, resolution));
        BakeExtractResult result;
        REQUIRE(scene.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvMissing) == 0);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapResolutionOutOfRange) == 0);
        CHECK(BlockOf(scene, result) != nullptr);
    }
}

// 바탕이 비어도 부품이 있으면 굽는다. 원본도 붙임도 없는 메시는 말없이 빠진다.
TEST(BakeAssemblyMesh_EmptyBase) {
    AssemblyMeshSpec spec;
    spec.baseLods = 0;
    AssemblyScene scene(spec);
    REQUIRE(scene.ready);
    BakeTestMeshSpec empty;
    empty.path = "/Game/Ignis/Nothing";
    empty.variant = 1;
    empty.sourceLods = 0;
    auto nothing = MakeBakeTestMesh(scene.set, Seed, empty);
    REQUIRE(static_cast<bool>(nothing));
    REQUIRE(UseMesh(scene, CornellPart::TallBlock, nothing.Value()));
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    const BakeInstance* block = BlockOf(scene, result);
    REQUIRE(block != nullptr);
    CHECK(TriangleCount(&result.scene.meshes[block->mesh]) == CubeTriangles);
    CHECK(FindInstance(result, scene.PartKey(CornellPart::TallBlock)) == nullptr);
    CHECK(CountCode(result, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 1);
}

// 원본이 없는 부품이 있으면 부품을 빼고 굽지 않고 막는다. 부품을 고치면 풀린다.
TEST(BakeAssemblyMesh_BrokenPartBlocks) {
    AssemblyMeshSpec spec;
    spec.emptyPart = true;
    AssemblyScene scene(spec);
    REQUIRE(scene.ready);
    BakeExtractResult broken;
    REQUIRE(scene.Extract(broken).IsOk());
    CHECK((broken.status == BakeExtractStatus::Blocked && !broken.hasPassingFailure));
    CHECK(CountCode(broken, IgnisDiagnosticCode::MeshSourceUnavailable) == 1);
    CHECK(HasDiagnostic(broken, IgnisDiagnosticCode::MeshSourceUnavailable, BuildFailed,
                        IgnisDiagnosticSeverity::Error, scene.PartKey(CornellPart::ShortBlock)));
    CHECK(CountCode(broken, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 0);

    REQUIRE(GiveSource(scene, scene.assets.part));
    BakeExtractResult fixed;
    REQUIRE(scene.Extract(fixed).IsOk());
    REQUIRE(fixed.status == BakeExtractStatus::Ok);
    CHECK(TriangleCount(FindMesh(fixed, scene.assets.root)) == CubeTriangles * 2);
}

// 부품이나 높이 그림만 고쳐도 조립 메시를 다시 짓는다. 다른 메시는 그대로 쓴다.
TEST(BakeAssemblyMesh_CacheFollowsParts) {
    AssemblyMeshSpec spec;
    spec.displacedPart = true;
    AssemblyScene scene(spec);
    REQUIRE(scene.ready);
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    REQUIRE(result.status == BakeExtractStatus::Ok);
    // 민 부품은 쪼개져 삼각형이 는다.
    const usize displaced = TriangleCount(FindMesh(result, scene.assets.root));
    CHECK(displaced > CubeTriangles * 2);
    CHECK(scene.Remakes({}));

    REQUIRE(ScaleSource(scene, scene.assets.part, 2.0));
    CHECK(scene.Remakes({.meshes = 1}));
    REQUIRE(EditAsset<Texture>(scene, scene.assets.height, [](Texture& texture) noexcept {
        texture.source.bulk = {};
        texture.source.sizeX = 0;
        texture.source.sizeY = 0;
    }));
    // 읽을 수 없는 높이 그림이면 막는다.
    BakeExtractResult unreadable;
    CHECK(MatchesFresh(scene.GetWorld(), scene.Options(), scene.cache, unreadable));
    CHECK(unreadable.status == BakeExtractStatus::Blocked);
    REQUIRE(StopDisplacing(scene, scene.assets.part));
    CHECK(scene.Remakes({.meshes = 1}));
    // 이제 읽지 않는 높이 그림은 상관이 없다.
    REQUIRE(scene.set.MarkDirty(scene.assets.height).IsOk());
    CHECK(scene.Remakes({}));
    REQUIRE(scene.set.MarkDirty(scene.mesh).IsOk());
    CHECK(scene.Remakes({.meshes = 1, .meshChecks = 1}));
}

// 다른 프로그램이 부품이나 높이 그림의 파일을 쥐고 있으면 잠깐의 실패다. 놓으면 고친 것이 없어도
// 풀린다.
TEST(BakeAssemblyMesh_HeldFiles) {
    AssemblyMeshSpec spec;
    spec.displacedPart = true;
    SavedAssemblyScene scene("ignis-assembly-held", spec);
    REQUIRE(scene.ready);
    usize triangles = 0;
    {
        BakeExtractResult result;
        REQUIRE(scene.Extract(result));
        REQUIRE(result.status == BakeExtractStatus::Ok);
        triangles = TriangleCount(FindMesh(result, scene.assets.root));
        CHECK(triangles > CubeTriangles * 2);
    }

    for (const char* file : {"AssemblyPart.rasset", "AssemblyHeight.rasset"}) {
        scene.fixture.cache.Trim(0);
        scene.Hold(file);
        BakeExtractResult held;
        CHECK(scene.Extract(held));
        CHECK((held.status == BakeExtractStatus::Blocked && held.hasPassingFailure));
        scene.Hold(nullptr);
        BakeExtractResult freed;
        CHECK(scene.Extract(freed));
        CHECK((freed.status == BakeExtractStatus::Ok && !freed.hasPassingFailure));
        CHECK(TriangleCount(FindMesh(freed, scene.assets.root)) == triangles);
    }
}

// 없는 부품은 막고, 없는 높이 그림은 쿠킹처럼 밀지 않는다. 파일이 생기면 간직한 것을 버린다.
TEST(BakeAssemblyMesh_MissingFiles) {
    AssemblyMeshSpec spec;
    spec.displacedPart = true;
    SavedAssemblyScene scene("ignis-assembly-missing", spec);
    REQUIRE(scene.ready);
    BakeExtractResult whole;
    REQUIRE(scene.Extract(whole));
    REQUIRE(whole.status == BakeExtractStatus::Ok);
    const usize triangles = TriangleCount(FindMesh(whole, scene.assets.root));
    CHECK(triangles > CubeTriangles * 2);

    REQUIRE(scene.RemoveFile(AssemblyHeightName));
    BakeExtractResult flat;
    CHECK(scene.Extract(flat));
    CHECK(flat.status == BakeExtractStatus::Ok);
    CHECK(TriangleCount(FindMesh(flat, scene.assets.root)) == CubeTriangles * 2);
    REQUIRE(scene.RestoreFile(AssemblyHeightName));
    BakeExtractResult displaced;
    CHECK(scene.Extract(displaced));
    CHECK(TriangleCount(FindMesh(displaced, scene.assets.root)) == triangles);

    REQUIRE(scene.RemoveFile(AssemblyPartName));
    BakeExtractResult missing;
    CHECK(scene.Extract(missing));
    CHECK((missing.status == BakeExtractStatus::Blocked && !missing.hasPassingFailure));
    REQUIRE(scene.RestoreFile(AssemblyPartName));
    BakeExtractResult restored;
    CHECK(scene.Extract(restored));
    CHECK(restored.status == BakeExtractStatus::Ok);
    CHECK(RevisionOf(restored) == RevisionOf(whole));
}

// 부품의 파일이 잠긴 동안 에디터가 연 메시는, 놓은 뒤에도 참조가 비어 있다. 부품 없이 굽지 않고,
// 다시 열면 풀린다.
TEST(BakeAssemblyMesh_OpenedWhileHeld) {
    SavedAssemblyScene scene("ignis-assembly-opened");
    REQUIRE(scene.ready);
    EditorPackageSet& packages = scene.fixture.set;
    scene.Hold("AssemblyPart.rasset");
    REQUIRE(packages.Open(scene.assets.root));
    scene.Hold(nullptr);
    const usize open = packages.Count();
    BakeExtractResult blank;
    CHECK(scene.Extract(blank));
    CHECK((blank.status == BakeExtractStatus::Blocked && blank.hasPassingFailure));
    CHECK((packages.Count() == open && packages.Find(scene.assets.part) == nullptr));
    REQUIRE(packages.Close(scene.assets.root));
    BakeExtractResult reopened;
    CHECK(scene.Extract(reopened));
    CHECK(reopened.status == BakeExtractStatus::Ok);
}

// 손상된 부품은 기다려도 풀리지 않으므로 잠깐의 실패가 아니다.
TEST(BakeAssemblyMesh_DamagedPart) {
    SavedAssemblyScene scene("ignis-assembly-damaged");
    REQUIRE(scene.ready);
    REQUIRE(scene.DamageFile(AssemblyPartName));
    BakeExtractResult damaged;
    CHECK(scene.Extract(damaged));
    CHECK((damaged.status == BakeExtractStatus::Blocked && !damaged.hasPassingFailure));
}

// 모양과 관계없는 참조의 파일은 잠겨 있어도 굽는다.
TEST(BakeAssemblyMesh_HeldCollisionMesh) {
    SavedAssetFixture saved("ignis-assembly-collision");
    REQUIRE(saved.ready);
    Fixture& fixture = saved.fixture;
    AssemblyMeshAssets assets;
    REQUIRE((fixture.Build() && MakeAssemblyMesh(fixture, assets) &&
             UseMesh(fixture, CornellPart::ShortBlock, assets.root)));
    BakeTestMeshSpec spec;
    spec.path = "/Game/Ignis/AssemblyCollision";
    spec.variant = 1;
    auto collision = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(collision));
    auto root = MainObject(fixture.set, assets.root);
    auto target = MainObject(fixture.set, collision.Value());
    REQUIRE((root && target));
    bool isSet = false;
    REQUIRE(EditAsset<StaticMesh>(fixture, assets.root, [&](StaticMesh& mesh) noexcept {
        isSet = fixture.set.Registry()
                    .SetReference(fixture.set.Access(), root.Value(), mesh.complexCollisionMesh,
                                  target.Value())
                    .IsOk();
    }));
    REQUIRE(isSet);
    const AssetId files[] = {assets.root, assets.part, collision.Value()};
    REQUIRE(saved.Store(files));
    MemoryFaults& faults = fixture.project.files.faults;
    faults.openRead = MemoryBusy;
    faults.readSuffix = "AssemblyCollision.rasset";
    BakeExtractResult result;
    CHECK(MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, result));
    CHECK((result.status == BakeExtractStatus::Ok && !result.hasPassingFailure));
    CHECK(TriangleCount(FindMesh(result, assets.root)) == CubeTriangles * 2);
}

// 상한을 넘으면 더 작아도 조립 메시를 나중에 버린다. 다시 짓는 데 훨씬 오래 걸린다.
TEST(BakeAssemblyMesh_TrimmedLast) {
    AssemblyScene scene;
    REQUIRE(scene.ready);
    BakeTestMeshSpec spec;
    spec.path = "/Game/Ignis/Ball";
    spec.variant = 1;
    spec.uvs = BakeTestUvs::Sphere;
    auto ball = MakeBakeTestMesh(scene.set, Seed, spec);
    REQUIRE(static_cast<bool>(ball));
    REQUIRE(UseMesh(scene, CornellPart::TallBlock, ball.Value()));
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    const auto keeps = [&](AssetId mesh) noexcept {
        return scene.cache.meshes.Items().Contains(mesh);
    };
    REQUIRE((keeps(ball.Value()) && keeps(scene.mesh) && keeps(scene.assets.root)));
    constexpr uint64 CubesFit = 16 * 1024;
    scene.cache.Trim(CubesFit);
    CHECK((!keeps(ball.Value()) && keeps(scene.mesh) && keeps(scene.assets.root)));
    // 조립 메시가 보통 육면체보다 크지만, 하나만 남길 만큼 줄이면 육면체가 먼저다.
    for (uint64 limit = CubesFit; keeps(scene.mesh); limit -= 64) {
        REQUIRE(limit > 64);
        scene.cache.Trim(limit);
    }

    CHECK(keeps(scene.assets.root));
    scene.cache.Trim(0);
    CHECK(scene.cache.meshes.Items().IsEmpty());
}

// 휘는 조립 메시는 쿠킹한 상자에 곡선을 맞춘다. 상자는 놓인 부품마다의 상자를 감싸 정점보다 크다.
// 라이트맵이 없는 것도 곧은 메시와 같고 IGN046은 합쳐서 하나다.
TEST(BakeAssemblyMesh_Bends) {
    constexpr double EighthTurn = 45.0;
    AssemblyMeshSpec spec;
    spec.partUvs = BakeTestUvs::Sphere;
    spec.place.rotation = Rotator<double>(0.0, EighthTurn, 0.0).ToQuaternion();
    AssemblyScene scene(spec);
    REQUIRE(scene.ready);
    SplineMeshParams turned = RampSpline();
    turned.endRoll = 0.9;
    const ObjectHandle first =
        SpawnSplineMesh(scene, scene.scene, RampSpline(), 1, scene.assets.root);
    const ObjectHandle second = SpawnSplineMesh(scene, scene.scene, turned, 2, scene.assets.root);
    REQUIRE((!first.IsNull() && !second.IsNull()));
    REQUIRE(SetExtension(scene, scene.assets.root, 2.0));
    BakeExtractResult result;
    REQUIRE(scene.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 1);
    const BakeInstance* block = BlockOf(scene, result);
    REQUIRE(block != nullptr);
    const BakeMesh& straight = result.scene.meshes[block->mesh];

    // 구의 상자를 45도 돌려 감싼 상자다. 단면에는 에셋의 bounds 확장이 더 든다.
    const double half = 0.5 * math::Sqrt(2.0);
    const ComponentBounds box =
        Union(Vec3d(-0.5, -half, -0.5), Vec3d(AssemblyPartPlace.x + half, half, 0.5));
    const ComponentBounds section =
        Union(Vec3d(-0.5, -half - 1.0, -0.5), Vec3d(AssemblyPartPlace.x + half + 2.0, half, 0.5));
    for (const ObjectHandle spline : {first, second}) {
        const BakeInstance* instance = FindInstance(result, scene.KeyOf(spline));
        REQUIRE(instance != nullptr);
        CHECK(instance->allocation == BakeNoAllocation);
        CHECK(HasFlag(*instance, BakeInstanceFlags::ForceVolumetric));
        const BakeMesh& bent = result.scene.meshes[instance->mesh];
        CHECK((bent.variant != 0 && bent.lightmapUvs.IsEmpty()));
        auto curve = scene.GetWorld().With<SplineMeshComponent>(
            spline,
            [&](SplineMeshComponent& value) noexcept { return value.CurveFor(section, box); });
        REQUIRE(static_cast<bool>(curve));
        REQUIRE(bent.positions.Size() == straight.positions.Size());
        bool isSame = true;
        for (usize vertex = 0; vertex < bent.positions.Size(); ++vertex) {
            const Vec3 expected(curve.Value().DeformPoint(Vec3d(straight.positions[vertex])));
            isSame = isSame && (bent.positions[vertex] - expected).Length() < BentTolerance;
        }

        CHECK(isSame);
    }
}

// 하늘에만 찍히는 조립 메시도 부품까지 찍힌다. 라이트맵 진단은 없다.
TEST(BakeAssemblyMesh_SkyCapture) {
    ContentHash revisions[2];
    for (uint32 round = 0; round < 2; ++round) {
        SkyFixture fixture(ComponentMobility::Stationary);
        REQUIRE((fixture.ready && MakeSkyMaterial(fixture, GlowId, "/Game/Ignis/M_AssemblyGlow",
                                                  LinearColor::Black(), WallGlow)));
        REQUIRE(!fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), Materials.white)
                     .IsNull());
        AssemblyMeshSpec spec;
        spec.baseLods = 0;
        spec.place = Transform::Identity();
        AssemblyMeshAssets assets;
        REQUIRE(MakeAssemblyMesh(fixture, assets, spec));
        if (round == 1) {
            REQUIRE(!fixture
                         .AddMesh(assets.root, Vec3d(FarDistance, 0.0, 0.0),
                                  Vec3d(FarThickness, FarSize, FarSize), GlowId,
                                  ComponentMobility::Movable)
                         .IsNull());
        }

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        REQUIRE(result.status == BakeExtractStatus::Ok);
        CHECK(result.scene.instances.Size() == 1);
        CHECK(CountCode(result, IgnisDiagnosticCode::AssemblyWithoutLightmap) == 0);
        revisions[round] = RevisionOf(result);
    }

    CHECK(!(revisions[0] == revisions[1]));
}

// 에셋의 bounds 확장은 머티리얼이 읽는 물체의 크기와 레벨 지문에 든다. 항목 지문에는 들지 않는다.
TEST(BakeAssemblyMesh_BoundsExtension) {
    Fixture fixture;
    REQUIRE((fixture.ready && fixture.Build()));
    AssemblyMeshAssets assets;
    REQUIRE(MakeAssemblyMesh(fixture, assets));
    REQUIRE(MakeReadingMaterial(fixture, SizeMaterial, "/Game/Ignis/M_ObjectSize",
                                "Material.ObjectRadius"));
    // 읽은 크기가 색이므로 1보다 작게 놓는다.
    REQUIRE(fixture.EditPart(CornellPart::Floor, [](StaticMeshComponent& component) noexcept {
        return component.SetRelativeTransform(
            Transform(Quatd::Identity(), Vec3d(), Vec3d(0.1, 0.1, 0.1)));
    }));
    // 보통 메시와 조립 메시가 같은 규칙이다.
    for (const AssetId mesh : {fixture.mesh, assets.root}) {
        REQUIRE(UseMesh(fixture, CornellPart::Floor, mesh));
        REQUIRE(UseMaterial(fixture, CornellPart::Floor, SizeMaterial));
        BakeExtractResult before;
        REQUIRE(fixture.Extract(before).IsOk());
        REQUIRE(before.status == BakeExtractStatus::Ok);
        REQUIRE(SetExtension(fixture, mesh, 3.0));
        BakeExtractResult extended;
        REQUIRE(fixture.Extract(extended).IsOk());
        REQUIRE(extended.instanceFingerprints.Size() == before.instanceFingerprints.Size());
        for (usize index = 0; index < before.instanceFingerprints.Size(); ++index) {
            CHECK(extended.instanceFingerprints[index] == before.instanceFingerprints[index]);
        }

        REQUIRE((before.levelFingerprints.Size() == 1 && extended.levelFingerprints.Size() == 1));
        CHECK(!(extended.levelFingerprints[0] == before.levelFingerprints[0]));
        CHECK(!(RevisionOf(extended) == RevisionOf(before)));

        // 크기를 읽지 않는 머티리얼이면 표면은 그대로다.
        REQUIRE(UseMaterial(fixture, CornellPart::Floor, Materials.white));
        BakeExtractResult plain;
        REQUIRE(fixture.Extract(plain).IsOk());
        REQUIRE(SetExtension(fixture, mesh, 0.0));
        BakeExtractResult restored;
        REQUIRE(fixture.Extract(restored).IsOk());
        CHECK(RevisionOf(restored) == RevisionOf(plain));
        CHECK(!(restored.levelFingerprints[0] == plain.levelFingerprints[0]));

        REQUIRE(UseMaterial(fixture, CornellPart::Floor, SizeMaterial));
        BakeExtractResult again;
        REQUIRE(fixture.Extract(again).IsOk());
        CHECK(again.levelFingerprints[0] == before.levelFingerprints[0]);
        CHECK(RevisionOf(again) == RevisionOf(before));
    }
}

} // namespace bake_assembly_mesh_tests_file
