#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "RecordingNavigation.h"
#include "TryoutCellsTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellRecord.generated.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <string.h>

// 저장하는 navmesh에 드는 층의 시험이다(Docs/Design/Navigation 8.8·8.10절 NV9d): 레벨 저장과
// Tryout이 저장 navmesh에 들지 않는 층의 Actor를 navigation에 넘기고, 셀의 baseNavigation이 같은
// 판정을 따르고, 층을 읽지 못하면 저장된 데이터를 그대로 둔다. 펼친 배치의 시험은
// PrefabStreamingDescriptorTests에 있다.
namespace rocks::level_navigation_layers_tests_file {

using namespace level_cell_cook_test;
using namespace level_embed_test;
using namespace tryout_cells_test;
using cooked_streaming_level_test::CookedStreamingLevel;
using cooked_streaming_level_test::LinkStrong;
using cooked_streaming_level_test::SetSpatial;
using level_navigation_test::RecordingNavigation;

namespace {

// LayeredActors의 맵 층 번호다.
constexpr uint16 RainIndex = 1;
constexpr uint16 NightIndex = 0;
constexpr uint8 FirstBytes[] = {1, 2, 3, 4};
constexpr uint8 SecondBytes[] = {9, 8};

// 저장하는 navmesh에 드는 층 목록 끝에 층을 더한다.
bool ListBaseLayer(DescriptorScene& scene, uint64 layer) noexcept {
    bool added = false;
    return scene.Settings([&](WorldStreamingSettings& value) noexcept {
        SoftObjectRef<Object> entry(scene.env.allocator);
        added = entry.TryAssign(FixedId(layer), "").IsOk() &&
                value.baseNavigationLayers.TryPushBack(Move(entry)).IsOk();
    }) && added;
}

// 층이 섞인 스트리밍 레벨이다. 맵 층은 Night와 Rain이다.
struct LayeredActors {
    ObjectHandle bare;
    ObjectHandle night;
    // 같은 칸에 있는 다른 Night Actor와, 공간 밖 Night Actor다.
    ObjectHandle otherNight;
    ObjectHandle dungeon;
    ObjectHandle rain;
    ObjectHandle both;
    // 강한 참조로 묶인 Night Actor와 층 없는 Actor다.
    ObjectHandle mixedNight;
    ObjectHandle mixedBare;
    bool made = false;
};

LayeredActors MakeLayeredActors(DescriptorScene& scene) noexcept {
    LayeredActors actors;
    if (!EnableStreaming(scene) || !AddMapLayer(scene, NightId, 0) ||
        !AddMapLayer(scene, RainId, 0)) {
        return actors;
    }

    actors.bare = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    actors.night = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    actors.otherNight = PointActor<Actor>(scene, Vec3d(200.0, 0.0, 0.0));
    actors.dungeon = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    actors.rain = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    actors.both = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    actors.mixedNight = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    actors.mixedBare = PointActor<Actor>(scene, Vec3d(5200.0, 0.0, 0.0));
    const uint64 night[] = {NightId};
    const uint64 rain[] = {RainId};
    const uint64 both[] = {NightId, RainId};
    actors.made =
        !actors.bare.IsNull() && !actors.mixedBare.IsNull() &&
        SetLayers(scene, actors.night, night) && SetLayers(scene, actors.otherNight, night) &&
        SetLayers(scene, actors.dungeon, night) && SetSpatial(scene, actors.dungeon, false) &&
        SetLayers(scene, actors.rain, rain) && SetLayers(scene, actors.both, both) &&
        SetLayers(scene, actors.mixedNight, night) &&
        LinkStrong(scene, actors.mixedNight, actors.mixedBare);
    return actors;
}

// 바뀐 것이 없어도 Main 레벨을 저장한다.
bool SaveAgain(DescriptorScene& scene) noexcept {
    return scene.set.SetDirty(FixedId(MainId), true).IsOk() && scene.Save().IsOk();
}

// actual이 expected와 같은 Actor들인지다(순서는 보지 않는다. expected는 겹치지 않는다).
bool SameActors(const Array<ObjectHandle>& actual, Span<const ObjectHandle> expected) noexcept {
    bool same = actual.Size() == expected.Size();
    for (const ObjectHandle actor : expected) {
        bool found = false;
        for (const ObjectHandle listed : actual) {
            found = found || listed == actor;
        }

        same = same && found;
    }

    return same;
}

// Main 레벨이 저장한 navigation 데이터가 expected인지다.
bool StoredBytesAre(DescriptorScene& scene, Span<const uint8> expected) noexcept {
    const LevelAsset* asset = scene.Asset();
    const EditorPackageInfo* info = scene.set.Find(FixedId(MainId));
    if (asset == nullptr || info == nullptr || info->store == nullptr ||
        asset->navigationData.IsEmpty() || asset->navigationCodec != WorldBodyCodec::None) {
        return false;
    }

    auto bytes = info->store->ReadBulk(asset->navigationData);
    return bytes && bytes.Value().Size() == expected.Size() &&
           memcmp(bytes.Value().Data(), expected.Data(), expected.Size()) == 0;
}

bool AttachRoot(DescriptorScene& scene, ObjectHandle child, ObjectHandle parent) noexcept {
    return Done(
        scene.world->With<SceneComponent>(RootOf(scene, child), [&](SceneComponent& root) noexcept {
            return root.AttachTo(RootOf(scene, parent)).IsOk();
        }));
}

// 층 Night의 패키지를 닫고 파일을 지운다. 색인은 그대로라 그 층은 읽지 못하는 에셋이 된다.
bool BreakNight(DescriptorScene& scene) noexcept {
    if (scene.set.Find(FixedId(NightId)) != nullptr && !scene.set.Close(FixedId(NightId))) {
        return false;
    }

    scene.project.files.Remove("Layers/Night.rasset");
    return true;
}

} // namespace

// 목록이 비면 층에 든 Actor를 모두 뺀다. 층이 섞인 묶음은 층과 무관하므로 남는다.
TEST(LevelNavigationLayers_SaveLeavesOutLayeredActors) {
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-layers");
    REQUIRE(scene.ready);
    const LayeredActors actors = MakeLayeredActors(scene);
    REQUIRE(actors.made);
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(SaveAgain(scene));
    REQUIRE(navigation.exports == 1u);
    const ObjectHandle layered[] = {actors.night, actors.otherNight, actors.dungeon, actors.rain,
                                    actors.both};
    CHECK(SameActors(navigation.exportExcluded, layered));

    // 목록에 든 층이 하나라도 있으면 남는다.
    REQUIRE(ListBaseLayer(scene, RainId));
    REQUIRE(SaveAgain(scene));
    REQUIRE(navigation.exports == 2u);
    const ObjectHandle nightOnly[] = {actors.night, actors.otherNight, actors.dungeon};
    CHECK(SameActors(navigation.exportExcluded, nightOnly));

    // 사본 저장도 같은 Actor를 뺀다.
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()));
    REQUIRE(copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));
    REQUIRE(SaveLevelCopy(scene.env.allocator, scene.set, *scene.world, scene.level,
                          FixedId(MainId), copyPath.View()));
    REQUIRE(navigation.exports == 3u);
    CHECK(SameActors(navigation.exportExcluded, nightOnly));

    REQUIRE(ListBaseLayer(scene, NightId));
    REQUIRE(SaveAgain(scene));
    REQUIRE(navigation.exports == 4u);
    CHECK(navigation.exportExcluded.IsEmpty());
}

// 셀을 나누지 않는 층과 스트리밍을 끈 레벨은 아무것도 빼지 않는다.
TEST(LevelNavigationLayers_OnlyRuntimeLayersOfStreamedLevels) {
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-layer-kinds");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, 0));
    REQUIRE(AddMapLayer(scene, MissingLayerId, 0));
    const ObjectHandle night = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle missing = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle unlisted = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!night.IsNull());
    REQUIRE(!missing.IsNull());
    REQUIRE(!unlisted.IsNull());
    const uint64 nightLayers[] = {NightId};
    const uint64 missingLayers[] = {MissingLayerId};
    // Rain은 맵 층이 아니다.
    const uint64 unlistedLayers[] = {RainId};
    REQUIRE(SetLayers(scene, night, nightLayers));
    REQUIRE(SetLayers(scene, missing, missingLayers));
    REQUIRE(SetLayers(scene, unlisted, unlistedLayers));
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(SaveAgain(scene));
    REQUIRE(navigation.exports == 1u);
    const ObjectHandle expected[] = {night};
    CHECK(SameActors(navigation.exportExcluded, expected));

    REQUIRE(scene.SaveLayerType(NightId, WorldLayerType::Editor));
    REQUIRE(SaveAgain(scene));
    REQUIRE(navigation.exports == 2u);
    CHECK(navigation.exportExcluded.IsEmpty());

    REQUIRE(scene.SaveLayerType(NightId, WorldLayerType::Runtime));
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = false; }));
    REQUIRE(SaveAgain(scene));
    REQUIRE(navigation.exports == 3u);
    CHECK(navigation.exportExcluded.IsEmpty());
}

// 굽는 레벨 인스턴스는 쿠킹한 레벨에 남지 않으므로, 거기 붙은 Actor의 층을 섞지 않는다. 따로 읽는
// 인스턴스는 남으므로 섞는다. 저장이 뺀 것과 쿠킹한 셀의 표지가 같다.
TEST(LevelNavigationLayers_EmbeddedInstancesDoNotMixLayers) {
    for (const bool embedded : {true, false}) {
        RecordingNavigation navigation;
        DescriptorScene scene(embedded ? "level-navigation-layer-embedded"
                                       : "level-navigation-layer-standalone");
        REQUIRE(scene.ready);
        REQUIRE(EnableStreaming(scene));
        REQUIRE(AddMapLayer(scene, NightId, 0));
        const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
        REQUIRE(!inner.level.IsNull());
        const ObjectHandle inside = SpawnIn<Actor>(scene, inner.level);
        REQUIRE(!inside.IsNull());
        REQUIRE(!scene.AddScene<world_fixture::SaveComponent>(inside, Vec3d(100.0, 0.0, 0.0), true)
                     .IsNull());
        REQUIRE(SaveInner(scene, inner));

        // Night 부모 아래 층 없는 인스턴스가 있고, 그 아래 다시 Night Actor가 있다.
        const ObjectHandle parent = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
        const ObjectHandle instance = embedded
                                          ? EmbedAt(scene, scene.level, InnerId, Transform{})
                                          : StandaloneAt(scene, scene.level, InnerId, Transform{});
        const ObjectHandle child = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
        REQUIRE(!parent.IsNull());
        REQUIRE(!instance.IsNull());
        REQUIRE(!child.IsNull());
        const uint64 night[] = {NightId};
        REQUIRE(SetLayers(scene, parent, night));
        REQUIRE(SetLayers(scene, child, night));
        REQUIRE(AttachRoot(scene, instance, parent));
        REQUIRE(AttachRoot(scene, child, instance));
        REQUIRE(scene.world->SetNavigationSystem(&navigation));
        REQUIRE(SaveAgain(scene));
        REQUIRE(navigation.exports > 0u);
        const ObjectHandle layered[] = {parent, child};
        CHECK(SameActors(navigation.exportExcluded, embedded ? Span<const ObjectHandle>(layered)
                                                             : Span<const ObjectHandle>()));

        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        CookedStreamingLevel level(scene, cooked, 1);
        REQUIRE(level.asset != nullptr);
        bool leftOut = false;
        for (const StreamingCellRecord& cell : level.asset->streamingCells) {
            const bool nightOnly = cell.layers.Size() == 1 && cell.layers[0] == NightIndex;
            CHECK(cell.baseNavigation == !nightOnly);
            leftOut = leftOut || nightOnly;
        }

        CHECK(leftOut == embedded);
    }
}

// 저장이 읽으려고 연 층 패키지는 닫고, 열려 있던 것은 그대로 둔다.
TEST(LevelNavigationLayers_SaveClosesTheLayersItOpened) {
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-layer-close");
    REQUIRE(scene.ready);
    REQUIRE(MakeLayeredActors(scene).made);
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(scene.set.Open(FixedId(RainId)));
    if (scene.set.Find(FixedId(NightId)) != nullptr) {
        REQUIRE(scene.set.Close(FixedId(NightId)));
    }

    REQUIRE(SaveAgain(scene));
    CHECK(navigation.exportExcluded.Size() == 5u);
    CHECK(scene.set.Find(FixedId(NightId)) == nullptr);
    CHECK(scene.set.Find(FixedId(RainId)) != nullptr);
}

// 층을 읽지 못하면 알리고 저장된 데이터를 그대로 둔다. 레벨 저장은 막지 않는다. 층에 든 Actor가
// 없으면 층을 읽지 않으므로 상관없다.
TEST(LevelNavigationLayers_UnreadableLayerKeepsStoredData) {
    RecordingNavigation navigation;
    DescriptorLogs logs("could not be listed");
    REQUIRE(logs.started);
    DescriptorScene scene("level-navigation-layer-broken");
    REQUIRE(scene.ready);
    const LayeredActors actors = MakeLayeredActors(scene);
    REQUIRE(actors.made);
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(FirstBytes)));
    REQUIRE(SaveAgain(scene));
    REQUIRE(StoredBytesAre(scene, FirstBytes));
    logs.Pump();
    CHECK(logs.counter.warnings == 0u);

    REQUIRE(BreakNight(scene));
    navigation.exportBytes.Clear();
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(SecondBytes)));
    REQUIRE(SaveAgain(scene));
    logs.Pump();
    CHECK(logs.counter.warnings == 1u);
    CHECK(navigation.exports == 1u);
    CHECK(StoredBytesAre(scene, FirstBytes));

    for (const ObjectHandle actor : {actors.night, actors.otherNight, actors.dungeon, actors.rain,
                                     actors.both, actors.mixedNight}) {
        REQUIRE(SetLayers(scene, actor, {}));
    }

    REQUIRE(SaveAgain(scene));
    logs.Pump();
    CHECK(logs.counter.warnings == 1u);
    CHECK(navigation.exports == 2u);
    CHECK(navigation.exportExcluded.IsEmpty());
    CHECK(StoredBytesAre(scene, SecondBytes));
}

// Tryout은 저장과 같은 Actor를 빼고, 쿠킹과 Tryout의 셀은 목록에 든 층을 저장하는 navmesh에 드는
// 것으로 적는다.
TEST(LevelNavigationLayers_CellsAndTryoutFollowTheList) {
    RecordingNavigation navigation;
    TryoutCellsScene tryout("level-navigation-layer-cells");
    REQUIRE(tryout.ready);
    DescriptorScene& scene = tryout.scene;
    const LayeredActors actors = MakeLayeredActors(scene);
    REQUIRE(actors.made);
    REQUIRE(ListBaseLayer(scene, RainId));
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(SaveAgain(scene));
    const ObjectHandle expected[] = {actors.night, actors.otherNight, actors.dungeon};
    REQUIRE(SameActors(navigation.exportExcluded, expected));
    navigation.exportExcluded.Clear();
    REQUIRE(tryout.Encode());
    CHECK(navigation.exports == 2u);
    CHECK(SameActors(navigation.exportExcluded, expected));

    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);
    REQUIRE(tryout.Prepare(nullptr));
    const Array<StreamingCellRecord>& cells = level.asset->streamingCells;
    REQUIRE(tryout.cells.records.Size() == cells.Size());
    usize leftOut = 0;
    usize listed = 0;
    for (usize index = 0; index < cells.Size(); ++index) {
        bool rain = false;
        for (const uint16 layer : cells[index].layers) {
            rain = rain || layer == RainIndex;
        }

        const bool base = cells[index].layers.IsEmpty() || rain;
        CHECK(cells[index].baseNavigation == base);
        CHECK(tryout.cells.records[index].baseNavigation == base);
        leftOut += base ? 0u : 1u;
        listed += rain ? 1u : 0u;
    }

    // Night만 든 셀은 공간 안과 밖에 하나씩이고, Rain이 든 셀은 둘(Rain, Night와 Rain)이다.
    CHECK(leftOut == 2u);
    CHECK(listed == 2u);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집하려고 연 주 레벨은 저장한 데이터와, 저장이 뺀 Actor를 navigation에 넘긴다(Docs/Design/
// Navigation 15.4절).
TEST(LevelNavigationLayers_OpeningPassesTheStoredData) {
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-layer-open");
    REQUIRE(scene.ready);
    const LayeredActors actors = MakeLayeredActors(scene);
    REQUIRE(actors.made);
    const ObjectHandle layered[] = {actors.night, actors.otherNight, actors.dungeon, actors.rain,
                                    actors.both};
    Guid entities[5] = {};
    for (usize i = 0; i < 5; ++i) {
        entities[i] = scene.world->GetEntityId(layered[i]);
    }

    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(FirstBytes)));
    REQUIRE(SaveAgain(scene));
    REQUIRE(StoredBytesAre(scene, FirstBytes));
    CHECK(navigation.adoptions == 0u);
    CHECK(navigation.refreshes == 0u);

    scene.StopWorld();
    REQUIRE(scene.StartWorld(2, &navigation));
    CHECK(navigation.adoptions == 1u);
    CHECK(navigation.adopted.Size() == sizeof(FirstBytes) &&
          memcmp(navigation.adopted.Data(), FirstBytes, sizeof(FirstBytes)) == 0);
    CHECK(navigation.refreshes == 1u);
    ObjectHandle opened[5];
    for (usize i = 0; i < 5; ++i) {
        opened[i] = scene.world->FindActorByEntityId(entities[i]);
        REQUIRE(!opened[i].IsNull());
    }

    CHECK(SameActors(navigation.refreshed, opened));
    // 여는 일은 레벨을 바꾸지 않는다.
    const EditorPackageInfo* info = scene.set.Find(FixedId(MainId));
    CHECK(info != nullptr && !info->dirty);
}

// 저장은 남은 tile을 지은 뒤 내보내고, 데이터가 레벨보다 낡았는지를 데이터와 따로
// 적는다(Docs/Design/ Navigation 15.6절의 표).
TEST(LevelNavigationSave_MarksOutdatedData) {
    RecordingNavigation navigation;
    DescriptorLogs logs("is saved as outdated");
    REQUIRE(logs.started);
    DescriptorScene scene("level-navigation-save-mark");
    REQUIRE(scene.ready);
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(FirstBytes)));
    NavigationBuildStatus fresh;
    NavigationBuildStatus pending;
    pending.pending = true;
    pending.remainingTiles = 3;
    NavigationBuildStatus waiting;
    waiting.waitingForGeometry = true;
    NavigationBuildStatus cancelled;
    cancelled.cancelled = true;
    NavigationBuildStatus neverBuilt;
    neverBuilt.neverBuilt = true;
    const struct {
        NavigationBuildStatus status;
        ErrorCode error;
        uint32 pendingTiles;
        // 앞 행이 남긴 표시가 옛 표시다.
        bool outdated;
        // 이번 저장이 한 일이다.
        SavedLevelNavigation saved;
    } rows[] = {{pending, ErrorCode::None, 0, true, SavedLevelNavigation::Outdated},
                {fresh, ErrorCode::None, 0, false, SavedLevelNavigation::Current},
                {fresh, ErrorCode::None, 2, true, SavedLevelNavigation::Outdated},
                // 내보내지 못하고 낡았다고 볼 까닭도 없으면 옛 표시 그대로다.
                {fresh, ErrorCode::NotReady, 0, true, SavedLevelNavigation::Kept},
                {fresh, ErrorCode::OutOfMemory, 0, true, SavedLevelNavigation::Kept},
                {waiting, ErrorCode::NotReady, 0, true, SavedLevelNavigation::Kept},
                {fresh, ErrorCode::None, 0, false, SavedLevelNavigation::Current},
                {fresh, ErrorCode::NotReady, 0, false, SavedLevelNavigation::Kept},
                // 여는 중인 레벨이다. 형상을 기다리는 것만으로는 옛 데이터가 낡지 않는다.
                {waiting, ErrorCode::NotReady, 0, false, SavedLevelNavigation::Kept},
                {pending, ErrorCode::NotReady, 0, true, SavedLevelNavigation::Outdated},
                {fresh, ErrorCode::None, 0, false, SavedLevelNavigation::Current},
                {waiting, ErrorCode::None, 0, true, SavedLevelNavigation::Outdated},
                {fresh, ErrorCode::None, 0, false, SavedLevelNavigation::Current},
                {cancelled, ErrorCode::None, 0, true, SavedLevelNavigation::Outdated},
                {fresh, ErrorCode::None, 0, false, SavedLevelNavigation::Current},
                {neverBuilt, ErrorCode::NotReady, 0, true, SavedLevelNavigation::Outdated}};
    uint32 saves = 0;
    uint64 warnings = 0;
    for (const auto& row : rows) {
        navigation.status = row.status;
        navigation.exportError = row.error;
        navigation.exportPending = row.pendingTiles;
        REQUIRE(scene.set.SetDirty(FixedId(MainId), true));
        const Result<LevelSaveResult> saved = scene.Save();
        REQUIRE(saved);
        CHECK(saved.Value().navigation == row.saved);
        ++saves;
        // 내보내기 앞에서 한 번 기다린다.
        CHECK(navigation.finishes == saves);
        CHECK(navigation.finishesBeforeExport == saves);
        CHECK(navigation.finishMilliseconds > 0u);
        const LevelAsset* asset = scene.Asset();
        REQUIRE(asset != nullptr);
        CHECK(asset->navigationOutdated == row.outdated);
        CHECK(StoredBytesAre(scene, FirstBytes));
        warnings += row.outdated && row.error == ErrorCode::None ? 1u : 0u;
    }

    logs.Pump();
    CHECK(logs.counter.warnings == warnings);

    // navigation system이 없으면 옛 표시 그대로다.
    REQUIRE(scene.world->SetNavigationSystem(nullptr));
    REQUIRE(SaveAgain(scene));
    REQUIRE(scene.Asset() != nullptr);
    CHECK(scene.Asset()->navigationOutdated);

    // 걷는 영역이 없으면 데이터도 표시도 비운다.
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    navigation.status = neverBuilt;
    navigation.exportError = ErrorCode::None;
    navigation.exportBytes.Clear();
    REQUIRE(SaveAgain(scene));
    REQUIRE(scene.Asset() != nullptr);
    CHECK(!scene.Asset()->navigationOutdated);
    CHECK(scene.Asset()->navigationData.IsEmpty());
}

// 자동 저장이 쓰는 사본 저장은 기다리지 않고, 메모리의 표시를 바꾸지 않는다.
TEST(LevelNavigationSave_CopiesDoNotWait) {
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-save-copy");
    REQUIRE(scene.ready);
    REQUIRE(scene.world->SetNavigationSystem(&navigation));
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(FirstBytes)));
    REQUIRE(SaveAgain(scene));
    const uint32 finishes = navigation.finishes;
    navigation.status.pending = true;
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()));
    REQUIRE(copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));
    REQUIRE(SaveLevelCopy(scene.env.allocator, scene.set, *scene.world, scene.level,
                          FixedId(MainId), copyPath.View()));
    CHECK(navigation.finishes == finishes);
    CHECK(navigation.exports == 2u);
    REQUIRE(scene.Asset() != nullptr);
    CHECK(!scene.Asset()->navigationOutdated);
}

// 낡은 것으로 적힌 데이터는 다시 열 때 그렇게 넘긴다.
TEST(LevelNavigationSave_OpeningPassesTheMark) {
    for (const bool outdated : {false, true}) {
        RecordingNavigation navigation;
        DescriptorScene scene(outdated ? "level-navigation-open-old" : "level-navigation-open-new");
        REQUIRE(scene.ready);
        REQUIRE(scene.world->SetNavigationSystem(&navigation));
        REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(FirstBytes)));
        navigation.status.pending = outdated;
        REQUIRE(SaveAgain(scene));
        scene.StopWorld();
        navigation.adoptedOutdated = !outdated;
        REQUIRE(scene.StartWorld(2, &navigation));
        CHECK(navigation.adoptions == 1u);
        CHECK(navigation.adoptedOutdated == outdated);
    }
}

// 층이 없거나 데이터가 없는 레벨은 알릴 것이 없다. 층을 읽지 못하면 Warning 뒤 데이터만 넘긴다.
TEST(LevelNavigationLayers_OpeningWithoutLayersOrData) {
    RecordingNavigation navigation;
    DescriptorLogs logs("could not be listed");
    REQUIRE(logs.started);
    DescriptorScene scene("level-navigation-layer-open-plain");
    REQUIRE(scene.ready);
    scene.StopWorld();
    REQUIRE(scene.StartWorld(2, &navigation));
    CHECK(navigation.adoptions == 1u);
    CHECK(navigation.adopted.IsEmpty());
    CHECK(navigation.refreshes == 0u);

    REQUIRE(MakeLayeredActors(scene).made);
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(SecondBytes)));
    REQUIRE(SaveAgain(scene));
    REQUIRE(BreakNight(scene));
    logs.Pump();
    REQUIRE(logs.counter.warnings == 0u);
    scene.StopWorld();
    REQUIRE(scene.StartWorld(3, &navigation));
    logs.Pump();
    CHECK(logs.counter.warnings == 1u);
    CHECK(navigation.adoptions == 2u);
    CHECK(navigation.adopted.Size() == sizeof(SecondBytes));
    CHECK(navigation.refreshes == 0u);
}
#endif

} // namespace rocks::level_navigation_layers_tests_file
