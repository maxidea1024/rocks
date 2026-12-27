// 에디터의 grass map 만들기 시험이다(Docs/Design/Terrain 6.8.7절 4 — 에디터 데이터 빌드): 저장된
// 값과 다시 열었을 때의 요청 0개, 편집과 되돌린 높이, 편집 중 멈춤, 요청과 결과 사이의 편집, 한
// 번에 그리는 수와 가까운 순서, 다시 시도와 실패, 숨긴 component, 머티리얼의 변화, 모르는 이름의
// Warning, 저장 직전의 완성과 취소, 모두 다시 만들기, Tick이 멈춘 동안.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/ScopeExit.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainComponentOps.h>

#include "TerrainGrassBuildTestSupport.h"

namespace rocks::test::terrain_editor::grass_builder_tests_file {

using namespace grass_build_support;
using editor::TransactionScope;

namespace {

constexpr uint16 GrassFirstHeight = 40000;
constexpr uint16 GrassSecondHeight = 41000;
// 지형보다 훨씬 먼 카메라 자리다.
constexpr double GrassFarView = 1.0e7;

NameKey GrassName(const char* text) noexcept {
    auto key = TryMakeNameKey(text);
    return key ? key.Value() : NameKey{};
}

} // namespace

// 낡은 component를 모두 그려 평면과 종류를 저장한다. undo에 들지 않고, 같은 World를 새 빌더로 다시
// 봐도 그릴 것이 없다.
TEST(TerrainEditor_GrassBuildStoresMaps) {
    GrassScene scene;
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    const usize undo = scene.editor.History().UndoCount();
    scene.builder.Tick();
    CHECK(scene.renderer.waiting.Size() == 2 && scene.builder.PendingCount() == 2);
    REQUIRE(!scene.renderer.waiting.IsEmpty());
    CHECK(scene.renderer.waiting[0].weightCount == GrassWeightCount);
    CHECK(scene.renderer.waiting[0].material == GrassGround);
    CHECK(subsystem.WantsEditorFrame());

    // 결과가 오기 전에는 같은 것을 다시 요청하지 않는다.
    scene.builder.Tick();
    CHECK(scene.renderer.begins == 2);
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    CHECK(scene.builder.PendingCount() == 0 && scene.renderer.begins == 2);
    const StoredGrass stored = scene.Read(scene.Owner());
    REQUIRE(stored.map);
    CHECK(stored.key == CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.ground.hash));
    CHECK(stored.typeCount == 2 && stored.map->Planes().Size() == 2);
    const TerrainGrassPlane* meadow = stored.map->FindPlane(GrassName("Meadow"));
    const TerrainGrassPlane* rock = stored.map->FindPlane(GrassName("Rock"));
    REQUIRE(meadow != nullptr && rock != nullptr);
    CHECK(meadow->weights[0] == GrassFakeWeight + GrassMeadowIndex);
    CHECK(rock->weights[0] == GrassFakeWeight + GrassRockIndex);
    CHECK(scene.GetWorld().With<TerrainComponent>(
        scene.Owner(), [](const TerrainComponent& value) noexcept {
            CHECK(value.grassTypes[0].grassType.asset == GrassMeadowType);
            CHECK(value.grassTypes[1].grassType.IsNull());
        }));
    CHECK(scene.editor.History().UndoCount() == undo);

    TerrainGrassBuilder reopened(scene.GetWorld(), scene.editor.History(), scene.table);
    reopened.SetRenderer(&scene.renderer);
    reopened.Tick();
    CHECK(reopened.PendingCount() == 0 && scene.renderer.begins == 2);
    reopened.SetRenderer(nullptr);

    // 지형 밖의 텍스처를 고쳤을 때는 모두 다시 만든다.
    scene.builder.RebuildAll();
    CHECK(scene.builder.PendingCount() == 2);
    REQUIRE(scene.BuildAll());
    CHECK(scene.renderer.begins == 4);
    scene.builder.Tick();
    CHECK(scene.renderer.begins == 4);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 병합 결과가 바뀐 component만 다시 만든다. 앞의 높이로 돌아가도(undo) 다시 만든다.
TEST(TerrainEditor_GrassBuildFollowsEdits) {
    GrassScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildAll());
    const ContentHash first = scene.Read(scene.Owner()).key;
    uint16 original = 0;
    REQUIRE(scene.GetWorld().With<TerrainComponent>(
        scene.Owner(), [&](const TerrainComponent& value) noexcept {
            original = value.EditData()->merged.heights[0];
        }));
    REQUIRE(original != GrassFirstHeight);
    const uint16 heights[] = {GrassFirstHeight, original};
    for (const uint16 height : heights) {
        const uint32 begins = scene.renderer.begins;
        REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), height));
        scene.builder.Tick();
        CHECK(scene.renderer.begins == begins + 1);
        REQUIRE(scene.renderer.waiting.Size() == 1);
        CHECK(scene.renderer.waiting[0].component == scene.Owner());
        scene.renderer.CompleteAll();
        scene.builder.Tick();
        CHECK(scene.builder.PendingCount() == 0);
        CHECK(scene.Read(scene.Owner()).key ==
              CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.ground.hash));
        CHECK((scene.Read(scene.Owner()).key == first) == (height == original));
    }

    // 같은 값으로 다시 병합한 것은 낡지 않았다.
    const uint32 begins = scene.renderer.begins;
    REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), original));
    scene.builder.Tick();
    CHECK(scene.renderer.begins == begins && scene.builder.PendingCount() == 0);

    // 병합할 것이 남은 지형은 기다린다. 화면이 가만히 있으면 프레임을 이어 가지 않는다.
    REQUIRE(scene.editor.scene.Subsystem().RequestFullMerge(OpsTerrainGuid(),
                                                            TerrainMergeKind::Heightmap));
    scene.table.SetHash(2);
    scene.builder.Tick();
    CHECK(scene.renderer.begins == begins && scene.builder.PendingCount() == 0);
    REQUIRE(DropRequests(scene.GetWorld()));
    REQUIRE(scene.BuildAll());
    CHECK(scene.renderer.begins == begins + 2);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// Transaction이 열려 있으면 쉰다. 끝난 결과도 닫힌 뒤에 저장한다. 요청과 결과 사이에 지형이
// 바뀌면 결과는 그 입력의 키로 저장되어 낡은 것으로 남고, 다시 만든다.
TEST(TerrainEditor_GrassBuildWaitsForEdits) {
    GrassScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildAll());
    REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), GrassFirstHeight));
    const uint32 begins = scene.renderer.begins;
    {
        TransactionScope scope(scene.editor.History(), "Sculpt");
        scene.builder.Tick();
        CHECK(scene.renderer.begins == begins);
        CHECK(!scene.editor.scene.Subsystem().WantsEditorFrame());
    }

    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    const ContentHash requested =
        CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.ground.hash);
    scene.renderer.CompleteAll();
    {
        TransactionScope scope(scene.editor.History(), "Sculpt");
        REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), GrassSecondHeight));
        scene.builder.Tick();
        CHECK(!(scene.Read(scene.Owner()).key == requested));
    }

    scene.builder.Tick();
    CHECK(scene.Read(scene.Owner()).key == requested);
    CHECK(scene.renderer.waiting.Size() == 1 && scene.builder.PendingCount() == 1);
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    CHECK(scene.Read(scene.Owner()).key ==
          CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.ground.hash));
    CHECK(scene.builder.PendingCount() == 0);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 카메라에 가까운 것부터 정한 수만큼만 그린다.
TEST(TerrainEditor_GrassBuildStartsNearTheView) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.builder.SetMaxRendering(1);
    int32 ownerX = 0;
    int32 regionX = 0;
    REQUIRE(scene.GetWorld().With<TerrainComponent>(
        scene.Owner(),
        [&](const TerrainComponent& value) noexcept { ownerX = value.sectionBase.x; }));
    REQUIRE(scene.GetWorld().With<TerrainComponent>(
        scene.Region(),
        [&](const TerrainComponent& value) noexcept { regionX = value.sectionBase.x; }));
    REQUIRE(ownerX != regionX);
    const ObjectHandle right = ownerX > regionX ? scene.Owner() : scene.Region();
    const ObjectHandle left = ownerX > regionX ? scene.Region() : scene.Owner();
    const double sides[] = {GrassFarView, -GrassFarView};
    for (const double side : sides) {
        const Vec3d view(side, 0.0, 0.0);
        REQUIRE(scene.GetWorld().SetViewLocations(Span<const Vec3d>(&view, 1)));
        scene.builder.RebuildAll();
        scene.builder.Tick();
        REQUIRE(scene.renderer.waiting.Size() == 1);
        CHECK(scene.renderer.waiting[0].component == (side > 0.0 ? right : left));
        scene.renderer.CompleteAll();
        scene.builder.Tick();
        REQUIRE(scene.renderer.waiting.Size() == 1);
        CHECK(scene.renderer.waiting[0].component == (side > 0.0 ? left : right));
        scene.renderer.CompleteAll();
        scene.builder.Tick();
        CHECK(scene.builder.PendingCount() == 0);
    }
}

// 준비되지 않은 것은 다시 요청하되 나머지를 막지 않고, 실패는 한 번 알리고 입력이 바뀔 때까지 다시
// 하지 않는다. 숨긴 것은 남은 일로 세지 않는다.
TEST(TerrainEditor_GrassBuildRetriesAndFails) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.builder.SetMaxRendering(1);
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    const ObjectHandle waiting = scene.renderer.waiting[0].component;
    scene.renderer.CompleteAll(ErrorCode::NotReady);
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    const ObjectHandle other = scene.renderer.waiting[0].component;
    CHECK(other != waiting);
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    CHECK(scene.renderer.waiting[0].component == waiting && scene.Read(other).map);
    CHECK(scene.editor.EditorErrors() == 0);

    scene.renderer.CompleteAll(ErrorCode::Unsupported);
    scene.builder.Tick();
    scene.builder.Tick();
    CHECK(scene.builder.PendingCount() == 0 && scene.renderer.waiting.IsEmpty());
    CHECK(scene.editor.EditorErrors() == 1 && !scene.Read(waiting).map);
    REQUIRE(SetMergedHeight(scene.GetWorld(), waiting, GrassFirstHeight));
    scene.builder.Tick();
    CHECK(scene.renderer.waiting.Size() == 1);
    scene.renderer.CompleteAll();
    scene.builder.Tick();
    CHECK(scene.Read(waiting).map && scene.editor.EditorErrors() == 1);

    scene.renderer.refused = waiting;
    scene.builder.RebuildAll();
    REQUIRE(scene.builder.PendingCount() == 2);
    for (uint32 step = 0; step < 4; ++step) {
        scene.builder.Tick();
        scene.renderer.CompleteAll();
    }

    CHECK(scene.builder.PendingCount() == 0);
    scene.renderer.refused = ObjectHandle{};
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 1);
    CHECK(scene.renderer.waiting[0].component == waiting);
    CHECK(scene.editor.EditorErrors() == 1 && scene.editor.EditorWarnings() == 0);
}

// 머티리얼의 내용이 바뀌면 다시 만들고, 저장하지 않은 머티리얼은 저장할 때까지 앞의 map을 두고,
// grass를 내지 않는 머티리얼이면 지운다. 렌더러가 없으면 낡은 map을 그대로 둔다.
TEST(TerrainEditor_GrassBuildFollowsMaterials) {
    GrassScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildAll());
    const uint32 begins = scene.renderer.begins;
    scene.table.SetHash(2);
    REQUIRE(scene.BuildAll());
    CHECK(scene.renderer.begins == begins + 2);

    REQUIRE(scene.SetMaterial(GrassUnsaved));
    scene.table.SetHash(3);
    scene.builder.Tick();
    CHECK(scene.renderer.begins == begins + 2 && scene.builder.PendingCount() == 0);
    CHECK(scene.Read(scene.Owner()).map);
    scene.table.isSaved = true;
    ++scene.table.revision;
    REQUIRE(scene.BuildAll());
    CHECK(scene.renderer.begins == begins + 4);

    // 그리는 사이에 grass가 없는 머티리얼로 바꾸면 요청을 버린다.
    scene.table.SetHash(4);
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    REQUIRE(scene.SetMaterial(GrassBare));
    scene.builder.Tick();
    CHECK(scene.renderer.cancels == 2 && scene.renderer.waiting.IsEmpty());
    CHECK(!scene.Read(scene.Owner()).map && scene.Read(scene.Owner()).typeCount == 0);
    CHECK(scene.builder.PendingCount() == 0);

    REQUIRE(scene.SetMaterial(GrassUnsaved));
    REQUIRE(scene.BuildAll());
    scene.renderer.isAvailable = false;
    scene.table.SetHash(5);
    scene.builder.Tick();
    CHECK(scene.builder.PendingCount() == 0 && scene.Read(scene.Owner()).map);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.renderer.waits == 0);
    REQUIRE(scene.SetMaterial(AssetId{}));
    scene.builder.Tick();
    CHECK(!scene.Read(scene.Owner()).map);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 머티리얼에 없는 이름의 grassTypeOverrides를 이름마다 한 번 알린다.
TEST(TerrainEditor_GrassBuildWarnsUnknownOverrides) {
    GrassScene scene;
    REQUIRE(scene.ready);
    auto& names = *scene.GetWorld().Objects().Names();
    auto known = names.TryIntern("meadow");
    auto unknown = names.TryIntern("Heather");
    REQUIRE(known && unknown);
    REQUIRE(scene.GetWorld().With<TerrainProxy>(
        scene.editor.scene.region, [&](TerrainProxy& value) noexcept -> Result<void> {
            const Name used[] = {known.Value(), unknown.Value()};
            for (const Name name : used) {
                TerrainGrassTypeOverride entry(TerrainAllocator());
                entry.name = name;
                if (auto added = value.grassTypeOverrides.TryPushBack(Move(entry)); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }));
    REQUIRE(scene.BuildAll());
    CHECK(scene.editor.EditorWarnings() == 1);
    scene.table.SetHash(2);
    REQUIRE(scene.BuildAll());
    CHECK(scene.editor.EditorWarnings() == 1 && scene.editor.EditorErrors() == 0);
}

// 저장 직전에 남은 것을 모두 끝낸다: 셰이더를 기다리는 것은 다시 시도하고, 숨긴 것과 실패한 것은
// 남겨 Warning 하나로 알린다. 열린 Transaction 안에서는 시작하지 않는다.
TEST(TerrainEditor_GrassBuildFinishesBeforeSave) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.builder.SetMaxRendering(1);
    {
        TransactionScope scope(scene.editor.History(), "Sculpt");
        CHECK(scene.builder.Finish().built == 0 && scene.renderer.begins == 0);
    }

    scene.renderer.waitError = ErrorCode::NotReady;
    scene.renderer.waitErrorsLeft = 3;
    const TerrainGrassBuildSummary built = scene.builder.Finish();
    CHECK(built.built == 2 && built.IsComplete() && !built.isCancelled);
    CHECK(scene.renderer.waits == 5 && scene.builder.PendingCount() == 0);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.renderer.waits == 5 && scene.editor.EditorWarnings() == 0);

    scene.table.SetHash(2);
    scene.renderer.refused = scene.Region();
    scene.builder.ProcessBeforeSave();
    CHECK(scene.editor.EditorWarnings() == 1 && scene.editor.EditorErrors() == 0);
    CHECK(scene.Read(scene.Owner()).key ==
          CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.ground.hash));
    // 레벨 여러 개를 함께 저장할 때 같은 말을 되풀이하지 않는다.
    scene.builder.ProcessBeforeSave();
    CHECK(scene.editor.EditorWarnings() == 1);
    scene.builder.Tick();
    scene.builder.ProcessBeforeSave();
    CHECK(scene.editor.EditorWarnings() == 2);

    // 끝내 준비되지 않는 것은 한도까지만 시도한다.
    scene.renderer.refused = ObjectHandle{};
    scene.renderer.waitError = ErrorCode::NotReady;
    scene.renderer.waitErrorsLeft = 0;
    const uint32 waits = scene.renderer.waits;
    const TerrainGrassBuildSummary stuck = scene.builder.Finish();
    CHECK(stuck.built == 0 && stuck.outdated == 1 && stuck.failed == 0);
    // 앞에서 숨겼던 것도 저장 직전에는 다시 그려 본다.
    CHECK(scene.renderer.waits > waits + 1);
    scene.renderer.waitError = ErrorCode::None;
    CHECK(scene.builder.Finish().IsComplete());
}

// 렌더러가 읽는 동안에는 다시 시도한 수를 세지 않는다. 읽는 것도 결과도 없으면 저장을 붙잡지
// 않는다.
TEST(TerrainEditor_GrassBuildWaitsWhileLoading) {
    constexpr uint32 LongLoad = 2000;
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.renderer.loadingUntilWaits = LongLoad;
    scene.renderer.waitError = ErrorCode::NotReady;
    scene.renderer.waitErrorsLeft = LongLoad;
    const TerrainGrassBuildSummary built = scene.builder.Finish();
    CHECK(built.built == 2 && built.IsComplete());
    CHECK(scene.renderer.waits > LongLoad && scene.editor.EditorErrors() == 0);

    scene.table.SetHash(2);
    scene.renderer.isStuck = true;
    const TerrainGrassBuildSummary stuck = scene.builder.Finish();
    CHECK(stuck.built == 0 && stuck.outdated == 2 && !stuck.isCancelled);
    CHECK(scene.renderer.waiting.IsEmpty() && scene.editor.EditorErrors() == 1);
    scene.renderer.isStuck = false;
    CHECK(scene.builder.Finish().IsComplete());
}

// 읽는 것이 나아가지 않으면 한도에서 그만두고, 이어지는 저장은 다시 기다리지 않는다.
TEST(TerrainEditor_GrassBuildStopsWhenLoadingStalls) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.builder.SetLoadingStallLimit(0);
    // 남은 수가 줄어드는 동안에는 기다린다.
    constexpr uint32 Loads = 8;
    scene.renderer.loadingUntilWaits = Loads;
    scene.renderer.waitError = ErrorCode::NotReady;
    scene.renderer.waitErrorsLeft = Loads;
    CHECK(scene.builder.Finish().IsComplete() && scene.editor.EditorErrors() == 0);

    scene.table.SetHash(2);
    scene.renderer.isLoadingStuck = true;
    scene.renderer.waitError = ErrorCode::NotReady;
    const uint32 waits = scene.renderer.waits;
    const TerrainGrassBuildSummary stalled = scene.builder.Finish();
    CHECK(stalled.built == 0 && stalled.outdated == 2 && !stalled.isCancelled);
    CHECK(scene.renderer.waits == waits + 1 && scene.renderer.waiting.IsEmpty());
    CHECK(scene.editor.EditorErrors() == 1);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.renderer.waits == waits + 1);

    // Tick 뒤에는 다시 한다.
    scene.renderer.isLoadingStuck = false;
    scene.renderer.waitError = ErrorCode::None;
    scene.builder.Tick();
    scene.builder.ProcessBeforeSave();
    CHECK(scene.builder.PendingCount() == 0 && scene.builder.OutdatedCount() == 0);
}

// 새 내용이 다음 프레임에 오면 기다리지 않고 낡은 채로 둔다.
TEST(TerrainEditor_GrassBuildPostponesOutdatedContent) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.renderer.isPostponed = true;
    scene.renderer.waitError = ErrorCode::NotReady;
    const TerrainGrassBuildSummary postponed = scene.builder.Finish();
    CHECK(postponed.built == 0 && postponed.outdated == 2 && !postponed.isCancelled);
    CHECK(scene.renderer.waits == 1 && scene.renderer.waiting.IsEmpty());
    CHECK(scene.editor.EditorErrors() == 0);
    scene.renderer.isPostponed = false;
    scene.renderer.waitError = ErrorCode::None;
    CHECK(scene.builder.Finish().IsComplete());
}

// 끝까지 만드는 동안 머티리얼이 바뀌면 새 머티리얼의 map까지 만든다.
TEST(TerrainEditor_GrassBuildFollowsChangesWhileFinishing) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.renderer.changedAtFirstWait = &scene.table;
    scene.renderer.changedHash = 2;
    CHECK(scene.builder.Finish().IsComplete());
    CHECK(scene.table.ground.hash.bytes[0] == 2);
    const ContentHash owner = CurrentKey(scene.GetWorld(), scene.Owner(), scene.table.ground.hash);
    const ContentHash region =
        CurrentKey(scene.GetWorld(), scene.Region(), scene.table.ground.hash);
    CHECK(scene.Read(scene.Owner()).key == owner && scene.Read(scene.Region()).key == region);
}

// 그리는 동안 장치를 잃으면 요청을 버리고 끝낸다. 앞의 map은 그대로다.
TEST(TerrainEditor_GrassBuildStopsWhenRendererIsLost) {
    GrassScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildAll());
    const ContentHash kept = scene.Read(scene.Owner()).key;
    scene.table.SetHash(2);
    scene.renderer.loseAtWait = 1;
    const TerrainGrassBuildSummary lost = scene.builder.Finish();
    CHECK(lost.built == 0 && lost.outdated == 2 && !lost.isCancelled);
    CHECK(scene.renderer.waits == 1 && scene.renderer.waiting.IsEmpty());
    CHECK(scene.Read(scene.Owner()).key == kept && scene.editor.EditorErrors() == 1);
    scene.renderer.isAvailable = true;
    CHECK(scene.builder.Finish().IsComplete());
}

// 진행 창에서 취소하면 멈추고, 다음 Tick까지 다시 묻지 않는다.
TEST(TerrainEditor_GrassBuildCancelsBeforeSave) {
    SystemAllocator allocator;
    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    ROCKS_ON_SCOPE_EXIT {
        ProgressHub::Get().Shutdown();
    };
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.renderer.isCancelling = true;
    scene.builder.ProcessBeforeSave();
    CHECK(scene.renderer.waits == 1 && scene.renderer.cancels == 2);
    CHECK(scene.editor.EditorWarnings() == 1 && !scene.Read(scene.Owner()).map);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.renderer.waits == 1 && scene.editor.EditorWarnings() == 1);

    scene.renderer.isCancelling = false;
    scene.builder.Tick();
    scene.builder.ProcessBeforeSave();
    CHECK(scene.Read(scene.Owner()).map && scene.Read(scene.Region()).map);
    CHECK(scene.editor.EditorWarnings() == 1 && scene.editor.EditorErrors() == 0);
}

// 취소하면 견주지 않은 것을 마저 견준다. 한 번에 견주는 수보다 큰 지형에서도 바뀌지 않은
// component를 낡았다고 세지 않는다.
TEST(TerrainEditor_GrassBuildCountsOnlyOutdatedAfterCancel) {
    SystemAllocator allocator;
    REQUIRE(ProgressHub::Get().Initialize(allocator, {}));
    ROCKS_ON_SCOPE_EXIT {
        ProgressHub::Get().Shutdown();
    };
    GrassScene scene;
    REQUIRE(scene.ready);
    constexpr int32 AddedRows = 20;
    Array<ObjectHandle> added(allocator);
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        Array<IntVec2> keys(allocator);
        for (int32 row = 1; row <= AddedRows; ++row) {
            REQUIRE(keys.TryPushBack(IntVec2(0, row)) && keys.TryPushBack(IntVec2(1, row)));
        }

        REQUIRE(unrecorded);
        REQUIRE(AddTerrainComponents(scene.GetWorld(), OpsTerrainGuid(), keys.View(), sink, added));
    }

    REQUIRE(DropRequests(scene.GetWorld()));
    REQUIRE(scene.builder.Finish().built == 2 * AddedRows + 2);
    // 모두 다시 견줘야 하지만 높이는 하나만 다르다.
    for (const ObjectHandle component : added) {
        REQUIRE(SetMergedHeight(scene.GetWorld(), component, TerrainHeightCodec::DefaultHeight));
    }

    REQUIRE(SetMergedHeight(scene.GetWorld(), scene.Owner(), GrassSecondHeight));
    scene.renderer.isCancelling = true;
    const TerrainGrassBuildSummary summary = scene.builder.Finish();
    CHECK(summary.isCancelled && summary.outdated == 1 && summary.notRebuilt == 0);
    CHECK(scene.builder.UncheckedCount() == 0 && scene.builder.OutdatedCount() == 1);
}

// 모두 다시 만들기는 편집 중에 와도 잃지 않는다. 다시 만들지 못한 것의 map은 낡은 것이 아니라서
// 저장 경고에 들지 않는다. 그 뒤 입력이 바뀌면 낡은 것이다.
TEST(TerrainEditor_GrassBuildRebuildsAll) {
    GrassScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildAll());
    const uint32 begins = scene.renderer.begins;
    {
        TransactionScope scope(scene.editor.History(), "Sculpt");
        scene.builder.RebuildAll();
        scene.builder.Tick();
        CHECK(scene.renderer.begins == begins);
    }

    REQUIRE(scene.BuildAll());
    CHECK(scene.renderer.begins == begins + 2 && scene.builder.OutdatedCount() == 0);

    scene.renderer.isRefusingAll = true;
    scene.builder.RebuildAll();
    CHECK(scene.builder.UncheckedCount() == 2);
    const TerrainGrassBuildSummary left = scene.builder.Finish();
    CHECK(left.notRebuilt == 2 && left.outdated == 0 && !left.IsComplete());
    Array<TerrainGrassOutdated> outdated(scene.editor.allocator);
    REQUIRE(scene.builder.CollectOutdated(outdated));
    REQUIRE(outdated.Size() == 2);
    CHECK(outdated[0].hasCurrentMap && outdated[1].hasCurrentMap);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.editor.EditorWarnings() == 0);

    scene.table.SetHash(2);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.editor.EditorWarnings() == 1);
    REQUIRE(scene.builder.CollectOutdated(outdated));
    CHECK(outdated.Size() == 2 && !outdated[0].hasCurrentMap);
}

// Tick이 멈춘 동안에는 남은 일이 있어도 World가 프레임을 더 요구하지 않는다.
TEST(TerrainEditor_GrassBuildSuspends) {
    GrassScene scene;
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    scene.builder.Tick();
    CHECK(scene.builder.PendingCount() == 2 && subsystem.WantsEditorFrame());
    scene.builder.Suspend();
    CHECK(!subsystem.WantsEditorFrame());
    // 그동안 온 명령도 프레임을 다시 돌리지 않는다.
    scene.builder.RebuildAll();
    CHECK(!subsystem.WantsEditorFrame());
    scene.builder.Tick();
    CHECK(subsystem.WantsEditorFrame());
    REQUIRE(scene.BuildAll());
    CHECK(!subsystem.WantsEditorFrame());
}

// 그리는 사이에 region이 내려가면 그 요청만 버리고, 남은 낡은 것으로 세지 않는다.
TEST(TerrainEditor_GrassBuildDropsRemovedRegions) {
    GrassScene scene;
    REQUIRE(scene.ready);
    scene.builder.Tick();
    REQUIRE(scene.renderer.waiting.Size() == 2);
    scene.renderer.CompleteAll();
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.GetWorld().DestroyActor(scene.editor.scene.region));
        REQUIRE(scene.GetWorld().Settle());
    }

    REQUIRE(DropRequests(scene.GetWorld()));
    scene.builder.Tick();
    CHECK(scene.renderer.cancels == 1 && scene.renderer.begins == 2);
    CHECK(scene.Read(scene.Owner()).map && scene.builder.PendingCount() == 0);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.renderer.waits == 0 && scene.builder.OutdatedCount() == 0);
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 숨긴 지형은 Tick마다 Actor 하나에 한 번만 다시 묻는다. 하나가 그려지면 나머지도 곧 요청한다.
TEST(TerrainEditor_GrassBuildAsksHiddenActorsOnce) {
    GrassScene scene;
    REQUIRE(scene.ready);
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        Array<ObjectHandle> added(scene.editor.allocator);
        const IntVec2 keys[] = {IntVec2(0, 1), IntVec2(1, 1)};
        REQUIRE(unrecorded);
        REQUIRE(AddTerrainComponents(scene.GetWorld(), OpsTerrainGuid(), keys, sink, added));
    }

    constexpr usize Components = 4;
    REQUIRE(DropRequests(scene.GetWorld()));
    scene.renderer.isRefusingAll = true;
    scene.builder.Tick();
    CHECK(scene.renderer.begins == Components && scene.builder.PendingCount() == 0);
    CHECK(scene.builder.OutdatedCount() == Components);
    scene.builder.Tick();
    CHECK(scene.renderer.begins == Components + 2);
    Array<TerrainGrassOutdated> outdated(scene.editor.allocator);
    REQUIRE(scene.builder.CollectOutdated(outdated));
    REQUIRE(outdated.Size() == Components);
    CHECK(outdated[0].terrain == OpsTerrainGuid());
    CHECK(outdated[0].reason == TerrainGrassOutdated::Reason::Hidden);

    scene.renderer.isRefusingAll = false;
    scene.builder.SetMaxRendering(1);
    scene.builder.Tick();
    CHECK(scene.renderer.waiting.Size() == 1 && scene.builder.PendingCount() >= 1);
    for (usize step = 0; step < Components * 2; ++step) {
        scene.renderer.CompleteAll();
        scene.builder.Tick();
    }

    CHECK(scene.builder.PendingCount() == 0 && scene.builder.OutdatedCount() == 0);
    REQUIRE(scene.builder.CollectOutdated(outdated));
    CHECK(outdated.IsEmpty());
    CHECK(scene.editor.EditorErrors() == 0 && scene.editor.EditorWarnings() == 0);
}

// 저장하지 않은 머티리얼을 기다리는 component는 저장 경고에 넣지 않지만, 다 만든 것은 아니다.
TEST(TerrainEditor_GrassBuildReportsWaitingMaterials) {
    GrassScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetMaterial(GrassUnsaved));
    const TerrainGrassBuildSummary waiting = scene.builder.Finish();
    CHECK(waiting.waiting == 2 && waiting.outdated == 0 && !waiting.IsComplete());
    CHECK(scene.builder.OutdatedCount() == 0 && scene.builder.WaitingCount() == 2);
    scene.builder.ProcessBeforeSave();
    CHECK(scene.editor.EditorWarnings() == 0);
    Array<TerrainGrassOutdated> outdated(scene.editor.allocator);
    REQUIRE(scene.builder.CollectOutdated(outdated));
    REQUIRE(outdated.Size() == 2);
    CHECK(outdated[0].reason == TerrainGrassOutdated::Reason::Material);
}

} // namespace rocks::test::terrain_editor::grass_builder_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
