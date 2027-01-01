#include "../../LevelAssetsEditor/Tests/CookedLevelTestSupport.h"
#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 스트리밍 레벨의 prefab 배치 쿠킹 시험이다(Docs/Design/WorldStreaming 3장): 배치와 그것을
// 가리키는 Actor가 같은 셀에 들고, 펼친 노드 참조 행이 그 Actor를 따라가고, prefab은 셀의 에셋이고,
// 레벨 저장 뒤 바뀐 prefab은 경고 하나다.
namespace rocks::prefab_streaming_cook_tests_file {

using namespace prefab_level_cook_test;
using cooked_level_test::CookedBulkBytes;
using cooked_level_test::LoadCooked;
using cooked_level_test::LoadedCookedLevel;
using cooked_level_test::MakeLoadRegistry;
using cooked_level_test::WithCookedBody;

namespace {

// 배치 둘이 서로 다른 셀에 들 만큼 떨어진 자리(cm)다.
constexpr double DistantX = 1000000.0;

// 배치 둘(FirstX·DistantX)과, 첫 배치의 part를 weak로 가리키는 SaveActor가 있는 레벨을 저장한다.
// pointsToExtra면 part 대신 AuthorMarkedPrefab이 더한 SaveComponent를 가리킨다.
bool SaveStreamedPlacements(PlacementScene& scene, bool streaming, Guid& keeperEntity,
                            bool pointsToExtra = false) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto first = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto second = side.Place(SecondInstance, At(DistantX, 0.0, 0.0));
    if (!first || !second) {
        return false;
    }

    World& world = *side.world;
    SpawnParams params;
    params.level = side.level;
    auto keeper = world.SpawnActor<SaveActor>(params);
    if (!keeper) {
        return false;
    }

    const ObjectHandle placed = side.ActorOf(first.Value());
    const ObjectHandle part =
        pointsToExtra ? FindComponent<SaveComponent>(world, placed) : PartOf(world, placed);
    auto root = world.AddComponent<SaveComponent>(keeper.Value());
    auto probe = world.AddComponent<ExpandedReferenceProbe>(keeper.Value());
    if (part.IsNull() || !root || !probe) {
        return false;
    }

    auto rooted = world.With<Actor>(keeper.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value()).IsOk();
    });
    auto linked = world.With<ExpandedReferenceProbe>(probe.Value(),
                                                     [&](ExpandedReferenceProbe& value) noexcept {
                                                         value.single = WeakObjectRef<Object>(part);
                                                     });
    auto enabled = world.With<WorldSettings>(
        world.LevelWorldSettings(side.level),
        [&](WorldSettings& settings) noexcept { settings.streaming.enabled = streaming; });
    keeperEntity = world.GetEntityId(keeper.Value());
    return rooted && rooted.Value() && linked && enabled && side.Save().IsOk();
}

// 낡은 배치 경고 수다. 바뀐 prefab을 related로 가리키는 것만 센다.
uint32 StaleWarnings(const CookOutput& out) noexcept {
    uint32 count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        const bool stale =
            warning.warning && warning.code == AssetDiagnosticCode::StreamingPlacementStale;
        CHECK(!stale || warning.related == FixedId(PrefabId));
        count += stale ? 1 : 0;
    }

    return count;
}

// 저장할 때 찾지 못한 prefab 노드 참조의 경고 수다.
uint32 MissingWarnings(const CookOutput& out) noexcept {
    uint32 count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.warning && warning.code == AssetDiagnosticCode::UnresolvedEntityReference
                     ? 1
                     : 0;
    }

    return count;
}

// 본문 하나의 요약이다.
struct PlacedBody {
    bool keeper = false;
    usize placements = 0;
    usize references = 0;
    Guid firstPlacement;
};

} // namespace

TEST(PrefabStreamingCook_PlacementsFollowTheirCells) {
    PlacementScene scene("prefab-streaming-cook");
    REQUIRE(scene.ready);
    Guid keeper;
    REQUIRE(SaveStreamedPlacements(scene, true, keeper));
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(out.failure.code == AssetDiagnosticCode::None);
    CHECK(out.warnings.IsEmpty());

    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, 80);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, out.sink.Bytes(), loaded));
    const LevelAsset* level = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(level != nullptr);
    REQUIRE(level->streamingCells.Size() == 2);
    const auto read = [&](const StreamingCellRecord& cell, PlacedBody& body) noexcept {
        Array<uint8> bytes(scene.env.allocator);
        bool inPackage = false;
        return CookedBulkBytes(scene.env, *registry, loaded, out.sink.Bytes(), out.sidecar.Bytes(),
                               cell.body, cell.bodyCodec, cell.bodyRawBytes, bytes, inPackage) &&
               WithCookedBody(scene.env, bytes.View(),
                              WorldBodyTables{cell.bodyTypes.View(), cell.bodySubobjects.View()},
                              [&](ObjectRegistry& objects, const Level& value) noexcept {
                                  for (const ObjectHandle handle : value.Actors()) {
                                      const Actor* actor = Pointer<Actor>(objects, handle);
                                      body.keeper =
                                          body.keeper ||
                                          (actor != nullptr && actor->GetEntityGuid() == keeper);
                                  }

                                  body.references = value.ExpandedReferences().Size();
                                  body.placements = value.Placements().Size();
                                  const PrefabPlacement* placement =
                                      body.placements == 0
                                          ? nullptr
                                          : value.Placements()[0].Get<PrefabPlacement>();
                                  body.firstPlacement =
                                      placement != nullptr ? placement->instanceGuid : Guid{};
                                  return true;
                              });
    };

    // 두 배치는 다른 셀이다. 첫 배치를 가리키는 Actor와 그 참조 행이 첫 배치의 셀에 있다.
    uint32 withKeeper = 0;
    for (usize index = 0; index < level->streamingCells.Size(); ++index) {
        StreamingCellRecord cell(scene.env.allocator);
        REQUIRE(ReadStreamingCell(level->streamingCells, index, cell));
        PlacedBody body;
        REQUIRE(read(cell, body));
        CHECK(body.placements == 1);
        CHECK(body.keeper == (body.firstPlacement == FirstInstance));
        CHECK(body.references == (body.keeper ? 1 : 0));
        CHECK(cell.actorCount == (body.keeper ? 1 : 0));
        withKeeper += body.keeper ? 1 : 0;
        // prefab은 셀의 에셋이다.
        bool prefab = false;
        for (const SoftObjectRef<>& asset : cell.assets) {
            prefab = prefab || asset.asset == FixedId(PrefabId);
        }

        CHECK(prefab);
    }

    CHECK(withKeeper == 1);
    PackageReadOptions options;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), options);
    REQUIRE(contents);
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        CHECK(entry.asset != FixedId(PrefabId) || entry.kind == PackageDependencyKind::Soft);
    }

    // 배치를 가리키는 Actor의 행에 배치 참조가 없으면 저장할 때 노드를 찾지 못한 참조로 본다.
    auto borrowed = scene.set->Registry().ResolveForWrite<LevelAsset>(
        scene.set->Access(), RepresentativeOf(*scene.set, LevelId));
    REQUIRE(borrowed);
    auto editor = borrowed.Value().Get();
    REQUIRE(editor);
    bool edited = false;
    for (StreamingActorDescriptor& row : editor.Value()->streamingDescriptors) {
        if (row.entity == keeper) {
            edited = !row.references.IsEmpty();
            row.references.Clear();
        }
    }

    REQUIRE(edited);
    CookOutput missing(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, missing));
    CHECK(MissingWarnings(missing) == 1);
}

// 레벨이 가리키던 prefab 노드가 사라진 채 저장한 레벨도 쿠킹된다: 참조는 레벨 파일에 남고, 쿠킹은
// 경고 하나다. 스트리밍을 켜지 않은 레벨은 배치를 나누지 않으므로 경고가 없다.
TEST(PrefabStreamingCook_KeepsMissingReferences) {
    for (const bool streaming : {true, false}) {
        PlacementScene scene(streaming ? "prefab-streaming-missing"
                                       : "prefab-streaming-missing-off");
        REQUIRE(scene.ready);
        Guid keeper;
        REQUIRE(AuthorMarkedPrefab(scene, true));
        REQUIRE(SaveStreamedPlacements(scene, streaming, keeper, true));
        REQUIRE(RemoveExtraPart(scene));
        for (int32 pass = 0; pass < 2; ++pass) {
            EditorSide side(scene);
            REQUIRE(side.Start(static_cast<uint64>(3 + pass)));
            auto opened = side.Open();
            REQUIRE(opened);
            CHECK(opened.Value().keptReferences == 1 && !opened.Value().readOnly);
            layered_test::LogCount saved("references to prefab nodes that are missing now");
            REQUIRE(saved.started);
            REQUIRE(side.Save());
            CHECK(saved.Count() == 1);
        }

        CookRig cook(scene.env.allocator, scene.env.types);
        REQUIRE(cook.ready);
        CookOutput out(scene.env.allocator);
        layered_test::LogCount logged("prefab nodes missing when the level was saved");
        REQUIRE(logged.started);
        REQUIRE(CookAsset(scene, cook.level, LevelId, out));
        CHECK(MissingWarnings(out) == (streaming ? 1 : 0));
        CHECK(logged.Count() == (streaming ? 1 : 0));

        // 참조를 갈아 끼우고 저장하면 보관한 행은 없어지고 경고도 없다.
        EditorSide side(scene);
        REQUIRE(side.Start(5));
        REQUIRE(side.Open());
        const ObjectHandle probe = FindProbe(*side.world, side.level);
        REQUIRE(!probe.IsNull());
        REQUIRE(side.world->With<ExpandedReferenceProbe>(
            probe, [&](ExpandedReferenceProbe& value) noexcept {
                value.single = WeakObjectRef<Object>(side.world->GetOwningActor(probe));
            }));
        REQUIRE(side.Save());
        auto kept = side.world->GetKeptReferenceCount(side.level);
        REQUIRE(kept);
        CHECK(kept.Value() == 0);
        CookOutput replaced(scene.env.allocator);
        REQUIRE(CookAsset(scene, cook.level, LevelId, replaced));
        CHECK(MissingWarnings(replaced) == 0);
    }
}

// 레벨을 저장한 뒤 prefab이 바뀌면 배치가 몇이든 경고 하나다. 스트리밍을 켜지 않은 레벨은 배치
// 자리가 쿠킹에 쓰이지 않으므로 알리지 않는다. 레벨을 다시 저장하면 사라진다.
TEST(PrefabStreamingCook_WarnsStalePlacements) {
    for (const bool streaming : {true, false}) {
        PlacementScene scene(streaming ? "prefab-streaming-stale" : "prefab-streaming-stale-off");
        REQUIRE(scene.ready);
        Guid keeper;
        REQUIRE(SaveStreamedPlacements(scene, streaming, keeper));
        REQUIRE(SetPartSetting(*scene.author, scene.authored, ChangedSetting));
        const ObjectHandle roots[] = {scene.authored};
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots), FixedId(PrefabId)));
        {
            CookRig cook(scene.env.allocator, scene.env.types);
            REQUIRE(cook.ready);
            CookOutput out(scene.env.allocator);
            layered_test::LogCount logged("recorded against an older revision of their asset");
            REQUIRE(logged.started);
            REQUIRE(CookAsset(scene, cook.level, LevelId, out));
            CHECK(StaleWarnings(out) == (streaming ? 1 : 0));
            CHECK(logged.Count() == (streaming ? 1 : 0));
        }

        {
            EditorSide side(scene);
            REQUIRE(side.Start(3));
            REQUIRE(side.Open());
            REQUIRE(side.Save());
        }

        CookRig cook(scene.env.allocator, scene.env.types);
        REQUIRE(cook.ready);
        CookOutput out(scene.env.allocator);
        REQUIRE(CookAsset(scene, cook.level, LevelId, out));
        CHECK(StaleWarnings(out) == 0);
    }
}

} // namespace rocks::prefab_streaming_cook_tests_file
