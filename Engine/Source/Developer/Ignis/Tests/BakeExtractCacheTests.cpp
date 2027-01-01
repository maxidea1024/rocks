#include "../Private/Extract/Cache/BakeExtractCache.h"
#include "../Private/Extract/ExtractGameLane.h"
#include "ExtractBothWays.h"
#include "IgnisMaterialExtractFixture.h"
#include "IgnisSkyCloudFixture.h"
#include "IgnisSkyDomeFixture.h"
#include "IgnisSplineMeshFixture.h"
#include "SavedAssetFixture.h"

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Base/InitializerList.h>
#include <World/Primitives/LightmapType.h>

// 추출의 보관 시험이다(Docs/Design/Ignis 14.20.10절 IG-V6a). 장면이나 에셋을 고칠 때마다 간직한
// 것을 쓴 추출이 처음부터 한 추출과 같고, 새로 만든 것이 고친 것뿐인지 본다. 텍스처를 읽는
// 머티리얼은 BakeMaterialTextureExtractTests.cpp, 머티리얼 함수는 BakeMaterialValueTests.cpp에
// 있다.
namespace rocks::ignis_extract_test {

using bake_extract::ExtractGameLane;
using bake_extract::ExtractMadeCounts;

namespace {

namespace bake_extract_cache_tests {

constexpr AssetId SlabId = TestMaterialId(400);
constexpr AssetId SlabChildId = TestMaterialId(401);
constexpr AssetId LostId = TestMaterialId(402);
constexpr Vec3d IsmScale(IsmSize, IsmSize, IsmSize);
constexpr int32 OtherResolution = 96;
constexpr uint32 SkyFaceSize = 4;
constexpr uint32 SkyFaceCount = 6;
constexpr float QuarterTurn = 90.0f;
constexpr uint32 LargeBudgetMiB = 4096;

bool Remakes(Fixture& fixture, const ExtractMadeCounts& expected) noexcept {
    return RemakesOnly(fixture.GetWorld(), fixture.Options(), fixture.cache, expected);
}

// 처음 추출해 채운다.
bool Fill(Fixture& fixture) noexcept {
    BakeExtractOptions options = fixture.Options();
    options.cache = &fixture.cache;
    BakeExtractResult result;
    return ExtractBakeScene(fixture.GetWorld(), options, result).IsOk() &&
           result.status == BakeExtractStatus::Ok;
}

bool MakeSlab(Fixture& fixture, AssetId id, StringView path) noexcept {
    return MakeConstantLitMaterial(fixture.set, id, path, LinearColor(0.2f, 0.3f, 0.4f, 1.0f))
        .IsOk();
}

bool SetDiffuseBoost(Fixture& fixture, AssetId id, float boost) noexcept {
    return EditAsset<Material>(fixture, id, [boost](Material& material) noexcept {
        material.lightBakeSettings.diffuseBoost = boost;
    });
}

bool UseMesh(Fixture& fixture, CornellPart part, AssetId mesh) noexcept {
    SoftObjectRef<StaticMesh> reference(fixture.env.allocator);
    return reference.TryAssign(mesh, "").IsOk() &&
           fixture.EditPart(part, [&](StaticMeshComponent& component) noexcept {
               return component.SetStaticMesh(reference);
           });
}

// Cornell box 메시의 슬롯 0에 material을 넣는다. box의 물체는 모두 머티리얼을 덮어쓴다.
bool FillFirstSlot(Fixture& fixture, AssetId material) noexcept {
    ObjectRegistry& registry = fixture.set.Registry();
    const ObjectAccessContext access = fixture.set.Access();
    auto package = fixture.set.Open(fixture.mesh);
    auto opened = fixture.set.Open(material);
    if (!package || !opened) {
        return false;
    }

    auto mesh = registry.FindChild(access, package.Value(), "");
    auto representative = registry.FindChild(access, opened.Value(), "");
    if (!mesh || !representative) {
        return false;
    }

    bool isSet = false;
    return EditAsset<StaticMesh>(fixture, fixture.mesh,
                                 [&](StaticMesh& value) noexcept {
                                     isSet = registry
                                                 .SetElementReference(
                                                     access, mesh.Value(), value.materialSlots, 0,
                                                     value.materialSlots[0].material,
                                                     representative.Value())
                                                 .IsOk();
                                 }) &&
           isSet;
}

// 메시 슬롯의 머티리얼을 그대로 쓰는 물체를 더한다.
bool AddSlotReader(Fixture& fixture) noexcept {
    const Transform one[] = {Transform(Quatd::Identity(), Vec3d(), Vec3d::One())};
    return !fixture
                .SpawnIsm(fixture.scene.level, IsmPlace, one, ComponentMobility::Static, IsmScale)
                .IsNull();
}

// 면마다 값이 다른 하늘 cube다.
Result<AssetId> MakeSky(Fixture& fixture) noexcept {
    Array<LinearColor> texels(fixture.env.allocator);
    for (uint32 index = 0; index < SkyFaceSize * SkyFaceSize * SkyFaceCount; ++index) {
        const float value = static_cast<float>(index) / 64.0f;
        if (auto pushed = texels.TryPushBack(LinearColor(value, 0.5f, 1.0f, 1.0f)); !pushed) {
            return Result<AssetId>::Failure(pushed.Error());
        }
    }

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/CacheSky";
    spec.size = SkyFaceSize;
    spec.texels = texels.View();
    return MakeBakeTestTexture(fixture.set, Seed, spec);
}

// 색인에 파생 머티리얼을 넣기만 하는 생성기다. 만들지는 않는다.
class ListedMaterialGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return "IgnisCacheTest";
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Describe(const DerivedAssetRecipeView&,
                          DerivedAssetDescription& out) const noexcept override {
        out.type = ObjectTypeIdOf<Material>();
        return Result<void>::Success();
    }

    Result<void> Build(const DerivedAssetBuildContext&) const noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

// 저장해 닫아 둔 메시를 쓰는 Cornell box다.
struct SavedMeshScene : SavedAssetFixture {
    SavedMeshScene() noexcept : SavedAssetFixture("ignis-cache") {
        ready = ready && fixture.Build() && Store({&fixture.mesh, 1});
    }
};

} // namespace bake_extract_cache_tests

} // namespace

using namespace bake_extract_cache_tests;

// World만 고치면 에셋에서 만든 것은 모두 다시 쓴다. 처음 보는 에셋만 읽는다.
TEST(BakeExtractCache_WorldEdits) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(Fill(fixture));
    CHECK(fixture.cache.made.meshes == 1 && fixture.cache.made.materials == 3);
    CHECK(Remakes(fixture, {}));

    World& world = fixture.GetWorld();
    REQUIRE(fixture.EditPart(CornellPart::TallBlock, [](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(120.0, 40.0, 90.0));
    }));
    CHECK(Remakes(fixture, {}));
    REQUIRE(fixture.EditPart(CornellPart::Floor, [](StaticMeshComponent& mesh) noexcept {
        return mesh.SetOverriddenLightMapRes(OtherResolution);
    }));
    CHECK(Remakes(fixture, {}));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, Materials.green));
    CHECK(Remakes(fixture, {}));
    REQUIRE(fixture.Edit<LightComponent>(fixture.box.light, [](LightComponent& light) noexcept {
        return light.SetIntensity(3.0f);
    }));
    CHECK(Remakes(fixture, {}));
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.lightBakeSettings.maxBounces -= 1; }));
    CHECK(Remakes(fixture, {}));

    // 머티리얼을 정하지 않은 물체는 기본 머티리얼을 읽는다. 흰 벽과 그래프가 같아 번역은 나눠 쓴다.
    const Transform one[] = {Transform(Quatd::Identity(), Vec3d(), Vec3d::One())};
    REQUIRE(
        !fixture.SpawnIsm(fixture.scene.level, IsmPlace, one, ComponentMobility::Static, IsmScale)
             .IsNull());
    CHECK(Remakes(fixture, {.materials = 1}));
    REQUIRE(world.DestroyActor(fixture.box.actors[static_cast<usize>(CornellPart::ShortBlock)]));
    CHECK(Remakes(fixture, {}));
}

// 고친 메시만 다시 짓는다.
TEST(BakeExtractCache_MeshEdits) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeTestMeshSpec spec;
    spec.path = "/Game/Ignis/OtherCube";
    spec.variant = 1;
    auto other = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(other));
    REQUIRE(UseMesh(fixture, CornellPart::TallBlock, other.Value()));
    REQUIRE(Fill(fixture));
    CHECK(fixture.cache.made.meshes == 2 && fixture.cache.made.meshChecks == 2);

    REQUIRE(EditAsset<StaticMesh>(fixture, other.Value(), [](StaticMesh& mesh) noexcept {
        mesh.lightMapResolution = OtherResolution;
    }));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
    CHECK(Remakes(fixture, {}));
    REQUIRE(EditAsset<StaticMesh>(fixture, other.Value(), [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.useFullPrecisionUVs = true;
    }));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
    REQUIRE(EditAsset<StaticMesh>(fixture, fixture.mesh, [](StaticMesh& mesh) noexcept {
        mesh.lightMapCoordinateIndex = 0;
    }));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));

    // 상한을 넘으면 버리고, 다음 추출이 다시 짓는다.
    fixture.cache.Trim(0);
    CHECK(fixture.cache.meshes.Items().IsEmpty());
    CHECK(Remakes(fixture, {.meshes = 2, .meshChecks = 2}));
}

// 상한을 넘으면 큰 메시부터 버린다.
TEST(BakeExtractCache_TrimsLargestFirst) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeTestMeshSpec spec;
    spec.path = "/Game/Ignis/Ball";
    spec.variant = 1;
    spec.uvs = BakeTestUvs::Sphere;
    auto ball = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(ball));
    REQUIRE(UseMesh(fixture, CornellPart::TallBlock, ball.Value()));
    REQUIRE(Fill(fixture));
    constexpr uint64 CubeFits = 8 * 1024;
    fixture.cache.Trim(CubeFits);
    CHECK(fixture.cache.meshes.Items().Contains(fixture.mesh));
    CHECK(!fixture.cache.meshes.Items().Contains(ball.Value()));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
}

// 라이트맵을 받지 않던 메시를 받게 고치면 그때 UV를 검사한다. 메시는 다시 짓지 않는다.
TEST(BakeExtractCache_ChecksUvsWhenNeeded) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    REQUIRE(Fill(fixture));
    CHECK(fixture.cache.made.meshes == 1 && fixture.cache.made.meshChecks == 0);
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = false; }));
    CHECK(Remakes(fixture, {.meshChecks = 1}));
    CHECK(Remakes(fixture, {}));
}

// 스플라인은 모양이 바뀔 때만 다시 휜다. 쓰지 않는 모양은 간직하지 않는다.
TEST(BakeExtractCache_SplineEdits) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1);
    REQUIRE(!spline.IsNull());
    REQUIRE(Fill(fixture));
    CHECK(fixture.cache.made.bentMeshes == 1);
    REQUIRE(fixture.Edit<SplineMeshComponent>(spline, [](SplineMeshComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(2500.0, 100.0, 0.0));
    }));
    CHECK(Remakes(fixture, {}));
    for (uint32 step = 1; step <= 3; ++step) {
        REQUIRE(fixture.Edit<SplineMeshComponent>(spline, [&](SplineMeshComponent& value) noexcept {
            return value.SetEndPosition(Vec3d(1000.0 + 50.0 * step, 0.0, 0.0));
        }));
        CHECK(Remakes(fixture, {.bentMeshes = 1}));
        CHECK(fixture.cache.bentMeshes.Items().Count() == 1);
    }

    // 곧은 메시를 고치면 휜 것도 다시 만든다.
    REQUIRE(EditAsset<StaticMesh>(fixture, fixture.mesh, [](StaticMesh& mesh) noexcept {
        mesh.lightMapResolution = OtherResolution;
    }));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1, .bentMeshes = 1}));
    REQUIRE(fixture.GetWorld().DestroyActor(fixture.GetWorld().GetOwningActor(spline)));
    CHECK(Remakes(fixture, {}));
    CHECK(fixture.cache.bentMeshes.Items().IsEmpty());
}

// 머티리얼을 고치면 그것과 그것을 부모로 둔 인스턴스만 다시 준비한다. 번역은 키가 같으면 다시 쓴다.
TEST(BakeExtractCache_MaterialEdits) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(MakeSlab(fixture, SlabId, "/Game/Ignis/M_Slab"));
    REQUIRE(MakeTestInstance(fixture.set, SlabChildId, "/Game/Ignis/MI_Slab", SlabId).IsOk());
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, SlabId));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, SlabChildId));
    REQUIRE(Fill(fixture));

    REQUIRE(SetDiffuseBoost(fixture, SlabId, 0.5f));
    CHECK(Remakes(fixture, {.materials = 2}));
    REQUIRE(fixture.set.MarkDirty(SlabChildId).IsOk());
    CHECK(Remakes(fixture, {.materials = 1}));
    // 그래프가 바뀌면 번역도 다시 한다. 인스턴스는 그 번역을 나눠 쓴다.
    REQUIRE(EditAsset<Material>(fixture, SlabId, [&](Material& material) noexcept {
        TestMaterialGraph graph{fixture.set.Registry(), fixture.set.Access(), material.graph};
        CHECK(graph.Connect(TestMaterialNode(0), "Result", TestMaterialSurfaceNode, "EmissiveColor")
                  .IsOk());
    }));
    CHECK(Remakes(fixture, {.materials = 2, .translations = 1}));

    // 장면이 쓰지 않는 머티리얼은 상관이 없다.
    REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Unused"));
    REQUIRE(SetDiffuseBoost(fixture, LostId, 0.5f));
    CHECK(Remakes(fixture, {}));

    // 도메인이 맞지 않아 기본 머티리얼로 바꾼 조합은 원래 것을 고치면 되돌아온다.
    const auto setDomain = [&](MaterialDomain domain) noexcept {
        return EditAsset<Material>(fixture, SlabId, [domain](Material& material) noexcept {
            material.traits.domain = domain;
        });
    };
    REQUIRE(setDomain(MaterialDomain::UserInterface));
    CHECK(RemakesOnly(fixture.GetWorld(), fixture.Options(), fixture.cache, {.materials = 2}));
    REQUIRE(SetDiffuseBoost(fixture, EngineDefaultSurfaceMaterialId, 0.25f));
    CHECK(Remakes(fixture, {.materials = 2}));
    REQUIRE(setDomain(MaterialDomain::Surface));
    CHECK(Remakes(fixture, {.materials = 2, .translations = 1}));
}

// 없던 에셋이 생기거나 있던 것이 사라지면 다시 읽는다. 없는 동안에는 되풀이해 읽지 않아도 결과가
// 같다.
TEST(BakeExtractCache_AssetsAppearAndVanish) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, LostId));
    const auto matches = [&]() noexcept {
        BakeExtractResult result;
        const bool isSame =
            MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, result);
        CHECK(isSame);
        return result.status;
    };
    CHECK(matches() == BakeExtractStatus::Blocked);
    CHECK(matches() == BakeExtractStatus::Blocked);
    REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Lost"));
    CHECK(matches() == BakeExtractStatus::Ok);
    CHECK(fixture.cache.made.materials == 1 && fixture.cache.made.meshes == 0);
    // 저장한 적이 없어 닫으면 사라진다.
    REQUIRE(fixture.set.Close(LostId).IsOk());
    CHECK(matches() == BakeExtractStatus::Blocked);
    REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Lost"));
    CHECK(matches() == BakeExtractStatus::Ok);

    // 슬롯이 가리키는 머티리얼도 같다: 메시의 내용은 그대로지만 다시 열면 슬롯이 빈다.
    REQUIRE(FillFirstSlot(fixture, LostId));
    REQUIRE(AddSlotReader(fixture));
    CHECK(matches() == BakeExtractStatus::Ok);
    CHECK(fixture.cache.made.meshes == 1);
}

// 판 기록: 내용을 읽은 에셋은 고친 것과 사라진 것을, 가리키기만 한 에셋은 사라진 것과 생긴 것만
// 알린다. 고친 뒤 다시 읽지 않은 에셋이 사라지는 것도 알린다.
TEST(BakeExtractCache_StampsFollowAssets) {
    using bake_extract::AssetChange;
    using bake_extract::AssetChanges;
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(MakeSlab(fixture, SlabId, "/Game/Ignis/M_Read"));
    REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Pointed"));
    bake_extract::BakeAssetStamps stamps(fixture.env.allocator);
    // 달라졌다고 알린 것이 이 에셋뿐이고 그 까닭이 change인지다. 비면 아무것도 알리지 않아야 한다.
    const auto begins = [&](AssetId asset, Optional<AssetChange> change) noexcept {
        AssetChanges changes(fixture.env.allocator);
        if (!stamps.Begin(fixture.set, changes)) {
            return false;
        }

        if (!change.HasValue()) {
            return changes.IsEmpty();
        }

        const AssetChange* found = changes.Find(asset);
        return changes.Count() == 1 && found != nullptr && *found == change.Value();
    };
    CHECK(begins({}, {}));
    REQUIRE(stamps.NoteContent(fixture.set, SlabId).IsOk());
    REQUIRE(stamps.NoteReference(fixture.set, LostId).IsOk());
    REQUIRE(stamps.NoteReference(fixture.set, SlabId).IsOk());
    CHECK(stamps.IsCurrent(fixture.set, {}));
    REQUIRE((fixture.set.MarkDirty(SlabId).IsOk() && fixture.set.MarkDirty(LostId).IsOk()));
    CHECK(!stamps.IsCurrent(fixture.set, {}));
    CHECK(begins(SlabId, AssetChange::Content));
    REQUIRE(fixture.set.MarkDirty(SlabId).IsOk());
    CHECK(begins({}, {}));
    REQUIRE(fixture.set.Close(SlabId).IsOk());
    CHECK(begins(SlabId, AssetChange::Vanished));
    CHECK(begins({}, {}));
    REQUIRE(fixture.set.Close(LostId).IsOk());
    CHECK(begins(LostId, AssetChange::Vanished));
    REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Pointed"));
    CHECK(begins(LostId, AssetChange::Content));

    // 한 추출이 두 판을 읽으면 그 결과는 쓸 수 없고, 다음 추출은 다시 읽어야 한다.
    REQUIRE(stamps.NoteContent(fixture.set, LostId).IsOk());
    REQUIRE(fixture.set.MarkDirty(LostId).IsOk());
    REQUIRE(stamps.NoteContent(fixture.set, LostId).IsOk());
    CHECK(!stamps.IsCurrent(fixture.set, {}));
    CHECK(begins(LostId, AssetChange::Content));

    // 가리키기만 한 에셋이 사라진 뒤에 읽어도 같다. 사라진 것을 다음 추출에 알려야 한다.
    for (const bool isRead : {true, false}) {
        CHECK(begins({}, {}));
        REQUIRE(fixture.set.Close(LostId).IsOk());
        REQUIRE((isRead ? stamps.NoteContent(fixture.set, LostId)
                        : stamps.NoteReference(fixture.set, LostId))
                    .IsOk());
        CHECK(!stamps.IsCurrent(fixture.set, {}));
        CHECK(begins(LostId, AssetChange::Vanished));
        REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Pointed"));
        CHECK(begins(LostId, AssetChange::Content));
    }
}

// 읽지 못한 까닭이 잠깐의 것인지 알린다. 파일이 풀리면 고친 것이 없어도 다시 읽는다.
TEST(BakeExtractCache_ReportsPassingFailure) {
    SavedMeshScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    MemoryFaults& faults = fixture.project.files.faults;
    const auto extract = [&](BakeExtractResult& result) noexcept {
        BakeExtractOptions options = fixture.Options();
        options.cache = &fixture.cache;
        return ExtractBakeScene(fixture.GetWorld(), options, result).IsOk();
    };
    faults.openRead = MemoryBusy;
    faults.readSuffix = EditorPackageExtension.Data();
    BakeExtractResult held;
    REQUIRE(extract(held));
    CHECK((held.status == BakeExtractStatus::Blocked && held.hasPassingFailure));
    faults.openRead = platform::FileStatus{};
    faults.readSuffix = nullptr;
    BakeExtractResult freed;
    REQUIRE(extract(freed));
    CHECK((freed.status == BakeExtractStatus::Ok && !freed.hasPassingFailure));

    REQUIRE(UseMaterial(fixture, CornellPart::Floor, LostId));
    BakeExtractResult lost;
    REQUIRE(extract(lost));
    CHECK((lost.status == BakeExtractStatus::Blocked && !lost.hasPassingFailure));
}

// 추출이 끝까지 가면 읽은 에셋을 지켜본다. 나눠 견줘도 한 바퀴 안에 바뀐 것을 찾는다.
TEST(BakeExtractCache_WatchFindsChanges) {
    using bake_extract::AssetChanges;
    Fixture fixture;
    REQUIRE(fixture.ready);
    constexpr AssetId Ids[] = {SlabId, LostId, AssetId{Guid{0x57415443u, 1}}};
    constexpr StringView Paths[] = {"/Game/Ignis/M_Read", "/Game/Ignis/M_Pointed",
                                    "/Game/Ignis/M_Used"};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(MakeSlab(fixture, Ids[index], Paths[index]));
    }

    bake_extract::BakeAssetStamps stamps(fixture.env.allocator);
    AssetChanges changes(fixture.env.allocator);
    // 셋째는 앞의 추출이 읽었고 이번에는 간직한 것을 쓴다.
    REQUIRE(stamps.NoteContent(fixture.set, Ids[2]).IsOk());
    REQUIRE(stamps.Begin(fixture.set, changes).IsOk());
    REQUIRE(stamps.NoteContent(fixture.set, Ids[0]).IsOk());
    REQUIRE(stamps.NoteReference(fixture.set, Ids[1]).IsOk());
    const auto findInRound = [&](usize limit) noexcept {
        stamps.StartRound();
        while (!stamps.IsRoundDone()) {
            if (stamps.FindChange(fixture.set, limit)) {
                return true;
            }
        }

        return false;
    };
    // 지켜보기 전에는 견줄 것이 없다.
    CHECK((!findInRound(1) && !stamps.FindChange(fixture.set, 8)));
    const Span<const AssetId> used(&Ids[2], 1);
    REQUIRE(stamps.Watch(used).IsOk());
    CHECK((!findInRound(1) && !findInRound(2) && !findInRound(8)));
    stamps.StartRound();
    CHECK((!stamps.FindChange(fixture.set, 2) && !stamps.IsRoundDone()));
    CHECK((!stamps.FindChange(fixture.set, 2) && stamps.IsRoundDone()));

    // 가리키기만 한 것은 내용이 바뀌어도 된다. 한 번 찾으면 다음 추출까지 다시 알리지 않는다.
    REQUIRE(fixture.set.MarkDirty(Ids[1]).IsOk());
    CHECK(!findInRound(1));
    for (const usize index : {usize{0}, usize{2}}) {
        REQUIRE(fixture.set.MarkDirty(Ids[index]).IsOk());
        CHECK((findInRound(1) && !findInRound(8)));
        REQUIRE(stamps.Begin(fixture.set, changes).IsOk());
        REQUIRE(stamps.NoteContent(fixture.set, Ids[0]).IsOk());
        REQUIRE(stamps.NoteReference(fixture.set, Ids[1]).IsOk());
        REQUIRE(stamps.NoteContent(fixture.set, Ids[2]).IsOk());
        REQUIRE(stamps.Watch({}).IsOk());
        CHECK(!findInRound(1));
    }

    REQUIRE(fixture.set.Close(Ids[1]).IsOk());
    CHECK(findInRound(8));

    // 이번에 쓰지 않은 것은 지켜보지 않는다.
    REQUIRE(stamps.Begin(fixture.set, changes).IsOk());
    REQUIRE(stamps.NoteContent(fixture.set, Ids[0]).IsOk());
    REQUIRE(stamps.Watch({}).IsOk());
    REQUIRE(fixture.set.MarkDirty(Ids[2]).IsOk());
    CHECK(!findInRound(8));
}

// 파일이 없는 파생 에셋은 원본이 바뀌어도 판이 같다. 내용을 읽었으면 다음 추출이 다시 읽는다.
TEST(BakeExtractCache_DerivedAssetsAreReadAgain) {
    using bake_extract::AssetChange;
    using bake_extract::AssetChanges;
    Fixture fixture;
    REQUIRE(fixture.ready);
    ListedMaterialGenerator generator;
    DerivedAssetGeneratorTable generators(fixture.env.allocator);
    REQUIRE(generators.Add(generator).IsOk());
    const DerivedAssetRecipeView recipe{generator.Name(), Materials.white, "1"};
    REQUIRE(AddDerivedAsset(fixture.project.index, generators, recipe).IsOk());
    auto derived = DerivedAssetId(recipe);
    REQUIRE(static_cast<bool>(derived));
    bake_extract::BakeAssetStamps stamps(fixture.env.allocator);
    REQUIRE(stamps.NoteReference(fixture.set, derived.Value()).IsOk());
    AssetChanges changes(fixture.env.allocator);
    REQUIRE(stamps.Begin(fixture.set, changes).IsOk());
    CHECK(changes.IsEmpty());
    REQUIRE(stamps.NoteContent(fixture.set, derived.Value()).IsOk());
    CHECK(stamps.IsCurrent(fixture.set, {}));
    REQUIRE(stamps.Begin(fixture.set, changes).IsOk());
    const AssetChange* found = changes.Find(derived.Value());
    CHECK(changes.Count() == 1 && found != nullptr && *found == AssetChange::Content);

    // 지켜보는 동안에는 원본을 고치면 안다.
    REQUIRE(stamps.NoteContent(fixture.set, derived.Value()).IsOk());
    REQUIRE(stamps.Watch({}).IsOk());
    CHECK(!stamps.FindChange(fixture.set, 8));
    REQUIRE(fixture.set.MarkDirty(Materials.white).IsOk());
    CHECK(stamps.FindChange(fixture.set, 8));
}

// 저장한 메시를 고치고, 버리고, 다시 고쳐도 지금 것을 본다. 열고 닫기만 하면 그대로 쓴다.
TEST(BakeExtractCache_DiscardedEdits) {
    SavedMeshScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    const auto setResolution = [&](int32 resolution) noexcept {
        return EditAsset<StaticMesh>(
            fixture, fixture.mesh,
            [resolution](StaticMesh& mesh) noexcept { mesh.lightMapResolution = resolution; });
    };
    REQUIRE(Fill(fixture));
    REQUIRE(fixture.set.Open(fixture.mesh));
    CHECK(Remakes(fixture, {}));
    REQUIRE(setResolution(OtherResolution));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
    REQUIRE(setResolution(OtherResolution * 2));
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
    REQUIRE(fixture.set.Save(fixture.mesh, scene.lock, EditorSaveOptions{}).IsOk());
    CHECK(Remakes(fixture, {.meshes = 1, .meshChecks = 1}));
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    CHECK(Remakes(fixture, {}));
}

// 하늘 cube는 내용과 다시 표본하는 값이 바뀔 때만 다시 푼다. 앞의 각도로 푼 것은 남기지 않는다.
TEST(BakeExtractCache_SkyTextureEdits) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    auto cube = MakeSky(fixture);
    REQUIRE(static_cast<bool>(cube));
    constexpr auto Size = static_cast<int32>(SkyFaceSize);
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, Size));
    REQUIRE(Fill(fixture));
    CHECK(fixture.cache.made.textures == 1);
    REQUIRE(fixture.Edit<LightComponentBase>(
        fixture.box.sky, [](LightComponentBase& sky) noexcept { return sky.SetIntensity(2.0f); }));
    CHECK(Remakes(fixture, {}));
    for (uint32 step = 1; step <= 3; ++step) {
        REQUIRE(fixture.UseSkyCube(cube.Value(), QuarterTurn * static_cast<float>(step), Size));
        CHECK(Remakes(fixture, {.textures = 1}));
        CHECK(fixture.cache.textures.Items().Count() == 1);
    }

    REQUIRE(EditAsset<Texture>(fixture, cube.Value(),
                               [](Texture& texture) noexcept { texture.adjustBrightness = 0.5f; }));
    CHECK(Remakes(fixture, {.textures = 1}));
}

// 찍은 하늘은 하늘에 닿는 값이 바뀔 때만 다시 찍는다. 먼 물체를 찍으면 장면의 물체와 광원에도
// 닿는다.
TEST(BakeExtractCache_SkyCaptureEdits) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AddAtmosphere().IsNull());
    const ObjectHandle fog = fixture.AddFog(FogHeight, [](HeightFogSettings&) noexcept {});
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
    const ObjectHandle lamp = fixture.AddSun(ComponentMobility::Static, -1);
    REQUIRE((!fog.IsNull() && !sun.IsNull() && !lamp.IsNull()));
    REQUIRE(Fill(fixture));
    CHECK(fixture.cache.made.skies == 1);
    const auto brighten = [&](ObjectHandle light, float intensity) noexcept {
        return fixture.Edit<DirectionalLightComponent>(
            light, [&](DirectionalLightComponent& value) noexcept {
                return value.SetIntensity(intensity);
            });
    };
    REQUIRE(brighten(lamp, 1.0f));
    CHECK(Remakes(fixture, {}));
    REQUIRE(brighten(sun, SunIntensity * 2.0f));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE(fixture.Edit<HeightFogComponent>(fog, [](HeightFogComponent& value) noexcept {
        HeightFogSettings settings = value.Settings();
        settings.fogDensity *= 2.0f;
        return value.SetSettings(settings);
    }));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE(fixture.EditSky(
        [](SkyLightComponent& sky) noexcept { return sky.SetLowerHemisphereIsBlack(true); }));
    CHECK(Remakes(fixture, {.skies = 1}));

    REQUIRE(MakeSkyMaterial(fixture, SlabId, "/Game/Ignis/M_FarWall", CornellWhite, GlowColor));
    const ObjectHandle wall = fixture.AddFarWall(SlabId);
    REQUIRE(!wall.IsNull());
    CHECK(Remakes(fixture,
                  {.meshes = 1, .meshChecks = 1, .materials = 1, .translations = 1, .skies = 1}));
    REQUIRE(brighten(lamp, 2.0f));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE(SetDiffuseBoost(fixture, SlabId, 0.5f));
    CHECK(Remakes(fixture, {.materials = 1, .skies = 1}));
    CHECK(Remakes(fixture, {}));

    // 라이트맵을 할당하지 않으면 찍는 표면을 정점에서 평가한다.
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.cpuMemoryBudgetMiB = LargeBudgetMiB;
    }));
    CHECK(Remakes(fixture, {.skies = 1}));
    CHECK(Remakes(fixture, {}));
}

// custom primitive data는 에셋에서 만든 것을 다시 만들지 않는다. 하늘에 찍는 물체가 읽는 값이면
// 하늘만 다시 찍는다.
TEST(BakeExtractCache_CustomPrimitiveDataEdits) {
    constexpr uint64 MaterialNumber = 403;
    constexpr uint8 DataIndex = 3;
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_CacheDomeData",
                                               [](DomeGraph& dome, Material&) noexcept {
                                                   dome.Emit(
                                                       dome.Node("Material.ScalarParameter",
                                                                 PrimitiveDataScalar(DataIndex)));
                                               })));
    const AssetId wallMaterial = TestMaterialId(MaterialNumber);
    REQUIRE(MakePrimitiveDataMaterial(fixture, wallMaterial, "/Game/Ignis/M_CacheData", DataIndex));
    const ObjectHandle dome = fixture.AddDome();
    const ObjectHandle wall = fixture.AddFarWall(wallMaterial);
    REQUIRE((!dome.IsNull() && !wall.IsNull()));
    REQUIRE(Fill(fixture));
    const auto set = [&](ObjectHandle mesh, usize index) noexcept {
        return fixture.Edit<StaticMeshComponent>(mesh, [&](StaticMeshComponent& value) noexcept {
            return value.SetCustomPrimitiveDataFloat(index, 0.5f);
        });
    };
    REQUIRE(set(dome, DataIndex));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE(set(wall, DataIndex));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE((set(dome, DataIndex + 1) && set(wall, DataIndex + 1)));
    CHECK(Remakes(fixture, {}));
}

// 구름은 머티리얼과 층을 고칠 때 다시 찍는다.
TEST(BakeExtractCache_SkyCloudEdits) {
    CloudFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(MakeConstantCloud(fixture));
    REQUIRE(!fixture.AddAtmosphere().IsNull());
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
    const ObjectHandle cloud = fixture.AddCloud();
    REQUIRE((!sun.IsNull() && !cloud.IsNull()));
    REQUIRE(Fill(fixture));
    CHECK(Remakes(fixture, {}));
    REQUIRE(fixture.EditCloud(cloud, [](VolumetricCloudComponent& value) noexcept {
        return value.SetLayerHeight(CloudHeightKm * 0.5f);
    }));
    CHECK(Remakes(fixture, {.skies = 1}));
    REQUIRE(fixture.set.MarkDirty(CloudId).IsOk());
    CHECK(Remakes(fixture, {.materials = 1}));
    REQUIRE(fixture.EditSun(sun, [](DirectionalLightComponent& light) noexcept {
        return light.SetCastCloudShadows(true);
    }));
    CHECK(Remakes(fixture, {.skies = 1}));
    // 구름의 그림자를 담을 메모리가 모자라면 간직한 하늘이 있어도 오류다.
    const auto setBudget = [&](uint32 budget) noexcept {
        return fixture.EditSettings([budget](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.cpuMemoryBudgetMiB = budget;
        });
    };
    BakeExtractResult refused;
    REQUIRE(setBudget(1));
    CHECK(MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, refused));
    CHECK(refused.status == BakeExtractStatus::Blocked);
    REQUIRE(setBudget(0));
    REQUIRE(EditAsset<Material>(fixture, CloudId, [](Material& material) noexcept {
        material.traits.domain = MaterialDomain::Surface;
    }));
    BakeExtractResult result;
    CHECK(MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, result));
}

// 어느 항목 앞에서 취소해도 그때까지 마친 것은 남고, 이어서 한 추출은 처음부터 한 것과 같다.
TEST(BakeExtractCache_SurvivesCancel) {
    SavedMeshScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    World& world = fixture.GetWorld();
    usize items = 0;
    BakeExtractResult whole;
    REQUIRE(ExtractInBackground(
        world, fixture.Options(), whole,
        BeforeExtractItem::CreateLambda([&](usize, ExtractGameLane&) noexcept { ++items; })));
    uint32 fewest = ~0u;
    uint32 most = 0;
    for (usize closeAt = 0; closeAt < items; ++closeAt) {
        BakeExtractCache cache;
        BakeExtractOptions options = fixture.Options();
        options.cache = &cache;
        BakeExtractResult result;
        const auto extracted = ExtractInBackground(
            world, options, result,
            BeforeExtractItem::CreateLambda([closeAt](usize item, ExtractGameLane& lane) noexcept {
                if (item == closeAt) {
                    lane.Close();
                }
            }));
        CHECK(!extracted && extracted.Error() == ErrorCode::Cancelled);
        REQUIRE(ExtractInBackground(world, options, result));
        CHECK(SameExtraction(whole, result));
        const uint32 made = cache.made.meshes + cache.made.materials;
        fewest = math::Min(fewest, made);
        most = math::Max(most, made);
    }

    CHECK(fewest == 0 && most == 4);
}

// 읽는 사이에 에셋이 바뀌면 오류 진단 대신 NotReady이고, 다음 추출은 처음부터 한 것과 같다.
TEST(BakeExtractCache_AssetsChangedWhileReading) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions scene;
    scene.skyLight = true;
    REQUIRE(fixture.Build(scene));
    auto cube = MakeSky(fixture);
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkyFaceSize)));
    World& world = fixture.GetWorld();
    // 표시만 바꾸므로 바른 결과는 늘 같다. 표면은 에셋을 읽는 일과 상관이 없어 뺀다.
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    BakeExtractResult fresh;
    REQUIRE(ExtractBakeScene(world, options, fresh));
    REQUIRE(fresh.status == BakeExtractStatus::Ok);
    const AssetId edited[] = {fixture.mesh, Materials.white, cube.Value()};
    for (const AssetId asset : edited) {
        uint32 torn = 0;
        uint32 whole = 0;
        bool isDone = false;
        for (usize editAt = 0; !isDone; ++editAt) {
            BakeExtractCache cache;
            options.cache = &cache;
            BakeExtractResult result;
            isDone = true;
            const auto extracted = ExtractInBackground(
                world, options, result,
                BeforeExtractItem::CreateLambda([&](usize item, ExtractGameLane&) noexcept {
                    if (item == editAt) {
                        isDone = false;
                        CHECK(fixture.set.MarkDirty(asset).IsOk());
                    }
                }));
            if (extracted) {
                ++whole;
                CHECK(SameExtraction(fresh, result));
            } else {
                ++torn;
                CHECK(extracted.Error() == ErrorCode::NotReady);
                CHECK(result.diagnostics.IsEmpty());
            }

            CHECK(ExtractBakeScene(world, options, result).IsOk());
            CHECK(SameExtraction(fresh, result));
        }

        // 읽기 전에 바뀐 것과 읽은 뒤에 바뀐 것이 모두 있었다.
        CHECK(torn > 0 && whole > 1);
    }
}

// 메시 슬롯의 머티리얼이 읽는 사이에 사라져도 오류 진단 대신 NotReady다. 메시는 간직한 것이라 옛
// 슬롯을 준다.
TEST(BakeExtractCache_SlotMaterialVanishesWhileReading) {
    SavedMeshScene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    REQUIRE(MakeSlab(fixture, LostId, "/Game/Ignis/M_Lost"));
    REQUIRE(FillFirstSlot(fixture, LostId));
    const AssetId assets[] = {fixture.mesh, LostId};
    REQUIRE(scene.Store(assets));
    REQUIRE(AddSlotReader(fixture));
    World& world = fixture.GetWorld();
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    uint32 torn = 0;
    bool isDone = false;
    for (usize stopAt = 0; !isDone; ++stopAt) {
        BakeExtractCache cache;
        options.cache = &cache;
        BakeExtractResult result;
        REQUIRE(ExtractBakeScene(world, options, result).IsOk());
        REQUIRE(result.status == BakeExtractStatus::Ok);
        // 머티리얼만 다시 읽게 한다.
        REQUIRE(SetDiffuseBoost(fixture, LostId, 1.0f + static_cast<float>(stopAt)));
        REQUIRE(scene.Store({&LostId, 1}));
        isDone = true;
        const auto extracted = ExtractInBackground(
            world, options, result,
            BeforeExtractItem::CreateLambda([&](usize item, ExtractGameLane&) noexcept {
                if (item == stopAt) {
                    isDone = false;
                    CHECK(scene.RemoveFile("M_Lost"));
                }
            }));
        if (!extracted) {
            ++torn;
            CHECK(extracted.Error() == ErrorCode::NotReady);
            CHECK(result.diagnostics.IsEmpty());
        }

        REQUIRE((!isDone || scene.RemoveFile("M_Lost")));
        // 빈 슬롯은 기본 머티리얼을 쓴다.
        BakeExtractResult next;
        CHECK(MatchesFresh(world, options, cache, next));
        CHECK(next.status == BakeExtractStatus::Ok);
        // 끝까지 갔으면 읽기 시작하기 전에 사라진 것이다.
        CHECK((!extracted || isDone || SameExtraction(result, next)));
        REQUIRE(scene.RestoreFile("M_Lost"));
    }

    CHECK(torn > 0);
}

} // namespace rocks::ignis_extract_test
