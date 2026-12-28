// 지형의 Create Volumes 시험이다(Docs/Design/VirtualTexture 9.1.4절): 볼륨이 없는 가상 텍스처만
// 만드는지, 높이를 담는 것의 맞추기, 읽지 못한 에셋, 실행 취소, 속성 창의 버튼.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/TerrainVolumes.h"
#include "BoundsDetailsScene.h"

#include <Terrain/World/TerrainWorldSubsystem.h>
#include <UiFramework/Controls/Button.h>
#include <World/EntityRef.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor::terrain_volumes_tests_file {

using namespace bounds_test;

namespace {

struct VolumesScene : DetailsScene {
    using DetailsScene::DetailsScene;

    ObjectHandle Terrain() noexcept {
        return setup.spawned.owner;
    }

    Span<const ObjectHandle> Volumes() noexcept {
        return GetWorld().GetSubsystem<RenderSceneSubsystem>()->VirtualTextureVolumeComponents();
    }

    // texture를 쓰는 볼륨의 수다.
    usize CountOf(AssetId texture) noexcept {
        usize count = 0;
        for (const ObjectHandle volume : Volumes()) {
            CHECK(GetWorld().With<Volume>(volume, [&](Volume& component) noexcept {
                count += component.VirtualTexture().asset == texture ? 1u : 0u;
            }));
        }

        return count;
    }

    bool Snaps(ObjectHandle volume) noexcept {
        bool snaps = false;
        CHECK(GetWorld().With<Volume>(
            volume, [&](Volume& component) noexcept { snaps = component.SnapsBoundsToTerrain(); }));
        return snaps;
    }

    // 볼륨이 맞출 Actor다.
    ObjectHandle AlignActorOf(ObjectHandle volume) noexcept {
        EntityRef held(VirtualTextureEditorAllocator());
        CHECK(GetWorld().With<Volume>(volume, [&](Volume& component) noexcept -> Result<void> {
            auto ref = component.BoundsAlignActor().ToRef(VirtualTextureEditorAllocator());
            if (!ref) {
                return Result<void>::Failure(ref.Error());
            }

            held = Move(ref.Value());
            return Result<void>::Success();
        }));
        return GetWorld().Resolve(held, Level());
    }

    // 지형의 X와 Y를 quads칸만큼 덮는지다.
    bool Covers(ObjectHandle volume, double quads) noexcept {
        const Optional<Transform> frame = setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
        if (!frame.HasValue()) {
            return false;
        }

        const Transform placed = WorldOf(volume);
        const Vec3d end = placed.TransformPoint(Vec3d(1.0, 1.0, 0.0));
        const Vec3d corner = frame->TransformPoint(Vec3d(quads, quads, 0.0));
        return placed.translation.x <= frame->translation.x + BoundsError &&
               placed.translation.y <= frame->translation.y + BoundsError &&
               end.x >= corner.x - BoundsError && end.y >= corner.y - BoundsError;
    }

    TerrainVolumeOutcome Create() noexcept {
        return TerrainVolumes::Create(GetWorld(), History(), setup.Packages(), Terrain());
    }
};

} // namespace

// 볼륨이 없는 것만, 되풀이된 것은 하나만 만든다. 실행 취소 한 번으로 모두 없어지고, 다시 하면 같은
// 값으로 돌아온다.
TEST(TerrainVolumes_CreatesMissingVolumes) {
    AssetEnv env;
    VolumesScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(OtherTexture));
    REQUIRE(scene.ListTexture(scene.Terrain(), GroundTexture));
    REQUIRE(scene.ListTexture(scene.Terrain(), AssetId{}));
    REQUIRE(scene.ListTexture(scene.Terrain(), GroundTexture));
    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    REQUIRE(!scene.AddVolume(Transform(), OtherTexture).IsNull());
    World& world = scene.GetWorld();
    REQUIRE(TerrainVolumes::CanCreate(world, scene.Terrain()));

    const usize undo = scene.History().UndoCount();
    TerrainVolumeOutcome outcome = scene.Create();
    CHECK(outcome.failure == ErrorCode::None);
    CHECK(outcome.problem == VirtualTextureVolumeProblem::None);
    CHECK(outcome.created == 1 && outcome.unaligned == 0 && outcome.unreadTextures == 0);
    CHECK(!TerrainVolumes::Message(outcome).IsValid());
    CHECK(scene.History().UndoCount() == undo + 1);
    REQUIRE(scene.Volumes().Size() == 2);
    CHECK(scene.CountOf(GroundTexture) == 1);
    const ObjectHandle made = scene.Volumes()[1];
    CHECK(!scene.Snaps(made));
    CHECK(scene.AlignActorOf(made) == scene.Terrain());
    CHECK(scene.Covers(made, OpsQuads));
    auto level = world.GetActorLevel(world.GetOwningActor(made));
    REQUIRE(level);
    CHECK(level.Value() == scene.Level());

    // 모두 있으면 아무것도 하지 않는다.
    CHECK(!TerrainVolumes::CanCreate(world, scene.Terrain()));
    outcome = scene.Create();
    CHECK(outcome.failure == ErrorCode::None && outcome.created == 0);
    CHECK(scene.History().UndoCount() == undo + 1);

    const Transform placed = scene.WorldOf(made);
    REQUIRE(scene.History().Undo());
    CHECK(scene.Volumes().Size() == 1 && scene.CountOf(GroundTexture) == 0);
    CHECK(TerrainVolumes::CanCreate(world, scene.Terrain()));
    REQUIRE(scene.History().Redo());
    REQUIRE(scene.CountOf(GroundTexture) == 1);
    CHECK(IsNear(scene.WorldOf(made).translation, placed.translation));
    CHECK(IsNear(scene.WorldOf(made).scale, placed.scale));
    CHECK(scene.AlignActorOf(made) == scene.Terrain());
}

// 높이나 변위를 담는 것은 정점에 맞춘다. 정점마다 texel을 줄 수 없으면 맞추지 않고 만들며 알린다.
// 실행 취소를 되돌려도 맞추기는 꺼진 채다.
TEST(TerrainVolumes_AlignsVertexValues) {
    for (const auto content :
         {VirtualTextureContent::WorldHeight, VirtualTextureContent::Displacement}) {
        AssetEnv env;
        VolumesScene scene(env);
        REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
        REQUIRE(scene.MakeTexture(GroundTexture, GroundTexturePath, 0,
                                  VirtualTextureTileSize::Texels64, content));
        // texel 64개는 component 하나(63칸)를 덮는다.
        TerrainVolumeOutcome outcome = scene.Create();
        REQUIRE(outcome.created == 1 && scene.Volumes().Size() == 1);
        CHECK(outcome.unaligned == 0 && !TerrainVolumes::Message(outcome).IsValid());
        CHECK(scene.Snaps(scene.Volumes()[0]) && scene.Covers(scene.Volumes()[0], OpsQuads));
        REQUIRE(scene.History().Undo());

        // region을 더해 넓어진 지형은 덮지 못한다.
        {
            auto unrecorded = scene.History().BeginUnrecorded();
            ObjectHandle region;
            ObjectHandle component;
            REQUIRE(unrecorded && scene.setup.SpawnRegion(region, component));
        }

        outcome = scene.Create();
        REQUIRE(outcome.created == 1 && scene.Volumes().Size() == 1);
        CHECK(outcome.unaligned == 1);
        CHECK(Says(TerrainVolumes::Message(outcome), "1 virtual texture is too small"));
        CHECK(!scene.Snaps(scene.Volumes()[0]));
        REQUIRE(scene.History().Undo() && scene.History().Redo());
        REQUIRE(scene.Volumes().Size() == 1);
        CHECK(!scene.Snaps(scene.Volumes()[0]));
    }
}

// 읽지 못한 에셋의 볼륨은 만들지 않고 나머지를 만든다. 모두 읽지 못하면 실행 취소가 늘지 않는다.
TEST(TerrainVolumes_SkipsUnreadTextures) {
    AssetEnv env;
    VolumesScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
    const usize undo = scene.History().UndoCount();
    TerrainVolumeOutcome outcome = scene.Create();
    CHECK(outcome.failure == ErrorCode::None);
    CHECK(outcome.created == 0 && outcome.unreadTextures == 1);
    CHECK(Says(TerrainVolumes::Message(outcome), "1 virtual texture could not be read"));
    CHECK(scene.Volumes().IsEmpty() && scene.History().UndoCount() == undo);

    REQUIRE(scene.ListTexture(scene.Terrain(), OtherTexture));
    REQUIRE(
        scene.MakeTexture(OtherTexture, OtherTexturePath, 1, VirtualTextureTileSize::Texels256));
    outcome = scene.Create();
    CHECK(outcome.created == 1 && outcome.unreadTextures == 1);
    CHECK(scene.CountOf(OtherTexture) == 1 && scene.CountOf(GroundTexture) == 0);
}

// 만든 볼륨을 놓을 수 없으면 모두 되돌리고 까닭을 알린다. 여기서는 component가 없는 지형이라 덮을
// 것이 없다.
TEST(TerrainVolumes_RevertsWhenNothingToCover) {
    AssetEnv env;
    VolumesScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.GetWorld().DestroyComponent(scene.setup.spawned.component));
        REQUIRE(scene.GetWorld().Settle());
    }

    REQUIRE(TerrainVolumes::CanCreate(scene.GetWorld(), scene.Terrain()));
    const usize undo = scene.History().UndoCount();
    const TerrainVolumeOutcome outcome = scene.Create();
    CHECK(outcome.failure == ErrorCode::None && !outcome.isPartlyChanged);
    CHECK(outcome.problem == VirtualTextureVolumeProblem::NothingToCover && outcome.created == 0);
    CHECK(Says(TerrainVolumes::Message(outcome), "No volume was created."));
    CHECK(scene.Volumes().IsEmpty() && scene.History().UndoCount() == undo);
    CHECK(scene.History().OpenId() == 0);
    CHECK(TerrainVolumes::CanCreate(scene.GetWorld(), scene.Terrain()));
}

// 지형이 아니거나 하지 못한 일은 그 까닭을 알린다.
TEST(TerrainVolumes_FailuresAndMessages) {
    AssetEnv env;
    VolumesScene scene(env);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle box = scene.AddBox(Vec3d::Zero(), Vec3d::Splat(10.0));
    REQUIRE(!box.IsNull());
    CHECK(TerrainVolumes::FindTerrain(world, world.GetOwningActor(box)).IsNull());
    CHECK(TerrainVolumes::FindTerrain(world, ObjectHandle{}).IsNull());
    CHECK(!TerrainVolumes::CanCreate(world, ObjectHandle{}));

    TerrainVolumeOutcome outcome;
    outcome.failure = ErrorCode::Busy;
    CHECK(Says(TerrainVolumes::Message(outcome), "Nothing was changed."));
    outcome.isPartlyChanged = true;
    CHECK(Says(TerrainVolumes::Message(outcome), "Some volumes may remain."));
    outcome = TerrainVolumeOutcome();
    outcome.problem = VirtualTextureVolumeProblem::ZeroSize;
    CHECK(Says(TerrainVolumes::Message(outcome),
               "No volume was created. The bounds have no size in X or Y."));
    outcome = TerrainVolumeOutcome();
    outcome.unaligned = 2;
    outcome.unreadMeshes = 1;
    CHECK(Says(TerrainVolumes::Message(outcome), "2 virtual textures are too small"));
    CHECK(Says(TerrainVolumes::Message(outcome), "Set Bounds.\n1 mesh could not be read"));
}

// region에서 눌러도 주 Actor의 목록으로 만들고 주 Actor에 맞춘다. region의 목록은 보지 않는다.
// 만들고 나면 눌리지 않고, 실행 취소하면 다시 눌린다.
TEST(TerrainVolumeDetails_ButtonOnARegion) {
    AssetEnv env;
    VolumesScene scene(env);
    REQUIRE(scene.ready && scene.OpenInspector());
    REQUIRE(scene.AddTerrain(AssetId{}));
    ObjectHandle region;
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        ObjectHandle component;
        REQUIRE(unrecorded && scene.setup.SpawnRegion(region, component));
    }

    REQUIRE(scene.ListTexture(region, OtherTexture));
    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    REQUIRE(scene.Inspect({&region, 1}));
    const SharedPtr<ui::Element> cell = scene.ValueCell("CreateVolumes");
    auto* const button = PartAt<ui::Button>(cell, 0);
    REQUIRE(button != nullptr);
    button->UpdateBoundAttributes();
    CHECK(!button->IsEnabled());

    REQUIRE(scene.ListTexture(scene.Terrain(), GroundTexture));
    button->UpdateBoundAttributes();
    REQUIRE(button->IsEnabled());

    // Tryout이 도는 동안에는 편집 World에 놓지 않는다.
    scene.isTryoutInProgress = true;
    PressKey(*button);
    CHECK(scene.Volumes().IsEmpty());
    button->UpdateBoundAttributes();
    CHECK(!button->IsEnabled());
    scene.isTryoutInProgress = false;
    button->UpdateBoundAttributes();
    REQUIRE(button->IsEnabled());
    PressKey(*button);
    REQUIRE(scene.Volumes().Size() == 1);
    CHECK(scene.CountOf(GroundTexture) == 1);
    CHECK(scene.AlignActorOf(scene.Volumes()[0]) == scene.Terrain());
    button->UpdateBoundAttributes();
    CHECK(!button->IsEnabled());
    REQUIRE(scene.History().Undo());
    button->UpdateBoundAttributes();
    CHECK(button->IsEnabled());

    // 한 지형의 것을 함께 골라도 버튼은 하나다.
    const ObjectHandle both[] = {scene.Terrain(), region};
    REQUIRE(scene.Inspect(both));
    CHECK(scene.FindRow("CreateVolumes") != 0);
}

} // namespace rocks::editor::terrain_volumes_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
