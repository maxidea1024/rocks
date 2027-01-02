// 식생 볼륨의 단추와 명령이 하는 일의 시험이다(Docs/Design/Foliage 13.9절, 13.11절 FL5d): 다시
// 뿌리고 지우기, 할 수 없는 까닭, 여럿, 볼륨을 지우기, 복제, 저장하지 않은 값, 그만두기, 타일의
// 경계, 명령.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Volumes/FoliagePlantedVolumes.h"
#include "../Private/Volumes/FoliageSpawnText.h"
#include "../Private/Volumes/FoliageVolumeBlock.h"
#include "../Private/Volumes/FoliageVolumeCommands.h"
#include "FoliageForestTestSupport.h"

#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Foliage/Volumes/FoliageBlockingVolume.generated.h>
#include <Foliage/Volumes/FoliageBlockingVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>

namespace rocks::test::foliage_volume_session_tests_file {

namespace {

using namespace rocks::test::foliage_forest_support;

bool DeleteActor(ForestScene& scene, ObjectHandle actor) noexcept {
    bool isDeleted = false;
    {
        editor::TransactionScope scope(scene.Document().History(), "Delete");
        isDeleted = editor::DestroyActorsRecorded(scene.Document().History(), scene.Current(),
                                                  Span<const ObjectHandle>(&actor, 1))
                        .IsOk();
    }

    scene.Frame();
    return isDeleted;
}

// 상자 타입을 (x, 0)에 붓으로 칠한다. 놓은 수다.
usize PaintBushes(ForestScene& scene, double x) noexcept {
    const usize before = scene.CountBushes();
    CHECK(scene.Press(scene.At(x, 0.0)));
    scene.Release(scene.At(x, 0.0));
    CHECK(scene.Settle());
    return scene.CountBushes() - before;
}

float ShownTiles(ForestScene& scene, ObjectHandle volume) noexcept {
    ObjectHandle box;
    scene.EditVolume(volume, [&box](FoliageVolume& value) noexcept { box = value.BoxHandle(); });
    float size = -1.0f;
    CHECK(scene.Current().With<FoliageVolumeBox>(
        box, [&size](const FoliageVolumeBox& value) noexcept { size = value.ShownTileSize(); }));
    return size;
}

} // namespace

// 심은 숲은 되돌리기 하나이고 볼륨의 것이다. 바뀐 것이 없으면 기록하지 않는다. 지우기는 볼륨이
// 심은 것만 지운다.
TEST(FoliageEditor_VolumesPlantAndClear) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    const usize painted = PaintBushes(scene, 0.0);
    REQUIRE(painted > 0 && scene.RespawnBlock(volume) == FoliageVolumeBlock::None);
    CHECK(scene.ClearBlock(volume) == FoliageVolumeBlock::NoPlants);
    REQUIRE(scene.Document().History().Reset() && scene.Grow(volume));
    const usize grown = scene.CountGrown(volume);
    REQUIRE(grown > 0);
    CHECK(scene.CountBushes() == painted + grown && scene.Document().History().UndoCount() == 1);
    CHECK(scene.Undo() && scene.CountGrown(volume) == 0 && scene.CountBushes() == painted);
    CHECK(scene.Redo() && scene.CountGrown(volume) == grown);

    REQUIRE(scene.Grow(volume));
    CHECK(scene.Document().History().UndoCount() == 1 && scene.CountGrown(volume) == grown);
    REQUIRE(scene.ClearBlock(volume) == FoliageVolumeBlock::None);
    scene.Forest().Clear(Span<const ObjectHandle>(&volume, 1));
    scene.Frame();
    CHECK(scene.CountGrown(volume) == 0 && scene.CountBushes() == painted);
    CHECK(scene.Document().History().UndoCount() == 2);
    CHECK(scene.Undo() && scene.CountGrown(volume) == grown);
}

// 단추가 꺼지는 까닭마다 하나다.
TEST(FoliageEditor_VolumesTellWhyTheyCannot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    const ObjectHandle bare = scene.AddVolume(0.0, 200.0, false);
    const ObjectHandle flat = scene.AddVolume(0.0, 0.0);
    CHECK(scene.Forest().RespawnBlock({}) == FoliageVolumeBlock::NoVolume);
    CHECK(scene.RespawnBlock(scene.ground) == FoliageVolumeBlock::NoVolume);
    CHECK(scene.ClearBlock(scene.ground) == FoliageVolumeBlock::NoVolume);
    CHECK(scene.RespawnBlock(bare) == FoliageVolumeBlock::NoSpawner);
    CHECK(scene.RespawnBlock(flat) == FoliageVolumeBlock::NoSpace);

    scene.block = EditorModeBlock::Tryout;
    CHECK(scene.RespawnBlock(volume) == FoliageVolumeBlock::LevelLocked);
    CHECK(scene.ClearBlock(volume) == FoliageVolumeBlock::LevelLocked);
    scene.Forest().Respawn(Span<const ObjectHandle>(&volume, 1));
    CHECK(!scene.Forest().IsRunning());
    scene.block = EditorModeBlock::None;
    {
        editor::TransactionScope scope(scene.Document().History(), "Open");
        CHECK(scene.RespawnBlock(volume) == FoliageVolumeBlock::EditOpen);
    }

    scene.Forest().Respawn(Span<const ObjectHandle>(&volume, 1));
    REQUIRE(scene.Forest().IsRunning());
    CHECK(scene.RespawnBlock(volume) == FoliageVolumeBlock::Running);
    CHECK(scene.ClearBlock(volume) == FoliageVolumeBlock::Running);
    // 까닭을 적는 글이 모두 있다.
    for (uint8 block = 1; block <= static_cast<uint8>(FoliageVolumeBlock::NoPlants); ++block) {
        CHECK(!FoliageVolumeBlockText(static_cast<FoliageVolumeBlock>(block)).IsEmpty());
    }

    scene.Forest().Cancel();
    REQUIRE(scene.EditAsset<FoliageSpawner>(
        scene.forest, [](FoliageSpawner& value) noexcept { value.foliageTypes.Clear(); }));
    CHECK(scene.RespawnBlock(volume) == FoliageVolumeBlock::NoTypes);
}

// 여럿이면 되는 것만 한다. 지우기도 고른 볼륨의 것만 지운다.
TEST(FoliageEditor_ManyVolumesDoWhatTheyCan) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle left = scene.AddVolume(-100.0, 90.0);
    const ObjectHandle right = scene.AddVolume(100.0, 90.0);
    const ObjectHandle bare = scene.AddVolume(0.0, 200.0, false);
    const ObjectHandle all[] = {bare, scene.ground, left, right};
    REQUIRE(scene.Forest().RespawnBlock(all) == FoliageVolumeBlock::None);
    REQUIRE(scene.Document().History().Reset() && scene.Grow(all));
    const usize onLeft = scene.CountGrown(left);
    REQUIRE(onLeft > 0 && scene.CountGrown(right) > 0);
    CHECK(scene.CountGrown(bare) == 0 && scene.Document().History().UndoCount() == 1);
    CHECK(scene.Forest().ClearBlock(all) == FoliageVolumeBlock::None);
    const ObjectHandle some[] = {bare, right};
    scene.Forest().Clear(some);
    scene.Frame();
    CHECK(scene.CountGrown(right) == 0 && scene.CountGrown(left) == onLeft);
}

// 볼륨을 지우면 그것이 심은 것만 함께 없어지고, 되돌리기 하나로 함께 돌아온다. 막는 볼륨은 지워도
// 아무 일이 없다.
TEST(FoliageEditor_PlantsGoWithTheirVolume) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(-100.0, 90.0);
    const ObjectHandle other = scene.AddVolume(100.0, 90.0);
    ObjectHandle blocker;
    {
        auto scope = scene.Document().History().BeginUnrecorded();
        auto made = scene.Current().SpawnActor<FoliageBlockingVolume>(SpawnParams::At(
            Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 900.0), Vec3d(1.0, 1.0, 1.0)),
            scene.level.levels->Level()));
        REQUIRE(scope && made);
        blocker = made.Value();
    }

    const usize painted = PaintBushes(scene, 0.0);
    const ObjectHandle both[] = {volume, other};
    REQUIRE(scene.Grow(both) && scene.Document().History().Reset());
    const Guid entity = scene.Current().GetEntityId(volume);
    const usize grown = scene.CountGrown(entity);
    const usize kept = scene.CountGrown(other);
    REQUIRE(painted > 0 && grown > 0 && kept > 0);

    REQUIRE(DeleteActor(scene, volume));
    CHECK(scene.CountGrown(entity) == 0 && scene.CountGrown(other) == kept);
    CHECK(scene.CountBushes() == painted + kept);
    CHECK(scene.Document().History().UndoCount() == 1);
    CHECK(scene.Undo() && scene.CountGrown(entity) == grown);
    CHECK(scene.CountBushes() == painted + kept + grown);
    // 되살린 볼륨의 것이라 다시 뿌려도 바뀌지 않는다.
    const ObjectHandle back = scene.Current().FindActorByEntityId(entity);
    REQUIRE(!back.IsNull() && scene.ClearBlock(back) == FoliageVolumeBlock::None);
    REQUIRE(scene.Redo());
    CHECK(scene.CountGrown(entity) == 0 && scene.CountBushes() == painted + kept);

    REQUIRE(DeleteActor(scene, blocker));
    CHECK(scene.CountBushes() == painted + kept);
}

// 볼륨의 사본은 아직 심은 것이 없다. 사본을 지워도 원본의 숲은 그대로다.
TEST(FoliageEditor_CopiedVolumesHaveNoPlants) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    REQUIRE(scene.Grow(volume));
    const usize grown = scene.CountGrown(volume);
    REQUIRE(grown > 0);
    ObjectHandle copy;
    {
        editor::TransactionScope scope(scene.Document().History(), "Duplicate");
        REQUIRE(editor::DuplicateActorsRecorded(scene.Document().History(), scene.Current(),
                                                Span<const ObjectHandle>(&volume, 1), {},
                                                Span<ObjectHandle>(&copy, 1)));
    }

    scene.Frame();
    CHECK(scene.CountGrown(copy) == 0 && scene.CountGrown(volume) == grown);
    CHECK(scene.ClearBlock(copy) == FoliageVolumeBlock::NoPlants);
    CHECK(scene.RespawnBlock(copy) == FoliageVolumeBlock::None);
    REQUIRE(DeleteActor(scene, copy));
    CHECK(scene.CountGrown(volume) == grown && scene.CountBushes() == grown);
}

// 편집 창에서 고치고 저장하지 않은 값으로 심는다.
TEST(FoliageEditor_VolumesUseUnsavedValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    REQUIRE(scene.Grow(volume));
    const usize before = scene.CountGrown(volume);
    REQUIRE(before > 0);
    REQUIRE(
        scene.EditAsset<FoliageTypeActor>(FixedId(BushAsset), [](FoliageTypeActor& type) noexcept {
            type.initialSeedDensity = 16.0f;
        }));
    REQUIRE(scene.Grow(volume));
    CHECK(scene.CountGrown(volume) > before * 2);
}

// 그만두면 레벨은 그대로다. Tryout을 시작해도 그만둔다.
TEST(FoliageEditor_StoppedVolumesLeaveTheLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    REQUIRE(scene.Document().History().Reset());
    const Span<const ObjectHandle> only(&volume, 1);
    scene.Forest().Respawn(only);
    scene.Forest().Cancel();
    CHECK(!scene.Forest().IsRunning());
    scene.Forest().Respawn(only);
    REQUIRE(scene.Forest().IsRunning());
    scene.block = EditorModeBlock::Tryout;
    scene.Frame();
    CHECK(!scene.Forest().IsRunning());
    scene.block = EditorModeBlock::None;
    CHECK(scene.CountBushes() == 0 && scene.Document().History().UndoCount() == 0);
    // 뿌리던 볼륨을 지우면 그만둔다.
    scene.Forest().Respawn(only);
    REQUIRE(DeleteActor(scene, volume) && scene.Finish());
    CHECK(scene.CountBushes() == 0);
}

// 다른 레벨을 열거나 Tryout으로 World를 멈추거나 편집기를 닫으면, 계산하는 일이 있어도 그만둔다.
TEST(FoliageEditor_ForestsStopWithTheirLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    scene.Forest().Respawn(Span<const ObjectHandle>(&volume, 1));
    REQUIRE(scene.Forest().IsRunning());
    scene.worldServices.Suspend();
    CHECK(scene.service.Volumes() == nullptr);
    scene.Frame();
    REQUIRE(scene.service.Volumes() != nullptr);
    CHECK(!scene.Forest().IsRunning() && scene.CountBushes() == 0);

    scene.Forest().Respawn(Span<const ObjectHandle>(&volume, 1));
    REQUIRE(scene.Forest().IsRunning());
    // 레벨을 닫을 때 모드를 먼저 끝내는 것은 편집기 창이 한다. 저장하지 않은 레벨은 버리고 닫는다.
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.level.levels->Close(true) && scene.service.Volumes() == nullptr);
    REQUIRE(scene.level.levels->Open(FixedId(editor_level_session_test::OtherLevelId)));
    REQUIRE(scene.service.Volumes() != nullptr && !scene.Forest().IsRunning());
    CHECK(scene.CountBushes() == 0);

    const ObjectHandle next = scene.AddVolume(0.0, 200.0);
    scene.Forest().Respawn(Span<const ObjectHandle>(&next, 1));
    CHECK(scene.Forest().IsRunning());
    // 도는 채로 장면이 없어진다.
}

// 볼륨을 아는 칸이 그대로면 식생을 다시 보지 않는다.
TEST(FoliageEditor_PlantedVolumesAreRemembered) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    FoliagePlantedVolumes planted;
    const auto has = [&]() noexcept { return planted.HasPlants(scene.Current(), volume); };
    CHECK(!planted.HasPlants(scene.Current(), {}) && planted.Searches() == 0);
    CHECK(!has() && !has() && planted.Searches() == 1);
    // 볼륨을 모르는 칸은 얼마나 칠해도 보지 않는다.
    REQUIRE(PaintBushes(scene, 0.0) > 0);
    CHECK(!has() && planted.Searches() == 1);
    REQUIRE(scene.Grow(volume));
    CHECK(has() && has() && planted.Searches() == 2);
    scene.Forest().Clear(Span<const ObjectHandle>(&volume, 1));
    CHECK(!has() && !has() && planted.Searches() == 3);
    CHECK(scene.Undo() && has() && scene.Redo() && !has());
}

// 켠 볼륨만 숲의 타일 크기를 보인다. 숲의 값을 고치면 따라간다.
TEST(FoliageEditor_VolumesShowTheirTiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    const ObjectHandle bare = scene.AddVolume(0.0, 200.0, false);
    CHECK(ShownTiles(scene, volume) == 0.0f);
    const auto show = [](FoliageVolume& value) noexcept { value.showDebugTiles = true; };
    scene.EditVolume(volume, show);
    scene.EditVolume(bare, show);
    scene.Frame();
    CHECK(ShownTiles(scene, volume) == ForestTileSize && ShownTiles(scene, bare) == 0.0f);
    REQUIRE(scene.EditAsset<FoliageSpawner>(
        scene.forest, [](FoliageSpawner& value) noexcept { value.tileSize = 2000.0f; }));
    scene.Frame();
    CHECK(ShownTiles(scene, volume) == 2000.0f);
    scene.EditVolume(volume, [](FoliageVolume& value) noexcept { value.showDebugTiles = false; });
    scene.Frame();
    CHECK(ShownTiles(scene, volume) == 0.0f);
}

// 명령은 고른 볼륨에 한다. 놓으면 셸에서 빠진다.
TEST(FoliageEditor_VolumeCommandsUseTheSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ForestScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    editor::ShellExtensions extensions(env.allocator);
    FoliageVolumeCommands commands;
    REQUIRE(commands.Register(extensions, scene.commands, scene.commandSet, scene.service, {}));
    CHECK(commands.Register(extensions, scene.commands, scene.commandSet, scene.service, {})
              .Error() == ErrorCode::AlreadyExists);
    REQUIRE(commands.Commands() != nullptr);
    const ui::CommandList& list = *commands.Commands();
    CHECK(SaysText(list.Describe(FoliageResimulateCommand), "Select a procedural foliage volume"));
    CHECK(!list.IsEnabled(FoliageResimulateCommand) && !list.IsEnabled(FoliageClearVolumesCommand));
    REQUIRE(scene.Document().Selection().Apply(
        {editor::SelectionMode::Replace, Span<const ObjectHandle>(&volume, 1)}));
    CHECK(list.IsEnabled(FoliageResimulateCommand) && !list.IsEnabled(FoliageClearVolumesCommand));
    REQUIRE(list.Execute(FoliageResimulateCommand) && scene.Finish());
    CHECK(scene.CountGrown(volume) > 0);
    CHECK(list.Execute(FoliageClearVolumesCommand) && scene.CountGrown(volume) == 0);
    commands.Release();
    commands.Release();
    CHECK(commands.Commands() == nullptr);
}

} // namespace rocks::test::foliage_volume_session_tests_file
#endif
