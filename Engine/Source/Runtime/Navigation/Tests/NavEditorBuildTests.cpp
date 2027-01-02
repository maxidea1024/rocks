// 편집 World가 편집을 따라 navmesh를 짓는 시험이다(Docs/Design/Navigation 15.5·15.8절). worker를
// 쓰는 시험도 job이 끝나기를 기다린 뒤 Tick하므로 결과가 시간에 기대지 않는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "NavEditorLevelFixture.h"
#include "NavMapSettingsTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Task/WorkerScheduler.h>
#include <World/Navigation/NavigationBuildStatus.h>

namespace rocks::test::nav_editor_build_tests_file {

using namespace nav_editor_level_fixture;
using namespace nav_level_attach_fixture;
using namespace nav_map_settings_test_support;
using namespace nav_streamed_level_fixture;
using nav_late::NavLateComponent;

namespace {

constexpr uint32 NoTimeLimit = NumericLimits<uint32>::Max();
// 경계 바뀜 뒤의 지연(0.5초)과 가장 긴 짓기를 더한 것보다 길다.
constexpr int RestTicks = 160;
constexpr uint32 WorkerCount = 2;
constexpr const char* OneTilePerFrameLayer = R"({
  "Navigation": { "editorTileCollectMilliseconds": 0 }
})";

// 할 일이 없어 편집기가 쉴 때까지 Tick한다.
bool Rest(EditorLevel& editor) noexcept {
    for (int i = 0; i < RestTicks; ++i) {
        editor.Navigation().WaitForTileJobs();
        if (!editor.fixture.Tick()) {
            return false;
        }

        if (!editor.Navigation().WantsEditorFrame()) {
            return true;
        }
    }

    return false;
}

// 저장본으로 열고 형상도 다 온 레벨이다.
bool OpenArrived(EditorLevel& editor, const Array<uint8>& stored) noexcept {
    return OpenScene(editor, stored) && editor.Arrive(editor.first) &&
           editor.Arrive(editor.second) && Rest(editor) && editor.IsUntouched();
}

// 저장본 없이 연 레벨이다. 형상은 다 왔고 지은 navmesh는 없다.
bool OpenUnbuilt(EditorLevel& editor) noexcept {
    return editor.ready && editor.Open({}, &AddScene) && editor.Arrive(editor.first) &&
           editor.Arrive(editor.second) && Rest(editor);
}

// navmesh의 높이 범위를 넓히는 경계 volume이다. tile 자리가 달라져 옆에 새로 짓게 된다.
bool AddLowerBounds(EditorLevel& editor) noexcept {
    return editor.fixture.world
        ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
            Transform(Quatd::Identity(), Vec3d(0.0, 0.0, -1000.0), WideVolumeScale), editor.level))
        .IsOk();
}

NavigationBuildStatus StatusOf(EditorLevel& editor) noexcept {
    return editor.Navigation().BuildStatus();
}

// 떨어진 경계 volume 셋이다. 가운데 것을 움직여도 합친 상자는 그대로라 tile 자리가 바뀌지 않는다.
struct BoundsIslands {
    // 넓은 바닥 위에 놓는다(EditorLevel::Open의 build).
    bool Add(EditorLevel& editor) noexcept {
        if (!editor.fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                                   Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ), editor.level)) {
            return false;
        }

        for (const Vec3d& center : {SouthWest, NorthEast, Vec3d::Zero()}) {
            auto volume = editor.fixture.world->SpawnActor<NavMeshBoundsVolume>(
                SpawnParams::At(Transform(Quatd::Identity(), center, IslandScale), editor.level));
            if (!volume) {
                return false;
            }

            middle = volume.Value();
        }

        return true;
    }

    // 저장본이다. 설정 문맥이 이 스레드에 묶이므로 시험할 EditorLevel보다 먼저 만든다.
    Array<uint8> Saved() noexcept {
        return SavedLevel([this](EditorLevel& target) noexcept { return Add(target); });
    }

    // 저장본으로 연다.
    bool Open(EditorLevel& editor, const Array<uint8>& stored) noexcept {
        const auto build = [this](EditorLevel& target) noexcept { return Add(target); };
        return editor.ready && !stored.IsEmpty() && editor.Open(stored.View(), build) &&
               Rest(editor) && editor.IsUntouched();
    }

    // 가운데 것을 비어 있던 구석으로 옮긴다.
    bool MoveMiddle(EditorLevel& editor) noexcept {
        World& world = *editor.fixture.world;
        auto box =
            world.With<NavMeshBoundsVolume>(middle, [](NavMeshBoundsVolume& volume) noexcept {
                return volume.BoundsComponentHandle();
            });
        if (!box) {
            return false;
        }

        auto moved = world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            return value.SetRelativeLocation(NorthWest).IsOk();
        });
        return moved && moved.Value();
    }

    static inline const Vec3d IslandScale{5.0, 5.0, 3.0};
    ObjectHandle middle;
};

// 지금 navmesh의 tile이 처음부터 지은 것과 모두 같은지다. MatchesRebuild와 달리 저장본에 들지 않는
// 경계 밖의 tile도 본다. 끝나면 navmesh는 새로 지은 것이다.
bool TilesMatchRebuild(EditorLevel& editor) noexcept {
    const Array<uint8> followed = TileBytes(editor.Navigation().AgentNavMesh(0));
    return editor.Navigation().Rebuild().IsOk() &&
           SameBytes(followed, TileBytes(editor.Navigation().AgentNavMesh(0)));
}

} // namespace

TEST(NavEditorBuild_RequestedBuildIsSpreadOverFrames) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    // 자동 갱신을 꺼도 요청한 것은 짓는다.
    editor.Navigation().SetAutoUpdate(false);
    REQUIRE(editor.Navigation().RequestBuild());
    CHECK(StatusOf(editor).building);
    CHECK(editor.Navigation().WantsEditorFrame());
    REQUIRE(editor.fixture.Tick());
    CHECK(editor.Navigation().BuildCount() == 0u);
    CHECK(StatusOf(editor).remainingTiles > 0u);
    // 짓는 동안에도 앞의 navmesh를 쓴다.
    CHECK(HasFloorAt(editor.Navigation(), Vec3d::Zero()));
    CHECK(editor.ExportError() == ErrorCode::None);

    REQUIRE(Rest(editor));
    CHECK(editor.Navigation().BuildCount() == 1u);
    CHECK(!StatusOf(editor).building);
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(SameBytes(editor.Exported(), stored));
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_FirstBuildWaitsForGeometry) {
    EditorLevel editor;
    REQUIRE(editor.ready);
    REQUIRE(editor.Open({}, &AddScene));
    REQUIRE(editor.fixture.Tick());
    CHECK(StatusOf(editor).neverBuilt);
    CHECK(!editor.Navigation().WantsEditorFrame());

    REQUIRE(editor.Navigation().RequestBuild());
    for (int i = 0; i < 4; ++i) {
        REQUIRE(editor.fixture.Tick());
    }

    CHECK(editor.Navigation().TileRebuildCount() == 0u);
    CHECK(StatusOf(editor).building);
    REQUIRE(editor.Arrive(editor.first) && editor.Arrive(editor.second));
    REQUIRE(editor.fixture.Tick());
    // 다 지을 때까지 저장할 navmesh가 없다.
    CHECK(editor.ExportError() == ErrorCode::NotReady);
    REQUIRE(Rest(editor));
    CHECK(editor.Navigation().BuildCount() == 1u);
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(!HasFloorAt(editor.Navigation(), SouthWest));
    CHECK(editor.MatchesRebuild());

    // 이제 편집을 따라간다.
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    REQUIRE(Rest(editor));
    CHECK(HasFloorAt(editor.Navigation(), SouthWest));
    CHECK(!HasFloorAt(editor.Navigation(), MovedTo));
}

TEST(NavEditorBuild_ChangedLayoutIsBuiltAtTheSide) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    const Array<uint8> before = TileBytes(editor.Navigation().AgentNavMesh(0));
    REQUIRE(AddLowerBounds(editor));
    // 경계를 끄는 동안 되풀이하지 않도록 0.5초 기다린다.
    REQUIRE(editor.fixture.Tick());
    CHECK(StatusOf(editor).pending);
    CHECK(StatusOf(editor).remainingTiles == 0u);
    for (int i = 0; i < RestTicks && StatusOf(editor).remainingTiles == 0u; ++i) {
        REQUIRE(editor.fixture.Tick());
    }

    // 저절로 시작한 짓기다. 다 지을 때까지 앞의 navmesh 그대로다.
    REQUIRE(StatusOf(editor).remainingTiles > 0u);
    CHECK(!StatusOf(editor).building);
    CHECK(SameBytes(TileBytes(editor.Navigation().AgentNavMesh(0)), before));
    CHECK(editor.ExportError() == ErrorCode::None);

    // 짓는 중의 편집은 새 navmesh에 들어간다.
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    REQUIRE(editor.fixture.Tick());
    CHECK(SameBytes(TileBytes(editor.Navigation().AgentNavMesh(0)), before));
    REQUIRE(Rest(editor));
    CHECK(editor.Navigation().BuildCount() == 1u);
    CHECK(HasFloorAt(editor.Navigation(), SouthWest));
    CHECK(!HasFloorAt(editor.Navigation(), MovedTo));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_CancelKeepsTheEdits) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    // 요청하지 않았으면 할 일이 없다.
    editor.Navigation().CancelBuild();
    CHECK(!StatusOf(editor).cancelled);

    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(editor.fixture.Tick());
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    REQUIRE(editor.fixture.Tick());
    REQUIRE(StatusOf(editor).remainingTiles > 0u);
    editor.Navigation().CancelBuild();
    CHECK(StatusOf(editor).cancelled);
    CHECK(!StatusOf(editor).building);
    REQUIRE(Rest(editor));
    CHECK(editor.Navigation().BuildCount() == 0u);
    CHECK(editor.Navigation().TileRebuildCount() <
          static_cast<uint64>(editor.Navigation().AgentNavMesh(0).TileCount()));
    CHECK(HasFloorAt(editor.Navigation(), SouthWest));
    CHECK(!HasFloorAt(editor.Navigation(), MovedTo));
    // 편집을 다 지어도 그만둔 짓기는 남는다.
    CHECK(!StatusOf(editor).pending);
    CHECK(StatusOf(editor).cancelled);

    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_CancelAtTheSideKeepsTheNavMesh) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    const Array<uint8> before = TileBytes(editor.Navigation().AgentNavMesh(0));
    REQUIRE(AddLowerBounds(editor));
    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(editor.fixture.Tick());
    REQUIRE(StatusOf(editor).remainingTiles > 0u);
    editor.Navigation().CancelBuild();
    REQUIRE(Rest(editor));
    CHECK(StatusOf(editor).cancelled);
    CHECK(!StatusOf(editor).pending);
    CHECK(editor.Navigation().BuildCount() == 0u);
    CHECK(SameBytes(TileBytes(editor.Navigation().AgentNavMesh(0)), before));

    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_CancelledFirstBuildLeavesNothing) {
    EditorLevel editor;
    REQUIRE(OpenUnbuilt(editor));
    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(editor.fixture.Tick());
    REQUIRE(StatusOf(editor).remainingTiles > 0u);
    editor.Navigation().CancelBuild();
    CHECK(StatusOf(editor).neverBuilt);
    CHECK(StatusOf(editor).cancelled);
    CHECK(editor.ExportError() == ErrorCode::NotReady);

    // 요청하기 전처럼 편집을 따라가지 않는다.
    const uint64 tiles = editor.Navigation().TileRebuildCount();
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    REQUIRE(Rest(editor));
    CHECK(editor.Navigation().TileRebuildCount() == tiles);
    CHECK(!HasFloorAt(editor.Navigation(), Vec3d::Zero()));

    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(HasFloorAt(editor.Navigation(), SouthWest));
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_FirstBuildIsCancelledWhileItWaits) {
    EditorLevel editor;
    REQUIRE(OpenUnbuilt(editor));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    REQUIRE(navigation.RequestBuild());
    REQUIRE(editor.fixture.Tick());
    // 짓던 것을 버리고 처음부터 다시 지어야 하는데 멈춰 있어 시작하지 못한다.
    REQUIRE(AddLowerBounds(editor));
    navigation.SetBuildPaused(true);
    for (int i = 0; i < RestTicks && StatusOf(editor).remainingTiles != 0u; ++i) {
        REQUIRE(editor.fixture.Tick());
    }

    REQUIRE(StatusOf(editor).remainingTiles == 0u);
    CHECK(StatusOf(editor).building);
    navigation.CancelBuild();
    CHECK(StatusOf(editor).cancelled);
    CHECK(StatusOf(editor).neverBuilt);
    CHECK(editor.ExportError() == ErrorCode::NotReady);

    // 멈춤이 풀려도 그만둔 짓기가 저절로 돌지 않는다.
    const uint64 tiles = navigation.TileRebuildCount();
    navigation.SetBuildPaused(false);
    REQUIRE(Rest(editor));
    CHECK(navigation.TileRebuildCount() == tiles);
    CHECK(navigation.BuildCount() == 0u);

    REQUIRE(navigation.RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_CancelKeepsTheEditBeforeTheBuild) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    // 옮긴 그 프레임에 요청하면 짓기가 시작하면서 색인을 다시 채운다.
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(editor.fixture.Tick());
    REQUIRE(StatusOf(editor).remainingTiles > 0u);
    // 다시 요청해도 앞 짓기의 좌표를 편집의 것으로 보지 않는다.
    REQUIRE(editor.Navigation().RequestBuild());
    REQUIRE(editor.fixture.Tick());
    editor.Navigation().CancelBuild();
    REQUIRE(Rest(editor));
    CHECK(editor.Navigation().BuildCount() == 0u);
    CHECK(editor.Navigation().TileRebuildCount() <
          static_cast<uint64>(editor.Navigation().AgentNavMesh(0).TileCount()));
    CHECK(HasFloorAt(editor.Navigation(), SouthWest));
    CHECK(!HasFloorAt(editor.Navigation(), MovedTo));
    CHECK(!StatusOf(editor).pending);
}

TEST(NavEditorBuild_BoundsMovedWithoutAutoUpdate) {
    BoundsIslands islands;
    const Array<uint8> stored = islands.Saved();
    EditorLevel editor;
    REQUIRE(islands.Open(editor, stored));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    navigation.SetAutoUpdate(false);
    REQUIRE(islands.MoveMiddle(editor));
    REQUIRE(editor.fixture.Tick());
    CHECK(StatusOf(editor).pending);
    CHECK(HasFloorAt(navigation, Vec3d::Zero()));

    // 경계 밖이 된 자리도 이 짓기의 몫이다.
    REQUIRE(navigation.RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(!HasFloorAt(navigation, Vec3d::Zero()));
    CHECK(HasFloorAt(navigation, NorthWest));
    CHECK(TilesMatchRebuild(editor));
}

TEST(NavEditorBuild_CancelledBoundsMoveIsRebuilt) {
    BoundsIslands islands;
    const Array<uint8> stored = islands.Saved();
    EditorLevel editor;
    REQUIRE(islands.Open(editor, stored));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    navigation.SetAutoUpdate(false);
    REQUIRE(islands.MoveMiddle(editor));
    REQUIRE(navigation.RequestBuild());
    REQUIRE(editor.fixture.Tick());
    navigation.CancelBuild();
    CHECK(StatusOf(editor).cancelled);
    REQUIRE(Rest(editor));

    REQUIRE(navigation.RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(!HasFloorAt(navigation, Vec3d::Zero()));
    CHECK(HasFloorAt(navigation, NorthWest));
    CHECK(TilesMatchRebuild(editor));
}

TEST(NavEditorBuild_FailedBuildStaysOutdated) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    // navmesh가 담을 수 있는 높이보다 높은 경계다.
    auto tall = editor.fixture.world->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(5.0, 5.0, 2000.0)), editor.level));
    REQUIRE(tall);
    REQUIRE(navigation.FinishBuild(NoTimeLimit));
    CHECK(navigation.BuildCount() == 1u);
    CHECK(StatusOf(editor).incomplete);
    CHECK(StatusOf(editor).IsOutdated());
    CHECK(!StatusOf(editor).pending);
    // 앞의 navmesh를 쓰고, 저절로 되풀이하지 않는다.
    CHECK(HasFloorAt(navigation, Vec3d::Zero()));
    REQUIRE(Rest(editor));
    CHECK(navigation.BuildCount() == 1u);

    REQUIRE(editor.fixture.world->DestroyActor(tall.Value()));
    REQUIRE(editor.fixture.TickAfterDestroy());
    REQUIRE(navigation.RequestBuild());
    REQUIRE(Rest(editor));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(SameBytes(editor.Exported(), stored));
}

TEST(NavEditorBuild_AutoUpdateOffRemembersTheTiles) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    navigation.SetAutoUpdate(false);
    // 끄는 것처럼 두 자리를 오간다. 대기열에는 좌표마다 하나만 든다.
    usize queued = 0;
    for (int i = 0; i < 40; ++i) {
        REQUIRE(editor.MoveTo(editor.first, i % 2 == 0 ? MovedTo : NorthWest));
        REQUIRE(editor.fixture.Tick());
        if (i == 2) {
            queued = navigation.PendingTileCount();
        }
    }

    CHECK(queued > 0u);
    CHECK(navigation.PendingTileCount() == queued);
    CHECK(navigation.TileRebuildCount() == 0u);
    CHECK(StatusOf(editor).pending);
    CHECK(!navigation.WantsEditorFrame());
    // 기다려도 짓지 않는다. 저장은 지금 navmesh에 남은 수를 붙인다.
    CHECK(!navigation.FinishBuild(NoTimeLimit));
    CHECK(navigation.TileRebuildCount() == 0u);
    Array<uint8> bytes(NavigationAllocator());
    const Result<uint32> exported = navigation.ExportLevelData(editor.level, {}, bytes);
    REQUIRE(exported);
    CHECK(exported.Value() == queued);
    CHECK(SameBytes(bytes, stored));

    navigation.SetAutoUpdate(true);
    CHECK(navigation.WantsEditorFrame());
    REQUIRE(Rest(editor));
    CHECK(navigation.BuildCount() == 0u);
    CHECK(navigation.TileRebuildCount() == queued);
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_PausedBuildContinues) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    REQUIRE(navigation.RequestBuild());
    REQUIRE(editor.fixture.Tick());
    const uint64 tiles = navigation.TileRebuildCount();
    navigation.SetBuildPaused(true);
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    for (int i = 0; i < 4; ++i) {
        REQUIRE(editor.fixture.Tick());
    }

    CHECK(navigation.TileRebuildCount() == tiles);
    CHECK(StatusOf(editor).building);
    CHECK(!navigation.WantsEditorFrame());
    CHECK(!navigation.FinishBuild(NoTimeLimit));
    CHECK(navigation.TileRebuildCount() == tiles);

    navigation.SetBuildPaused(false);
    CHECK(navigation.WantsEditorFrame());
    REQUIRE(Rest(editor));
    CHECK(navigation.BuildCount() == 1u);
    CHECK(!HasFloorAt(navigation, MovedTo));
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_FinishBuildTakesTheLastEdit) {
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    {
        // 레벨을 여는 동안에는 할 수 있는 것이 없다.
        EditorLevel editor;
        REQUIRE(OpenScene(editor, stored));
        CHECK(!editor.Navigation().FinishBuild(NoTimeLimit));
        CHECK(editor.Navigation().TileRebuildCount() == 0u);
    }

    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    NavigationWorldSubsystem& navigation = editor.Navigation();
    CHECK(navigation.FinishBuild(0));
    // 옮긴 그 프레임에 저장하는 것과 같다.
    REQUIRE(editor.MoveTo(editor.first, MovedTo));
    CHECK(StatusOf(editor).pending);
    CHECK(navigation.FinishBuild(NoTimeLimit));
    CHECK(HasFloorAt(navigation, SouthWest));
    CHECK(!HasFloorAt(navigation, MovedTo));
    CHECK(!StatusOf(editor).IsOutdated());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(editor.MatchesRebuild());

    // 시간이 없으면 한 번만 나아간다.
    const uint64 tiles = navigation.TileRebuildCount();
    REQUIRE(navigation.RequestBuild());
    CHECK(!navigation.FinishBuild(0));
    CHECK(navigation.TileRebuildCount() > tiles);
    CHECK(StatusOf(editor).remainingTiles > 0u);
    CHECK(navigation.FinishBuild(NoTimeLimit));

    // 경계를 바꾼 뒤의 기다림도 건너뛴다.
    const uint64 builds = navigation.BuildCount();
    REQUIRE(AddLowerBounds(editor));
    CHECK(navigation.FinishBuild(NoTimeLimit));
    CHECK(navigation.BuildCount() == builds + 1u);
    CHECK(editor.MatchesRebuild());
}

TEST(NavEditorBuild_EveryKindOfEditWakesTheEditor) {
    // 기다리는 목록마다 하나씩이다(15.3절). 어느 것이 빠져도 편집기가 쉬어 버리거나 낡은 navmesh를
    // 새것으로 저장한다.
    enum class Edit : uint8 {
        Geometry,
        Modifier,
        Relevant,
        Link,
        Instances,
        Bounds,
        MapSettings
    };
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    EditorLevel editor;
    REQUIRE(OpenArrived(editor, stored));
    World& world = *editor.fixture.world;
    const ObjectHandle instanced = editor.AddLate(NorthWest, true);
    REQUIRE(!instanced.IsNull());
    REQUIRE(editor.Arrive(instanced));
    REQUIRE(Rest(editor));
    const auto apply = [&](Edit edit) noexcept {
        switch (edit) {
        case Edit::Geometry:
            return editor.MoveTo(editor.first, MovedTo);
        case Edit::Modifier:
            return !editor.fixture.AddHole(SouthEast, editor.level).IsNull();
        case Edit::Relevant:
            return !SpawnRelevantHole(editor.fixture, SouthWest, editor.level).IsNull();
        case Edit::Link: {
            NavLink link;
            link.left = Vec3d(-200.0, 0.0, 10.0);
            link.right = Vec3d(200.0, 0.0, 10.0);
            auto proxy = world.SpawnActor<NavLinkProxy>(SpawnParams::At(
                Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()), editor.level));
            return proxy &&
                   SetProxyLinks(editor.fixture, proxy.Value(), Span<const NavLink>(&link, 1));
        }
        case Edit::Instances:
            return editor.Edit(instanced, [](NavLateComponent& late) noexcept {
                late.AddInstance(Vec3d(0.0, 2500.0, 0.0));
            });
        case Edit::Bounds:
            return AddLowerBounds(editor);
        case Edit::MapSettings: {
            MapChoice choice;
            choice.enabled = false;
            return WriteChoice(world, world.LevelWorldSettings(editor.level), choice);
        }
        }

        return false;
    };
    for (const Edit edit : {Edit::Geometry, Edit::Modifier, Edit::Relevant, Edit::Link,
                            Edit::Instances, Edit::Bounds, Edit::MapSettings}) {
        CHECK(!editor.Navigation().WantsEditorFrame());
        CHECK(!StatusOf(editor).pending);
        REQUIRE(apply(edit));
        if (edit == Edit::MapSettings) {
            // 맵 설정은 알림이 없어 다음 갱신이 읽는다. 편집기는 편집한 뒤 한 프레임을 돌린다.
            REQUIRE(editor.fixture.Tick());
        }

        CHECK(editor.Navigation().WantsEditorFrame());
        CHECK(StatusOf(editor).pending);
        REQUIRE(Rest(editor));
        CHECK(!StatusOf(editor).pending);
    }

    CHECK(!editor.Navigation().HasNavigation());
}

TEST(NavEditorBuild_CollectLimitSendsOneTilePerFrame) {
    SystemAllocator allocator;
    WorkerScheduler workers(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = WorkerCount;
    REQUIRE(workers.Start(config));
    const Array<uint8> stored = SavedLevel(&AddScene);
    REQUIRE(!stored.IsEmpty());
    {
        EditorLevel editor(StringView(OneTilePerFrameLayer), &workers);
        REQUIRE(OpenArrived(editor, stored));
        NavigationWorldSubsystem& navigation = editor.Navigation();
        REQUIRE(navigation.RequestBuild());
        for (uint64 i = 0; i < 4; ++i) {
            REQUIRE(editor.fixture.Tick());
            CHECK(navigation.TileRebuildCount() == i);
            CHECK(navigation.RunningTileJobCount() == 1u);
            navigation.WaitForTileJobs();
        }

        // 저장이 기다릴 때는 한도를 두지 않는다. 결과는 한도와 상관없다.
        CHECK(navigation.FinishBuild(NoTimeLimit));
        CHECK(navigation.BuildCount() == 1u);
        CHECK(SameBytes(editor.Exported(), stored));
    }

    CHECK(workers.Shutdown());
}

TEST(NavEditorBuild_OnlyEditorWorldsTakeRequests) {
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.RequestBuild().Error() == ErrorCode::Unsupported);
    CHECK(navigation.FinishBuild(0));
    CHECK(!navigation.WantsEditorFrame());
    navigation.CancelBuild();
    CHECK(!navigation.BuildStatus().IsOutdated());
}

} // namespace rocks::test::nav_editor_build_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
