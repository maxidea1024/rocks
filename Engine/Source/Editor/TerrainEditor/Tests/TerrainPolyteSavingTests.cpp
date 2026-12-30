// 저장할 때 적는 Polyte 메시 묶음과 상세 패널의 상태 줄 시험이다(Docs/Design/Terrain 16.7절 TN15f5c
// — 에디터 데이터 빌드): 저장한 레벨의 지형만, 바뀐 묶음만, 끔, 자동 저장, 남은 병합, 모두 구멍인
// 묶음.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteGroupCounts.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TestSupport/Test.h>

#include "../Private/Panel/Proxy/TerrainPolyteStatusText.h"
#include "../Private/TerrainPolyteSaving.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::polyte_saving_tests_file {

using namespace service_support;
using State = TerrainPolyteGroupState;

namespace {

constexpr uint64 PolyteOtherLevel = 9901;
constexpr uint16 PolyteRaise = 700;
constexpr uint8 PolyteHole = 255;

// 주인과 region에 component 하나씩인 지형을 연 레벨에 놓고 Polyte를 켠 장면이다.
struct PolyteSavingScene {
    explicit PolyteSavingScene(AssetEnv& env) noexcept : setup(env) {
        ready = setup.Start(env, false) && setup.Register() && setup.OpenLevel() &&
                setup.SpawnTerrain(false).IsOk() &&
                setup.SpawnRegion(region, regionComponent).IsOk() && Enable(true);
    }

    bool Enable(bool isEnabled) noexcept {
        for (const ObjectHandle proxy : {setup.spawned.owner, region}) {
            if (!setup.GetWorld().With<TerrainProxy>(
                    proxy, [&](TerrainProxy& value) noexcept { value.enablePolyte = isEnabled; })) {
                return false;
            }
        }

        return true;
    }

    // 병합한 데이터를 change로 바꾸고 알린다.
    template <class Change>
    bool Edit(ObjectHandle component, Change&& change) noexcept {
        const auto changed = setup.GetWorld().With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept { return change(*value.EditData()); });
        return changed && changed.Value() &&
               setup.Subsystem()
                   .NotifyMergedDataChanged(OpsTerrainGuid(), component,
                                            TerrainMergeKind::Heightmap |
                                                TerrainMergeKind::Weightmap)
                   .IsOk();
    }

    bool Raise(ObjectHandle component) noexcept {
        return Edit(component, [](TerrainComponentEditData& data) noexcept {
            data.merged.heights[0] = static_cast<uint16>(data.merged.heights[0] + PolyteRaise);
            return true;
        });
    }

    // component를 모두 구멍으로 만든다.
    bool Cut(ObjectHandle component) noexcept {
        return Edit(component, [](TerrainComponentEditData& data) noexcept {
            TerrainMergedWeights holes;
            holes.layerInfo = EngineTerrainHoleLayerId;
            if (!holes.weights.TryResize(data.VertexCount())) {
                return false;
            }

            for (uint8& weight : holes.weights) {
                weight = PolyteHole;
            }

            return data.merged.weights.TryPushBack(Move(holes)).IsOk();
        });
    }

    // proxy에 적힌 묶음 가운데 첫 것이다.
    struct Saved {
        usize count = 0;
        AssetId level;
        IntVec2 firstCell{};
        ContentHash hash;
        bool isEmpty = false;
    };

    Saved Read(ObjectHandle proxy) noexcept {
        Saved saved;
        CHECK(setup.GetWorld().With<TerrainProxy>(proxy, [&](const TerrainProxy& value) noexcept {
            saved.count = value.polyteGroups.Size();
            if (saved.count != 0) {
                saved.level = value.polyteGroups[0].level.asset;
                saved.firstCell = value.polyteGroups[0].firstCell;
                saved.hash = value.polyteGroups[0].contentHash;
                saved.isEmpty = value.polyteGroups[0].isEmpty;
            }
        }));
        return saved;
    }

    uint32 Write() noexcept {
        return SaveTerrainPolyteGroups(setup.GetWorld(), FixedId(MainLevelId));
    }

    ServiceTerrainScene setup;
    ObjectHandle region{};
    ObjectHandle regionComponent{};
    bool ready = false;
};

} // namespace

// 레벨을 저장하면 그 레벨의 지형마다 지금 묶음을 적는다. 저장은 undo 기록이나 dirty를 남기지
// 않는다. 바뀐 묶음의 Actor만 고친다.
TEST(TerrainEditor_SavingWritesThePolyteGroups) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PolyteSavingScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    const ObjectHandle owner = setup.spawned.owner;
    CHECK(scene.Read(owner).count == 0);
    const usize undo = setup.History().UndoCount();
    REQUIRE(setup.level.SaveSettled());
    const auto first = scene.Read(owner);
    const auto region = scene.Read(scene.region);
    CHECK(first.count == 1 && first.level == FixedId(MainLevelId) && !first.isEmpty);
    CHECK(first.firstCell == IntVec2(0, 0));
    CHECK(region.count == 1 && region.level == FixedId(MainLevelId));
    CHECK(region.firstCell == IntVec2(1, 0));
    CHECK(!setup.LevelDirty() && setup.History().UndoCount() == undo);

    // 그대로면 쓰지 않는다.
    CHECK(scene.Write() == 0);
    REQUIRE(scene.Raise(setup.spawned.component));
    CHECK(scene.Write() == 1);
    CHECK(!(scene.Read(owner).hash == first.hash));
    CHECK(scene.Read(scene.region).hash == region.hash);

    // 다른 레벨을 저장할 때는 고치지 않는다.
    REQUIRE(scene.Raise(setup.spawned.component));
    const auto before = scene.Read(owner);
    CHECK(SaveTerrainPolyteGroups(setup.GetWorld(), FixedId(PolyteOtherLevel)) == 0);
    CHECK(scene.Read(owner).hash == before.hash);

    // 끄면 비운다.
    REQUIRE(scene.Enable(false));
    CHECK(scene.Write() == 2);
    CHECK(scene.Read(owner).count == 0 && scene.Read(scene.region).count == 0);
    CHECK(setup.EditorWarnings() == 0 && setup.EditorErrors() == 0);
}

// 자동 저장의 사본은 묶음을 고치지 않는다.
TEST(TerrainEditor_AutosaveKeepsThePolyteGroups) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PolyteSavingScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    setup.services.NotifySaving(FixedId(MainLevelId), true);
    CHECK(scene.Read(setup.spawned.owner).count == 0);
    setup.services.NotifySaving(FixedId(MainLevelId), false);
    const auto saved = scene.Read(setup.spawned.owner);
    CHECK(saved.count == 1);
    REQUIRE(scene.Raise(setup.spawned.component));
    setup.services.NotifySaving(FixedId(MainLevelId), true);
    CHECK(scene.Read(setup.spawned.owner).hash == saved.hash);
}

// 병합이 남은 지형은 앞의 묶음을 두고 Actor마다 Warning을 남긴다.
TEST(TerrainEditor_PolyteGroupsStayWhenTheMergeIsLeft) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PolyteSavingScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(scene.Write() == 2);
    const auto saved = scene.Read(setup.spawned.owner);
    REQUIRE(scene.Raise(setup.spawned.component));
    REQUIRE(setup.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap));
    CHECK(scene.Write() == 0);
    CHECK(scene.Read(setup.spawned.owner).hash == saved.hash);
    CHECK(setup.EditorWarnings() == 2 && setup.EditorErrors() == 0);
}

// 모두 구멍인 묶음은 그렇게 적는다. 메시를 선언하지 않는다(TerrainLevelTags).
TEST(TerrainEditor_PolyteGroupsOfHolesAreEmpty) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PolyteSavingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Cut(scene.regionComponent));
    CHECK(scene.Write() == 2);
    CHECK(scene.Read(scene.region).isEmpty);
    CHECK(!scene.Read(scene.setup.spawned.owner).isEmpty);
}

// 상태 줄은 그릴 수 있는 수와 전체 수, 이어서 0이 아닌 상태마다의 수다.
TEST(TerrainEditor_PolyteStatusText) {
    using panel_support::PanelShowsAs;
    TerrainPolyteGroupCounts counts;
    const auto of = [&](State state) noexcept -> uint32& {
        return counts.groups[static_cast<usize>(state)];
    };
    CHECK(TerrainPolyteStatusText(counts).IsEmpty());
    of(State::Empty) = 2;
    CHECK(TerrainPolyteStatusText(counts).IsEmpty());
    of(State::Ready) = 12;
    CHECK(PanelShowsAs(TerrainPolyteStatusText(counts), "Ready 12 of 12"));
    of(State::Stale) = 3;
    of(State::Loading) = 1;
    CHECK(
        PanelShowsAs(TerrainPolyteStatusText(counts), "Ready 12 of 16, 3 need a save, 1 loading"));
    counts = {};
    of(State::Missing) = 1;
    of(State::Mixed) = 2;
    of(State::DrawDistance) = 3;
    of(State::Hidden) = 4;
    of(State::Checking) = 5;
    CHECK(PanelShowsAs(TerrainPolyteStatusText(counts),
                       "Ready 0 of 15, 1 without a mesh, 2 with mixed draw settings, 3 with a "
                       "draw distance, 4 hidden, 5 checking"));
}

} // namespace rocks::test::terrain_editor::polyte_saving_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
