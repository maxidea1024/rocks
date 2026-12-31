// 스트리밍 레벨이 선언한 파생 에셋의 쿠킹 시험이다(Docs/Design/WorldStreaming 3.6절 규칙 1,
// Docs/Design/AssetSystem 24.5절): 셀의 노드만 쓰는 것은 그 셀의 assets에 Soft로, 주 본문의 노드가
// 쓰거나 어느 본문도 쓰지 않는 것은 주 레벨에 Hard로 든다. 구운 안쪽 레벨의 것도 같다. 저장 태그가
// 낡으면 경고하고, 파생 에셋을 열지 못하면 그 id로 실패한다.
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/DerivedAssetGenerator.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

namespace rocks::level_derived_asset_cook_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_embed_test;
using namespace level_streaming_test;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

constexpr StringView CellAssetGeneratorName = "CellFixture";
// 저장이 부를 때만, 쿠킹이 부를 때만 선언하는 글이다.
constexpr StringView SavedOnlyCaption = "saved";
constexpr StringView CookedOnlyCaption = "cooked";
// 참이면 쿠킹이 태그 hook을 부르는 동안이다.
bool isCooking = false;

AssetId CellAssetId(StringView caption) noexcept {
    auto id = DerivedAssetId({CellAssetGeneratorName, FixedId(BaseId), caption});
    CHECK(id);
    return id ? id.Value() : AssetId{};
}

// SaveActor의 caption마다 Base에서 만든 파생 에셋 하나를 선언한다(빈 글은 없음).
Result<void> DeclareCaption(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    auto borrowed = registry.Resolve<SaveActor>(access, node);
    auto actor = borrowed ? borrowed.Value().Get() : Result<SaveActor*>::Failure(borrowed.Error());
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    const StringView caption = actor.Value()->caption.View();
    if (caption.IsEmpty() || caption == (isCooking ? SavedOnlyCaption : CookedOnlyCaption)) {
        return Result<void>::Success();
    }

    return sink.AddDerivedAsset({CellAssetGeneratorName, FixedId(BaseId), caption});
}

constexpr LevelNodeTagsHook CaptionHook{&DeclareCaption};

// 빈 WorldLayerAsset을 만드는 생성기다.
class CellAssetGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return CellAssetGeneratorName;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override {
        out.type = GeneratedType<WorldLayerAsset>::Id();
        return out.dependencies.TryPushBack(
            PackageDependencyEntry{recipe.source, PackageDependencyKind::Hard, TypeId{}, false});
    }

    Result<void> Build(const DerivedAssetBuildContext&) const noexcept override {
        ++builds;
        return Result<void>::Success();
    }

    mutable uint32 builds = 0;
};

// 노드가 파생 에셋을 선언하는 레벨 장면이다.
struct DerivedCellScene {
    explicit DerivedCellScene(const char* name) noexcept
        : scene(name), generators(scene.env.allocator) {
        if (!scene.ready || !generators.Add(generator)) {
            return;
        }

        auto registered =
            RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), CaptionHook);
        if (!registered) {
            return;
        }

        registration = Move(registered.Value());
        (void)scene.set.SetDerivedGenerators(&generators);
        ready = true;
    }

    ~DerivedCellScene() {
        (void)scene.set.SetDerivedGenerators(nullptr);
    }

    // actor의 글을 정한다.
    bool Caption(ObjectHandle actor, StringView caption) noexcept {
        return !actor.IsNull() &&
               Done(scene.world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
                   return value.caption.TryAssign(caption).IsOk();
               }));
    }

    // level의 x에 글이 caption인 Actor를 둔다.
    bool Place(ObjectHandle level, double x, StringView caption) noexcept {
        const ObjectHandle actor = SpawnIn<SaveActor>(scene, level);
        return !actor.IsNull() &&
               !scene.AddScene<SaveComponent>(actor, Vec3d(x, 0.0, 0.0), true).IsNull() &&
               Caption(actor, caption);
    }

    // 자리가 없어 늘 읽는 Actor를 둔다.
    bool PlaceAlways(StringView caption) noexcept {
        return Caption(scene.Spawn<SaveActor>(), caption);
    }

    // 레벨을 저장하고 제품의 쿠킹처럼 색인의 선언을 푼다.
    bool Save() noexcept {
        return scene.Save().IsOk() &&
               ResolveDerivedAssets(scene.project.index, generators, {}).IsOk();
    }

    Result<void> Cook(CellCook& out, const CellCookOptions& options = {}) noexcept {
        isCooking = true;
        auto cooked = CookMain(scene, out, options);
        isCooking = false;
        return cooked;
    }

    DescriptorScene scene;
    CellAssetGenerator generator;
    DerivedAssetGeneratorTable generators;
    AssetTypeHookRegistration registration;
    bool ready = false;
};

bool Depends(const PackageContents& contents, AssetId asset, PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == asset && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

bool IsTarget(const CookTargetSet& targets, AssetId id) noexcept {
    for (const CookTarget& target : targets.targets) {
        if (target.id == id) {
            return true;
        }
    }

    return false;
}

// 셀 cell이 assets로 ids만 갖는지다(순서 무관).
bool CellHolds(const StreamingCellRecord* cell, Span<const AssetId> ids) noexcept {
    if (cell == nullptr || cell->assets.Size() != ids.Size()) {
        return false;
    }

    for (const AssetId& id : ids) {
        usize count = 0;
        for (const SoftObjectRef<>& asset : cell->assets) {
            count += asset.asset == id ? 1 : 0;
        }

        if (count != 1) {
            return false;
        }
    }

    return true;
}

} // namespace

// 셀 둘이 함께 쓰는 것은 두 셀에, 늘 읽는 Actor도 쓰는 것은 셀과 주 레벨 모두에, 늘 읽는 Actor만
// 쓰는 것과 어느 본문도 선언하지 않은 저장 태그는 주 레벨에만 든다.
TEST(LevelDerivedCook_SplitsByBody) {
    DerivedCellScene derived("level-derived-cook");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(derived.Place(scene.level, 100.0, "grass") &&
            derived.Place(scene.level, 1100.0, "grass") &&
            derived.Place(scene.level, 1200.0, "rock") &&
            derived.Place(scene.level, 2100.0, SavedOnlyCaption) &&
            derived.Place(scene.level, 3100.0, ""));
    REQUIRE(derived.PlaceAlways("rock") && derived.PlaceAlways("snow"));
    REQUIRE(derived.Save());

    CellCook cooked(scene.env.allocator);
    REQUIRE(derived.Cook(cooked));
    CHECK(cooked.warnings.IsEmpty());
    auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
    REQUIRE(contents);
    const AssetId grass = CellAssetId("grass");
    const AssetId rock = CellAssetId("rock");
    const AssetId snow = CellAssetId("snow");
    const AssetId saved = CellAssetId(SavedOnlyCaption);
    const PackageContents& package = contents.Value();
    CHECK(!Depends(package, grass, PackageDependencyKind::Hard));
    CHECK(Depends(package, grass, PackageDependencyKind::Soft));
    CHECK(Depends(package, rock, PackageDependencyKind::Hard));
    CHECK(Depends(package, snow, PackageDependencyKind::Hard));
    CHECK(Depends(package, saved, PackageDependencyKind::Hard));

    CookedStreamingLevel level(scene, cooked, 60);
    REQUIRE(level.asset != nullptr);
    REQUIRE(level.asset->streamingCells.Size() == 4);
    const AssetId first[] = {grass};
    const AssetId second[] = {grass, rock};
    CHECK(CellHolds(level.Cell(0, true, 0, 0, 0), first));
    CHECK(CellHolds(level.Cell(0, true, 1, 0, 0), second));
    CHECK(CellHolds(level.Cell(0, true, 2, 0, 0), {}));
    CHECK(CellHolds(level.Cell(0, true, 3, 0, 0), {}));

    // 레벨은 참조만 한다. 내용은 파생 에셋 자신의 쿠킹이 만든다.
    CHECK(derived.generator.builds == 0);
    for (const AssetId& id : {grass, rock, snow, saved}) {
        const EditorPackageInfo* info = scene.set.Find(id);
        REQUIRE(info != nullptr);
        CHECK(info->unfilled);
    }

    // 다시 쿠킹하면 같은 byte다.
    CellCook again(scene.env.allocator);
    REQUIRE(derived.Cook(again));
    const Span<const uint8> before = cooked.sink.Bytes();
    const Span<const uint8> after = again.sink.Bytes();
    CHECK(before.Size() == after.Size() && memcmp(before.Data(), after.Data(), before.Size()) == 0);

    // 나누지 않는 레벨은 모두 레벨과 함께 읽는다.
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = false; }));
    REQUIRE(derived.Save());
    CellCook whole(scene.env.allocator);
    REQUIRE(derived.Cook(whole));
    auto wholeContents = ReadPackage(scene.env.allocator, whole.sink.Bytes(), {});
    REQUIRE(wholeContents);
    for (const AssetId& id : {grass, rock, snow, saved}) {
        CHECK(Depends(wholeContents.Value(), id, PackageDependencyKind::Hard));
        CHECK(!Depends(wholeContents.Value(), id, PackageDependencyKind::Soft));
    }
}

// 구운 안쪽 레벨의 파생 에셋은 바깥 레벨이 선언하지 않아도 안쪽 Actor가 간 셀과 함께 읽는다.
TEST(LevelDerivedCook_EmbeddedLevels) {
    DerivedCellScene derived("level-derived-embed");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(derived.Place(inner.level, 100.0, "grass") &&
            derived.Caption(SpawnIn<SaveActor>(scene, inner.level), "snow"));
    REQUIRE(SaveInner(scene, inner));
    REQUIRE(derived.Place(scene.level, 100.0, "rock"));
    Transform at;
    at.translation = Vec3d(5000.0, 0.0, 0.0);
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, at).IsNull());
    REQUIRE(derived.Save());

    CellCook cooked(scene.env.allocator);
    REQUIRE(derived.Cook(cooked));
    CHECK(cooked.warnings.IsEmpty());
    auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
    REQUIRE(contents);
    CHECK(Depends(contents.Value(), CellAssetId("snow"), PackageDependencyKind::Hard));
    CHECK(!Depends(contents.Value(), CellAssetId("grass"), PackageDependencyKind::Hard));
    CookedStreamingLevel level(scene, cooked, 61);
    REQUIRE(level.asset != nullptr);
    const AssetId own[] = {CellAssetId("rock")};
    const AssetId embedded[] = {CellAssetId("grass")};
    CHECK(CellHolds(level.Cell(0, true, 0, 0, 0), own));
    CHECK(CellHolds(level.Cell(0, true, 5, 0, 0), embedded));

    // 안쪽 레벨만 선언한 것도 쿠킹 대상이다.
    CookSettings settings(scene.env.allocator);
    EngineContentSettings engineContent(scene.env.allocator);
    String map(scene.env.allocator);
    TargetProfile profile(scene.env.allocator);
    REQUIRE(map.TryAssign("/Game/Maps/Main") && settings.alwaysCook.TryPushBack(Move(map)) &&
            profile.id.TryAssign("Windows"));
    LevelCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    CookTargetRequest request;
    request.index = &scene.project.index;
    request.types = &scene.env.types;
    request.settings = &settings;
    request.engineContent = &engineContent;
    request.processors = &table;
    request.profile = &profile;
    CookTargetSet targets(scene.env.allocator);
    REQUIRE(ComputeCookTargets(scene.env.allocator, request, targets));
    CHECK(!targets.HasErrors());
    for (const StringView caption : {"rock", "grass", "snow"}) {
        CHECK(IsTarget(targets, CellAssetId(caption)));
    }
}

// 쿠킹에서 뺀 레벨은 굽지 못한다. 그 레벨의 에셋이 쿠킹 대상이 아니라 셀을 읽지 못하기 때문이다.
TEST(LevelDerivedCook_RefusesExcludedEmbeddedLevels) {
    DescriptorLogs logs("excluded from cooking (neverCook)");
    REQUIRE(logs.started);
    DerivedCellScene derived("level-derived-excluded");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && derived.Place(inner.level, 100.0, "grass"));
    REQUIRE(SaveInner(scene, inner));
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, Transform::Identity()).IsNull());
    REQUIRE(derived.Save());
    const AssetId excluded[] = {FixedId(InnerId)};
    CellCookOptions options;
    options.excluded = excluded;
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, options).Error() == ErrorCode::InvalidArgument);
    CHECK(cooked.failure.code == AssetDiagnosticCode::NeverCookReferenced &&
          cooked.failure.asset == FixedId(MainId) && cooked.failure.related == FixedId(InnerId));
    logs.Pump();
    CHECK(logs.counter.errors == 1);
}

// 저장 태그에 없는 파생 에셋은 쿠킹 대상이 아니므로 싣지 않고, 셀이 몇이든 하나씩 경고한다.
TEST(LevelDerivedCook_WarnsAboutStaleTags) {
    DescriptorLogs logs("is not cooked; save the level again");
    REQUIRE(logs.started);
    DerivedCellScene derived("level-derived-stale");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(derived.Place(scene.level, 100.0, CookedOnlyCaption) &&
            derived.Place(scene.level, 1100.0, CookedOnlyCaption) &&
            derived.Place(scene.level, 1200.0, "grass"));
    REQUIRE(derived.Save());

    CellCook cooked(scene.env.allocator);
    REQUIRE(derived.Cook(cooked));
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    REQUIRE(cooked.warnings.Size() == 1);
    CHECK(cooked.warnings[0].code == AssetDiagnosticCode::StaleIndexTags &&
          cooked.warnings[0].asset == FixedId(MainId) &&
          cooked.warnings[0].related == CellAssetId(CookedOnlyCaption));
    CookedStreamingLevel level(scene, cooked, 62);
    REQUIRE(level.asset != nullptr);
    const AssetId kept[] = {CellAssetId("grass")};
    CHECK(CellHolds(level.Cell(0, true, 0, 0, 0), {}));
    CHECK(CellHolds(level.Cell(0, true, 1, 0, 0), kept));
}

// 낡은 것이 구운 안쪽 레벨이면 바깥 레벨만 다시 저장해도 낫지 않으므로 경고가 그 레벨을 적는다.
TEST(LevelDerivedCook_WarnsAboutStaleEmbeddedLevels) {
    DescriptorLogs logs("save the level that holds the object again");
    REQUIRE(logs.started);
    DerivedCellScene derived("level-derived-stale-embed");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(derived.Place(inner.level, 100.0, CookedOnlyCaption));
    REQUIRE(SaveInner(scene, inner));
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, Transform::Identity()).IsNull());
    REQUIRE(derived.Save());

    CellCook cooked(scene.env.allocator);
    REQUIRE(derived.Cook(cooked));
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    REQUIRE(cooked.warnings.Size() == 1);
    CHECK(cooked.warnings[0].code == AssetDiagnosticCode::StaleIndexTags &&
          cooked.warnings[0].related == CellAssetId(CookedOnlyCaption));
}

// 프로파일이 쿠킹하지 않는 생성기의 것은 주 레벨에도, 셀에도, 구운 안쪽 레벨에서도 싣지 않고
// 경고하지 않는다.
TEST(LevelDerivedCook_FiltersByProfile) {
    DerivedCellScene derived("level-derived-filter");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(derived.Place(inner.level, 100.0, "grass") && SaveInner(scene, inner));
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, Transform::Identity()).IsNull());
    REQUIRE(derived.Place(scene.level, 100.0, "rock") && derived.PlaceAlways("snow"));
    REQUIRE(derived.Save());

    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(table.AddDerivedGenerator(derived.generator, [](const TargetProfile& profile) noexcept {
        return profile.highQualityLightmaps;
    }));
    CellCookOptions options;
    options.processors = &table;
    for (const bool isCooked : {true, false}) {
        options.highQualityLightmaps = isCooked;
        CellCook cooked(scene.env.allocator);
        REQUIRE(derived.Cook(cooked, options));
        CHECK(cooked.warnings.IsEmpty());
        auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
        REQUIRE(contents);
        for (const StringView caption : {"grass", "rock"}) {
            CHECK(Depends(contents.Value(), CellAssetId(caption), PackageDependencyKind::Soft) ==
                  isCooked);
        }

        CHECK(Depends(contents.Value(), CellAssetId("snow"), PackageDependencyKind::Hard) ==
              isCooked);
    }
}

// 생성기를 주지 않은 패키지 집합에서는 셀에만 싣는 파생 에셋도 그 id로 실패한다. 에디터 객체는
// 그대로다.
TEST(LevelDerivedCook_FailsWithoutGenerators) {
    DerivedCellScene derived("level-derived-failure");
    REQUIRE(derived.ready);
    DescriptorScene& scene = derived.scene;
    REQUIRE(EnableStreaming(scene));
    REQUIRE(derived.Place(scene.level, 100.0, "grass"));
    REQUIRE(derived.Save());
    // 저장은 선언한 파생 에셋의 원본을 Hard 의존으로 둔다.
    const LevelAsset* saved = scene.Asset();
    REQUIRE(saved != nullptr && saved->assetReferences.Size() == 1);
    const ObjectHandle source = saved->assetReferences[0];
    (void)scene.set.SetDerivedGenerators(nullptr);
    CellCook cooked(scene.env.allocator);
    CHECK(derived.Cook(cooked).Error() == ErrorCode::PermissionDenied);
    CHECK(cooked.failure.asset == FixedId(MainId) &&
          cooked.failure.related == CellAssetId("grass"));
    const LevelAsset* editor = scene.Asset();
    REQUIRE(editor != nullptr);
    CHECK(editor->streamingCells.IsEmpty() && editor->assetReferences.Size() == 1 &&
          editor->assetReferences[0] == source);

    (void)scene.set.SetDerivedGenerators(&derived.generators);
    CellCook retried(scene.env.allocator);
    CHECK(derived.Cook(retried));
}

} // namespace rocks::level_derived_asset_cook_tests_file
