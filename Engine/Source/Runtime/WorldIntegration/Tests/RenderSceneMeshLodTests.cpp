#include "RenderSceneTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 렌더 장면이 화면 크기로 메시 LOD를 고르는 시험이다(Docs/Design/EngineRuntime 30.9절 ML2·ML3):
// 정적 메시는 고른 LOD로 바꾸고, 스킨 메시는 새 LOD를 올린 뒤 자세와 함께 바꾼다.
namespace rocks::test {

namespace render_scene_mesh_lod_tests_file {

using namespace rocks::test::render_scene_test_support;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::SettingsFixture;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;
using rocks::test::skinned_mesh_component_tests_file::VillainAsset;

// 정적 메시의 LOD 문턱이다. 수평 90도인 정사각형 view에서 화면 크기는 반지름 ÷ 거리다.
constexpr float StaticSizes[] = {1.0f, 0.5f, 0.25f};
constexpr double StaticRadius = 100.0;
// LOD 0·1·2를 고르는 거리다. 스킨 시험 메시(반지름 √3000, 문턱 1·0.5·0.25, hysteresis 0.05)에도
// 맞다. LOD 1의 거리에서는 LOD 2에서 돌아올 때도 LOD 1이다.
constexpr double StaticDistances[] = {100.0, 300.0, 5000.0};
constexpr double SkinnedDistances[] = {60.0, 150.0, 5000.0};

constexpr double FrameSeconds = 1.0 / 60.0;
// 할당 실패를 차례로 넣는 시험의 상한이다. 한 프레임의 할당은 이보다 훨씬 적다.
constexpr uint64 MaxFailedAttempts = 64;
// 실패한 프레임 뒤 LOD를 모두 바꾸고 놓을 것을 놓기까지 넉넉한 프레임 수다.
constexpr int32 RecoveryFrames = 6;

const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

bool KeepsInstances(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.IsEmpty() && Changes(frame).removes.IsEmpty();
}

bool Switches(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.Size() == 1 && Changes(frame).removes.Size() == 1;
}

// 원점 쪽을 보는 카메라가 있는 장면이다.
struct LodRig : SceneRig {
    static uint32 Views(void* user, World&, Span<render::ViewDesc> out) noexcept {
        const LodRig& rig = *static_cast<const LodRig*>(user);
        if (rig.keepsFirstView) {
            // 두 번째 카메라만 다시 그린다.
            rig.scene->KeepLodView(render::ViewId{SlotHandle{0, 1}});
            rig.Fill(out[0], 1);
            return 1;
        }

        for (uint32 index = 0; index < rig.viewCount; ++index) {
            rig.Fill(out[index], index);
        }

        return rig.viewCount;
    }

    void Fill(render::ViewDesc& view, uint32 camera) const noexcept {
        view.id = render::ViewId{SlotHandle{camera, 1}};
        view.cameraLocation = cameras[camera];
        view.horizontalFov = math::Pi<double> * 0.5;
        view.renderSize = IntVec2(1000, 1000);
        view.bufferSize = IntVec2(1000, 1000);
        view.outputSize = IntVec2(1000, 1000);
    }

    // 카메라 하나를 원점에서 distance만큼 뗀다. LOD는 다음 프레임부터 이 자리로 고른다.
    void Look(double distance) noexcept {
        cameras[0] = Vec3d(-distance, 0.0, 0.0);
        viewCount = 1;
    }

    // rig.Frame과 같되 view를 싣는다.
    bool ViewFrame(RenderSceneFrame& frame) noexcept {
        (void)arena.Reset();
        const Result<void> advanced =
            ticks ? world->Tick(FrameSeconds) : world->UpdateEditorFrame(FrameSeconds);
        if (!advanced) {
            return false;
        }

        if (failOnAttempt != 0) {
            worldGate.FailOnAttempt(failOnAttempt);
        }

        connection->Update();
        return connection->BuildFrame(arena, &Views, this, frame).IsOk();
    }

    // 장면이 하는 attempt번째 할당 하나가 실패하는 프레임이다. 그만큼 할당하지 않았으면 거짓이다.
    bool FailingFrame(uint64 attempt) noexcept {
        failOnAttempt = attempt;
        RenderSceneFrame frame;
        if (ViewFrame(frame)) {
            connection->Commit(true);
        }

        failOnAttempt = 0;
        const bool failed = worldGate.Attempts() >= attempt;
        worldGate.DisableFailure();
        return failed;
    }

    // 프레임을 몇 번 보낸다.
    bool Run(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            RenderSceneFrame frame;
            if (!ViewFrame(frame) || !Accept(*this)) {
                return false;
            }
        }

        return true;
    }

    // 카메라를 옮긴 프레임 하나를 보낸다. 이 프레임에는 LOD가 바뀌지 않는다.
    bool MoveCamera(double distance) noexcept {
        Look(distance);
        RenderSceneFrame frame;
        const bool kept = ViewFrame(frame) && KeepsInstances(frame);
        connection->Commit(true);
        return kept;
    }

    // 아무것도 바뀌지 않는 프레임이 count번 이어지는지다.
    bool StaysFor(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            RenderSceneFrame frame;
            const bool kept = ViewFrame(frame) && KeepsInstances(frame);
            connection->Commit(true);
            if (!kept) {
                return false;
            }
        }

        return true;
    }

    // --- 정적 메시 ---

    StaticMeshLoadInfo MeshInfo() noexcept {
        StaticMeshLoadInfo info(allocator);
        info.materialSlotCount = 1;
        info.renderLodCount = MeshLodCount;
        info.bounds.boxExtent = Vec3d(StaticRadius, StaticRadius, StaticRadius);
        info.bounds.sphereRadius = StaticRadius;
        CHECK(info.renderSlotMaterials.TryPushBack(MaterialAsset));
        CHECK(info.lodScreenSizes.TryAppend(Span<const float>(StaticSizes, MeshLodCount)));
        return info;
    }

    bool ApplyMesh(const StaticMeshLoadInfo& info) noexcept {
        return Static([&](StaticMeshComponent& mesh) noexcept {
            return mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        });
    }

    template <class Edit>
    bool Static(Edit&& edit) noexcept {
        return IsTrue(world->With<StaticMeshComponent>(component, edit));
    }

    // 원점에 정적 메시를 놓는다.
    bool AddStatic() noexcept {
        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        ObjectHandle actor;
        component = AddMesh(actor);
        return !component.IsNull() && ApplyMesh(MeshInfo());
    }

    // 정적 메시를 놓고 LOD 0을 그린다.
    bool ShowStatic() noexcept {
        Look(StaticDistances[0]);
        RenderSceneFrame frame;
        if (!Begin() || !AddStatic() || !ViewFrame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        connection->Commit(true);
        return resources.lastMeshKey.lod == 0 && StaysFor(1);
    }

    // 다음 프레임 하나에 옛 LOD를 빼고 lod를 넣는지다.
    bool SwitchesTo(uint32 lod) noexcept {
        RenderSceneFrame frame;
        if (!ViewFrame(frame)) {
            return false;
        }

        const bool switched = Switches(frame);
        const render::RenderInstanceId next =
            switched ? Changes(frame).adds[0].id : render::RenderInstanceId{};
        connection->Commit(true);
        return switched && scene->FindInstanceLod(next) == lod;
    }

    int32 Users(AssetId asset) noexcept {
        return resources.Ensure(asset).users;
    }

    static constexpr uint32 MaxCameras = 2;
    Vec3d cameras[MaxCameras];
    uint32 viewCount = 0;
    // 첫 카메라는 앞 그림을 남기고 두 번째 카메라만 그린다.
    bool keepsFirstView = false;
    // 거짓이면 컴포넌트를 Tick하지 않는다(멈춘 World, 레벨 에디터의 편집 World).
    bool ticks = true;
    // 0이 아니면 다음 프레임에 장면이 하는 이 번째 할당을 실패시킨다.
    uint64 failOnAttempt = 0;
    ObjectHandle component{};
};

// 스킨 메시 장면이다. 메시 최소 LOD는 0이고 slot 0 머티리얼은 MaterialAsset이다.
struct SkinnedLodRig : LodRig {
    explicit SkinnedLodRig(int32 minLod = 0) noexcept : settings(allocator, types), assets(*this) {
        ready = settings.ready && assets.ready;
        if (auto mesh = assets.Write(); mesh && mesh.Value().Get()) {
            mesh.Value().Get().Value()->minLod.defaultValue = minLod;
        }

        lods = assets.ReadWithLods(allocator, MeshLodCount);
        ready = ready && lods && Begin();
        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    }

    ObjectHandle AddSkinned(AssetId asset = HeroAsset) noexcept {
        auto spawned = world->SpawnActor<SceneActor>();
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<SkeletalMeshComponent>(spawned.Value());
        if (!added || !Skinned(added.Value(), [&](SkeletalMeshComponent& mesh) noexcept {
                SoftObjectRef<SkinnedAsset> hero(allocator);
                SoftObjectRef<MaterialBase> material(allocator);
                return hero.TryAssign(asset, {}).IsOk() &&
                       material.TryAssign(MaterialAsset, {}).IsOk() &&
                       mesh.SetSkinnedAsset(hero).IsOk() && mesh.SetMaterial(0, material).IsOk() &&
                       mesh.ApplyLoadedSkinnedMesh(asset, lods).IsOk();
            })) {
            return {};
        }

        return added.Value();
    }

    // 스킨 메시 하나를 놓고 LOD 0을 그린다.
    bool ShowSkinned() noexcept {
        Look(SkinnedDistances[0]);
        component = ready ? AddSkinned() : ObjectHandle{};
        RenderSceneFrame frame;
        if (component.IsNull() || !ViewFrame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        connection->Commit(true);
        return StaysFor(1) && Lod(component) == 0;
    }

    template <class Edit>
    bool Skinned(ObjectHandle mesh, Edit&& edit) noexcept {
        return IsTrue(world->With<SkeletalMeshComponent>(mesh, edit));
    }

    int32 Lod(ObjectHandle mesh) noexcept {
        auto lod = world->With<SkeletalMeshComponent>(
            mesh, [](SkeletalMeshComponent& value) noexcept { return value.RenderLod(); });
        return lod ? lod.Value() : -1;
    }

    // 다음 두 프레임 안에 lod로 바뀌는지다: 준비를 확인한 프레임, 컴포넌트가 바꾼 프레임이다.
    // instances는 함께 바뀌는 메시 수다.
    bool SwitchesTo(int32 lod, usize instances = 1) noexcept {
        RenderSceneFrame frame;
        if (!StaysFor(1) || !ViewFrame(frame)) {
            return false;
        }

        // 새 인스턴스는 새 LOD의 자세를 같은 packet에 갖는다.
        const render::SceneChangeList& changes = Changes(frame);
        bool switched = changes.adds.Size() == instances && changes.removes.Size() == instances &&
                        Lod(component) == lod;
        for (const render::RenderInstanceAdd& add : changes.adds) {
            usize poses = 0;
            for (const render::RenderSkinPose& pose : changes.skinPoses) {
                poses +=
                    pose.id == add.id && pose.morphWeights.Size() == static_cast<usize>(lod) + 1
                        ? 1u
                        : 0u;
            }

            switched = switched && poses == 1;
        }

        connection->Commit(true);
        return switched;
    }

    SettingsFixture settings;
    SkinnedAssets assets;
    SharedPtr<const SkinnedMeshShared> lods;
    bool ready = false;
};

struct ViewAccess : SkeletalMeshComponent {
    using SkeletalMeshComponent::RenderedView;
    using SkeletalMeshComponent::TakeRenderedView;
};

// mesh와 그 follower가 앞 Tick 뒤로 들은 화면 크기를 가져온다.
ViewAccess::RenderedView TakeView(SkinnedLodRig& rig, ObjectHandle mesh) noexcept {
    ViewAccess::RenderedView view;
    CHECK(rig.Skinned(mesh, [&view](SkeletalMeshComponent& component) noexcept {
        view = (component.*(&ViewAccess::TakeRenderedView))();
        return true;
    }));
    return view;
}

} // namespace render_scene_mesh_lod_tests_file

using namespace render_scene_mesh_lod_tests_file;

// 카메라가 멀어지고 가까워지면 한 프레임에 LOD를 바꾼다. 그대로면 packet에 변화가 없다.
TEST(WorldIntegration_StaticLodFollowsDistance) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    for (const uint32 lod : {1u, 2u, 1u, 0u, 2u, 0u}) {
        REQUIRE(rig.MoveCamera(StaticDistances[lod]));
        CHECK(rig.SwitchesTo(lod));
        CHECK(rig.StaysFor(2));
    }

    CHECK(rig.scene->LivePrimitives() == 1 && rig.scene->PendingPrimitives() == 0);
}

// view를 이미 알면 처음부터 고른 LOD로 그린다.
TEST(WorldIntegration_StaticLodStartsAtSelectedLod) {
    LodRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(rig.MoveCamera(StaticDistances[2]));
    REQUIRE(rig.AddStatic());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && rig.resources.lastMeshKey.lod == 2);
    CHECK(rig.Users(MeshAsset) == 1);
    rig.connection->Commit(true);
    CHECK(rig.StaysFor(2));
}

// 새 LOD를 기다리는 동안 앞 LOD를 그린다. 기다리다 돌아오면 아무것도 바뀌지 않는다.
TEST(WorldIntegration_StaticLodWaitsForMesh) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    rig.resources.waitingLod = 1;
    REQUIRE(rig.MoveCamera(StaticDistances[1]));
    CHECK(rig.StaysFor(2));
    CHECK(rig.scene->PendingPrimitives() == 1);
    REQUIRE(rig.MoveCamera(StaticDistances[0]));
    CHECK(rig.StaysFor(2));
    CHECK(rig.scene->PendingPrimitives() == 0);

    REQUIRE(rig.MoveCamera(StaticDistances[1]));
    CHECK(rig.StaysFor(1));
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(rig.SwitchesTo(1));
}

// 메시가 움직이거나, 커지거나, 문턱·최소 LOD가 바뀌어도 다시 고른다.
TEST(WorldIntegration_StaticLodFollowsComponent) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    const auto moveTo = [&](double x) noexcept {
        return rig.Static([x](StaticMeshComponent& mesh) noexcept {
            return mesh.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
        });
    };
    REQUIRE(moveTo(StaticDistances[2]));
    CHECK(rig.SwitchesTo(2));
    REQUIRE(moveTo(0.0));
    CHECK(rig.SwitchesTo(0));

    // 메시가 작아지면 거칠어진다. 컴포넌트를 키우면 되돌아간다.
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeScale(Vec3d(0.4, 0.4, 0.4)).IsOk();
    }));
    CHECK(rig.SwitchesTo(1));
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeScale(Vec3d::One()).IsOk();
    }));
    CHECK(rig.SwitchesTo(0));

    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        mesh.SetOverrideMinLod(true);
        return mesh.SetMinLod(1).IsOk();
    }));
    CHECK(rig.SwitchesTo(1));
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        mesh.SetOverrideMinLod(false);
        return true;
    }));
    CHECK(rig.SwitchesTo(0));

    // 다시 읽은 메시의 문턱이 다르다.
    StaticMeshLoadInfo info = rig.MeshInfo();
    info.lodScreenSizes[2] = 2.0f;
    REQUIRE(rig.ApplyMesh(info));
    CHECK(rig.SwitchesTo(2));
}

// 고정 LOD, LOD 하나, Polyte 메시, 문턱을 모르는 메시는 화면 크기로 고르지 않는다. 고정을 풀면
// 다시 고른다.
TEST(WorldIntegration_StaticLodSelectsOnlyWhenAutomatic) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    const auto force = [&](int32 model) noexcept {
        return rig.Static([model](StaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(model).IsOk();
        });
    };
    REQUIRE(force(2));
    CHECK(rig.SwitchesTo(1));
    REQUIRE(rig.MoveCamera(StaticDistances[2]));
    CHECK(rig.StaysFor(2));
    REQUIRE(force(0));
    CHECK(rig.SwitchesTo(2));

    StaticMeshLoadInfo polyte = rig.MeshInfo();
    polyte.hasPolyte = true;
    REQUIRE(rig.ApplyMesh(polyte));
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.StaysFor(2));

    StaticMeshLoadInfo unknown = rig.MeshInfo();
    unknown.lodScreenSizes.Clear();
    REQUIRE(rig.ApplyMesh(unknown));
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.StaysFor(2));

    StaticMeshLoadInfo single = rig.MeshInfo();
    single.renderLodCount = 1;
    REQUIRE(single.lodScreenSizes.TryResize(1));
    REQUIRE(rig.ApplyMesh(single));
    CHECK(rig.SwitchesTo(0));
    CHECK(rig.StaysFor(2));

    REQUIRE(rig.ApplyMesh(rig.MeshInfo()));
    CHECK(rig.SwitchesTo(2));
}

// view가 없는 프레임 뒤에는 앞 LOD를 그대로 둔다. view가 여럿이면 가장 자세한 LOD다.
TEST(WorldIntegration_StaticLodUsesEveryView) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    REQUIRE(rig.MoveCamera(StaticDistances[1]));
    REQUIRE(rig.SwitchesTo(1));
    rig.cameras[0] = Vec3d(-StaticDistances[2], 0.0, 0.0);
    rig.viewCount = 0;
    CHECK(rig.StaysFor(3));

    rig.cameras[1] = Vec3d(0.0, StaticDistances[0], 0.0);
    rig.viewCount = 2;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(0));
    rig.viewCount = 1;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(2));
}

// 다시 그리지 않은 view의 자리도 고르는 데 남는다. 남기지 않으면 그 view가 없는 것으로 고른다.
TEST(WorldIntegration_StaticLodKeepsUndrawnView) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    rig.cameras[1] = Vec3d(-StaticDistances[2], 0.0, 0.0);
    rig.viewCount = 2;
    REQUIRE(rig.StaysFor(2));
    rig.keepsFirstView = true;
    CHECK(rig.StaysFor(4));
    CHECK(rig.scene->LodViews().Size() == 2);

    rig.keepsFirstView = false;
    rig.cameras[0] = rig.cameras[1];
    rig.viewCount = 1;
    CHECK(rig.StaysFor(1));
    CHECK(rig.SwitchesTo(2));
    // 모르는 view는 남지 않는다.
    rig.scene->KeepLodView(render::ViewId{SlotHandle{7, 1}});
    CHECK(rig.StaysFor(1));
    CHECK(rig.scene->LodViews().Size() == 1);
}

// render.force_lod는 고정 LOD보다 먼저다. 최소 LOD와 마지막 LOD로 자른다. 배율 설정은 다음
// 프레임부터 쓴다.
TEST(WorldIntegration_StaticLodSettings) {
    LodRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.ShowStatic());
    REQUIRE(settings.Assign("render.force_lod", "1"));
    CHECK(rig.SwitchesTo(1));
    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(3).IsOk(); }));
    CHECK(rig.StaysFor(2));
    REQUIRE(settings.Assign("render.force_lod", "7"));
    CHECK(rig.SwitchesTo(2));
    REQUIRE(settings.Assign("render.force_lod", "0"));
    CHECK(rig.SwitchesTo(0));
    // 음수는 모두 끔이다. 고정 LOD로 돌아간다.
    REQUIRE(settings.Assign("render.force_lod", "-5"));
    CHECK(rig.SwitchesTo(2));
    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(0).IsOk(); }));
    CHECK(rig.SwitchesTo(0));

    // 화면 크기 1인 자리에서 LOD 1의 문턱이 0.5 × 3이 된다.
    REQUIRE(settings.Assign("render.static_mesh.lod_distance_scale", "3"));
    CHECK(rig.SwitchesTo(1));
    REQUIRE(settings.Assign("render.static_mesh.lod_distance_scale", "1"));
    CHECK(rig.SwitchesTo(0));
}

// 컴포넌트를 부수거나 연결을 떼면 표에서도 빠진다. 같은 자리에 온 새 메시는 자기 값으로 고른다.
TEST(WorldIntegration_StaticLodForgetsRemovedMesh) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    REQUIRE(rig.MoveCamera(StaticDistances[2]));
    REQUIRE(rig.SwitchesTo(2));
    REQUIRE(rig.world->DestroyComponent(rig.component));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).removes.Size() == 1 && Changes(frame).adds.IsEmpty());
    rig.connection->Commit(true);

    ObjectHandle actor;
    rig.component = rig.AddMesh(actor);
    REQUIRE(!rig.component.IsNull());
    // SetTestMesh는 문턱을 주지 않는다. 앞 메시의 항목이 남아 있으면 LOD 2가 된다.
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && rig.resources.lastMeshKey.lod == 0);
    rig.connection->Commit(true);
    CHECK(rig.StaysFor(2));
}

// 스킨 메시는 새 LOD가 준비된 뒤에 LOD와 자세를 같은 프레임에 바꾼다. 다 바꾸면 미리 잡은 것을
// 놓는다.
TEST(WorldIntegration_SkinnedLodFollowsDistance) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    for (const int32 lod : {1, 2, 1, 0, 2, 0}) {
        REQUIRE(rig.MoveCamera(SkinnedDistances[lod]));
        CHECK(rig.SwitchesTo(lod));
        CHECK(rig.StaysFor(2));
        REQUIRE(Accept(rig));
        CHECK(rig.Users(HeroAsset) == 1 && rig.Users(MaterialAsset) == 1);
    }
}

// 아직 그린 것이 없으면 기다리지 않고 고른 LOD를 바로 쓴다.
TEST(WorldIntegration_SkinnedLodStartsAtSelectedLod) {
    SkinnedLodRig rig;
    REQUIRE(rig.ready && rig.MoveCamera(SkinnedDistances[2]));
    rig.resources.meshReady = false;
    rig.component = rig.AddSkinned();
    REQUIRE(!rig.component.IsNull());
    REQUIRE(rig.StaysFor(2));
    CHECK(rig.Lod(rig.component) == 2);
    rig.resources.meshReady = true;
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && rig.resources.lastMeshKey.lod == 2);
    rig.connection->Commit(true);
}

// 메시, 머티리얼을 차례로 기다린다. 그동안 컴포넌트의 LOD는 그대로여서 자세가 계속 바뀐다.
TEST(WorldIntegration_SkinnedLodWaitsForResources) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    // LOD 2는 slot 1도 쓴다.
    SoftObjectRef<MaterialBase> second(rig.allocator);
    REQUIRE(second.TryAssign(LightFunctionAsset, {}));
    REQUIRE(rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetMaterial(1, second).IsOk();
    }));
    const uint32 slots[] = {0, 1};
    rig.resources.lodSectionSlots[2] = Span<const uint32>(slots, 2);
    // 머티리얼을 바꾸면 인스턴스를 다시 만든다.
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    REQUIRE(rig.StaysFor(1));

    rig.resources.waitingLod = 2;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    uint64 poseFrame = 0;
    const auto stillAnimates = [&]() noexcept {
        constexpr uint64 FrameStep = 1000;
        poseFrame += FrameStep;
        if (!rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
                return mesh.RefreshSkinning(poseFrame).IsOk();
            })) {
            return false;
        }

        const bool sent = rig.ViewFrame(frame) && KeepsInstances(frame) &&
                          Changes(frame).skinPoses.Size() == 1 &&
                          Changes(frame).skinPoses[0].morphWeights.Size() == 1;
        rig.connection->Commit(true);
        return sent && rig.Lod(rig.component) == 0;
    };
    CHECK(stillAnimates());
    CHECK(rig.resources.lastMeshKey.lod == 2 && rig.Users(HeroAsset) == 2);
    CHECK(rig.Users(LightFunctionAsset) == 0);
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(stillAnimates());
    CHECK(rig.Users(LightFunctionAsset) == 1);
    CHECK(stillAnimates());
    // 기다린다고 요청을 거듭하지 않는다.
    CHECK(rig.Users(HeroAsset) == 2 && rig.Users(LightFunctionAsset) == 1);

    rig.resources.Ensure(LightFunctionAsset).state = MaterialRenderState::Ready;
    CHECK(rig.SwitchesTo(2));
    CHECK(rig.StaysFor(1));
    REQUIRE(Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(MaterialAsset) == 1 &&
          rig.Users(LightFunctionAsset) == 1);
}

// 기다리는 동안 원하는 LOD가 바뀌면 올리던 것을 놓는다. 지금 LOD로 돌아오면 놓기만 한다.
TEST(WorldIntegration_SkinnedLodChangesMindWhileWaiting) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    rig.resources.waitingLod = 2;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(2));
    CHECK(rig.Users(HeroAsset) == 2);

    REQUIRE(rig.MoveCamera(SkinnedDistances[0]));
    REQUIRE(rig.StaysFor(2) && Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Lod(rig.component) == 0);

    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(1));
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    CHECK(rig.SwitchesTo(1));
    CHECK(rig.StaysFor(1));
    REQUIRE(Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1);
}

// 올리지 못한 LOD는 고르지 않고 지금 LOD로 계속 움직인다. 다시 요청하지도 않는다.
TEST(WorldIntegration_SkinnedLodKeepsCurrentWhenNextFails) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    rig.resources.waitingLod = 2;
    rig.resources.waitingLodFailed = true;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    CHECK(rig.StaysFor(3));
    CHECK(rig.Lod(rig.component) == 0 && rig.Users(HeroAsset) == 2);

    // 다른 LOD는 쓸 수 있다.
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    CHECK(rig.SwitchesTo(1));
}

// follower의 새 LOD까지 준비된 뒤에 leader와 follower가 같은 프레임에 바뀐다.
TEST(WorldIntegration_SkinnedLodWaitsForFollowers) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    const ObjectHandle follower = rig.AddSkinned(VillainAsset);
    REQUIRE(!follower.IsNull());
    REQUIRE(rig.Skinned(follower, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetLeaderPoseComponent(rig.component).IsOk();
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.StaysFor(2));

    rig.resources.waitingLod = 1;
    rig.resources.waitingAsset = VillainAsset;
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    CHECK(rig.StaysFor(2));
    CHECK(rig.Lod(rig.component) == 0 && rig.Lod(follower) == 0);
    CHECK(rig.Users(HeroAsset) == 2 && rig.Users(VillainAsset) == 2);
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(rig.SwitchesTo(1, 2));
    CHECK(rig.Lod(follower) == 1);
    CHECK(rig.StaysFor(1));
    REQUIRE(Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);

    // leader의 LOD를 따르지 않는 follower는 스스로 고르고, leader는 기다리지 않는다.
    REQUIRE(rig.Skinned(follower, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetIgnoreLeaderPoseComponentLod(true);
        return true;
    }));
    REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    REQUIRE(rig.StaysFor(2));
    rig.resources.waitingLod = 2;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    CHECK(rig.SwitchesTo(2));
    CHECK(rig.Lod(follower) == 1);
}

// 간격을 화면 크기로 정하는 메시에는 프레임마다 화면 크기를 알린다. 어느 시점에도 들지 않으면
// 크기를 남기지 않는다(Docs/Design/AnimationBudget 6.1절).
TEST(WorldIntegration_SkinnedMeshHearsItsScreenSize) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    ViewAccess::RenderedView view;
    const auto look = [&rig, &view](double distance) noexcept {
        view = {};
        rig.Look(distance);
        // 그린 프레임이 끝나면 그 시점의 크기를 안다.
        REQUIRE(rig.Run(1));
        view = TakeView(rig, rig.component);
    };
    look(1000.0);
    CHECK(!view.isMeasured);
    REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetEnableUpdateRateOptimizations(true);
        return true;
    }));
    look(1000.0);
    double expected = 0.0;
    REQUIRE(rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
        const ComponentBounds& bounds = mesh.Bounds();
        expected = bounds.sphereRadius / (bounds.origin - rig.cameras[0]).Length();
        return expected > 0.0;
    }));
    CHECK(view.isDrawn && view.isMeasured && view.isSeen);
    CHECK(math::Abs(static_cast<double>(view.screenSize) - expected) < 1.0e-5);
    // 카메라가 지나쳐 등을 진다.
    look(-5000.0);
    CHECK(view.isDrawn && view.isMeasured && !view.isSeen);
    look(2000.0);
    CHECK(view.isSeen);
}

// 시점이 없는 World는 크기를 알리지 않는다. 처음 그린 프레임이 끝나면 바로 안다.
TEST(WorldIntegration_NoViewMeasuresNoMesh) {
    SkinnedLodRig rig;
    REQUIRE(rig.ready);
    rig.viewCount = 0;
    rig.component = rig.AddSkinned();
    REQUIRE(!rig.component.IsNull());
    REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetEnableUpdateRateOptimizations(true);
        return true;
    }));
    REQUIRE(rig.Run(3));
    CHECK(!TakeView(rig, rig.component).isMeasured);
    rig.Look(1000.0);
    REQUIRE(rig.Run(1));
    const ViewAccess::RenderedView view = TakeView(rig, rig.component);
    CHECK(view.isMeasured && view.isSeen);
}

// 숨긴 leader는 그려지는 follower가 들은 크기를 가져간다. leader가 이 기능을 끄면 follower를 더
// 재지 않는다.
TEST(WorldIntegration_HiddenLeaderHearsItsFollowers) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    const ObjectHandle follower = rig.AddSkinned(VillainAsset);
    REQUIRE(!follower.IsNull());
    REQUIRE(rig.Skinned(follower, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetLeaderPoseComponent(rig.component).IsOk();
    }));
    const auto isFollowerMeasured = [&]() noexcept {
        return rig.Skinned(follower, [](SkeletalMeshComponent& mesh) noexcept {
            return mesh.WantsRenderedScreenSize();
        });
    };
    REQUIRE(rig.Run(2));
    CHECK(!isFollowerMeasured());
    const auto enable = [&](bool enabled) noexcept {
        return rig.Skinned(rig.component, [enabled](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetVisibility(false);
            mesh.SetEnableUpdateRateOptimizations(enabled);
            return true;
        });
    };
    REQUIRE(enable(true) && rig.Run(3));
    CHECK(isFollowerMeasured());
    const ViewAccess::RenderedView view = TakeView(rig, rig.component);
    CHECK(view.isDrawn && view.isSeen && view.screenSize > 0.0f);

    // LOD는 그려지는 메시의 것이다. leader도 그리면 가장 낮은 번호다.
    REQUIRE(rig.Skinned(follower, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetIgnoreLeaderPoseComponentLod(true);
        return mesh.SetForcedLodModel(3).IsOk();
    }));
    REQUIRE(rig.Run(3));
    CHECK(rig.Lod(rig.component) == 0 && rig.Lod(follower) == 2);
    CHECK(TakeView(rig, rig.component).lod == 2);
    REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetVisibility(true);
        return true;
    }));
    CHECK(TakeView(rig, rig.component).lod == 0);
    REQUIRE(enable(false) && rig.Run(1));
    CHECK(!isFollowerMeasured());
}

// 컴포넌트의 최소 LOD와 고정 LOD를 넘는 LOD는 올리지 않는다.
TEST(WorldIntegration_SkinnedLodRespectsComponentLimits) {
    constexpr int32 MeshMinLod = 1;
    SkinnedLodRig rig(MeshMinLod);
    rig.Look(SkinnedDistances[0]);
    REQUIRE(rig.ready);
    rig.component = rig.AddSkinned();
    RenderSceneFrame frame;
    REQUIRE(!rig.component.IsNull() && rig.ViewFrame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    rig.connection->Commit(true);
    // 화면 크기로는 LOD 0이지만 최소가 1이다.
    REQUIRE(rig.StaysFor(2));
    CHECK(rig.Lod(rig.component) == MeshMinLod && rig.Users(HeroAsset) == 1);

    REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetForcedLodModel(2).IsOk();
    }));
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    CHECK(rig.StaysFor(3));
    CHECK(rig.Lod(rig.component) == 1 && rig.Users(HeroAsset) == 1);

    // 고정을 풀면 그동안 고른 LOD로 간다.
    REQUIRE(rig.Skinned(rig.component, [](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetForcedLodModel(0).IsOk();
    }));
    REQUIRE(rig.ViewFrame(frame));
    CHECK(rig.Lod(rig.component) == 2);
    rig.connection->Commit(true);
}

// 올리는 중에 컴포넌트를 부수거나 메시를 바꾸거나 연결을 떼면 잡은 것을 모두 놓는다.
TEST(WorldIntegration_SkinnedLodReleasesPreloads) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    rig.resources.waitingLod = 2;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(1));
    REQUIRE(rig.Users(HeroAsset) == 2);

    RenderSceneFrame frame;
    REQUIRE(rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
        SoftObjectRef<SkinnedAsset> villain(rig.allocator);
        return villain.TryAssign(VillainAsset, {}).IsOk() && mesh.SetSkinnedAsset(villain).IsOk() &&
               mesh.ApplyLoadedSkinnedMesh(VillainAsset, rig.lods).IsOk();
    }));
    rig.resources.waitingAsset = HeroAsset;
    for (int32 round = 0; round < 4; ++round) {
        REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    }

    CHECK(rig.Users(HeroAsset) == 0 && rig.Users(VillainAsset) == 1);
    CHECK(rig.Lod(rig.component) == 2);

    rig.resources.waitingLod = 0;
    rig.resources.waitingAsset = VillainAsset;
    REQUIRE(rig.MoveCamera(SkinnedDistances[0]));
    REQUIRE(rig.StaysFor(1));
    REQUIRE(rig.Users(VillainAsset) == 2);
    REQUIRE(rig.world->DestroyComponent(rig.component));
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    }

    CHECK(rig.Users(VillainAsset) == 0 && rig.Users(MaterialAsset) == 0);

    // 연결을 떼어도 놓는다.
    rig.component = rig.AddSkinned(VillainAsset);
    REQUIRE(!rig.component.IsNull());
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    rig.resources.waitingLod = 2;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(1));
    REQUIRE(rig.Users(VillainAsset) == 2);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    // 연결은 다음 프레임에 메시와 머티리얼의 제거를 보내고 놓는다.
    REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    CHECK(rig.Users(VillainAsset) == 0 && rig.Users(MaterialAsset) == 0);
}

// 데이터가 없는 LOD도 실패한 LOD처럼 고르지 않는다.
TEST(WorldIntegration_SkinnedLodKeepsCurrentWhenNextIsEmpty) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    rig.resources.waitingLod = 2;
    rig.resources.waitingLodEmpty = true;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    CHECK(rig.StaysFor(3));
    CHECK(rig.Lod(rig.component) == 0);
}

// 컴포넌트가 Tick하지 않는 동안에는 올린 LOD를 계속 쥔다. 다시 Tick하면 기다리지 않고 바꾼다.
TEST(WorldIntegration_SkinnedLodHoldsPreloadUntilTick) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    const ObjectHandle follower = rig.AddSkinned(VillainAsset);
    REQUIRE(!follower.IsNull());
    REQUIRE(rig.Skinned(follower, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetLeaderPoseComponent(rig.component).IsOk();
    }));
    REQUIRE(rig.Run(3));
    REQUIRE(rig.StaysFor(1));

    rig.ticks = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    CHECK(rig.StaysFor(4));
    CHECK(rig.Lod(rig.component) == 0 && rig.Lod(follower) == 0);
    CHECK(rig.Users(HeroAsset) == 2 && rig.Users(VillainAsset) == 2);
    rig.ticks = true;
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 2 && Changes(frame).removes.Size() == 2 &&
          Changes(frame).skinPoses.Size() == 2);
    REQUIRE(Accept(rig));
    CHECK(rig.Lod(rig.component) == 2 && rig.Lod(follower) == 2);
    REQUIRE(rig.Run(2));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);

    // 다른 LOD를 원해도 알린 LOD를 쥔다. 지금 LOD로 돌아오면 거두고 놓는다.
    rig.ticks = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[0]));
    REQUIRE(rig.StaysFor(2));
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    CHECK(rig.StaysFor(2));
    CHECK(rig.resources.lastMeshKey.lod == 0 && rig.Users(HeroAsset) == 2);
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(1) && Accept(rig));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(VillainAsset) == 1);
    rig.ticks = true;
    CHECK(rig.StaysFor(3));
    CHECK(rig.Lod(rig.component) == 2);
}

// Tick하지 않는 World의 메시는 구한 자세가 없다. 새 LOD를 올린 뒤 Tick 없이 바꾼다.
TEST(WorldIntegration_SkinnedLodFollowsDistanceWithoutTicks) {
    SkinnedLodRig rig;
    rig.ticks = false;
    REQUIRE(rig.ShowSkinned());
    rig.resources.waitingLod = 2;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    CHECK(rig.StaysFor(2));
    CHECK(rig.Lod(rig.component) == 0 && rig.Users(HeroAsset) == 2);
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Switches(frame) && rig.Lod(rig.component) == 2);
    REQUIRE(Accept(rig));
    CHECK(rig.StaysFor(2));

    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Switches(frame) && rig.Lod(rig.component) == 1);
    REQUIRE(Accept(rig));
    REQUIRE(rig.Run(2));
    CHECK(rig.Users(HeroAsset) == 1 && rig.Users(MaterialAsset) == 1);
}

// 기다리는 동안 컴포넌트의 머티리얼이 바뀌면 새 머티리얼을 기다리고 옛것을 놓는다.
TEST(WorldIntegration_SkinnedLodFollowsMaterialWhileWaiting) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    // LOD 2만 slot 1을 쓴다.
    const uint32 slots[] = {0, 1};
    rig.resources.lodSectionSlots[2] = Span<const uint32>(slots, 2);
    const auto assign = [&](AssetId material) noexcept {
        SoftObjectRef<MaterialBase> next(rig.allocator);
        return next.TryAssign(material, {}).IsOk() &&
               rig.Skinned(rig.component, [&next](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.SetMaterial(1, next).IsOk();
               });
    };
    REQUIRE(assign(LightFunctionAsset));
    REQUIRE(rig.Run(2));
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(2));
    REQUIRE(rig.Users(LightFunctionAsset) == 1);

    REQUIRE(assign(BrokenLightFunctionAsset));
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(LightFunctionAsset) == 0 && rig.Users(BrokenLightFunctionAsset) == 1);
    // 옛 머티리얼은 이제 상관없다.
    rig.resources.Ensure(LightFunctionAsset).state = MaterialRenderState::Ready;
    CHECK(rig.StaysFor(2));
    CHECK(rig.Lod(rig.component) == 0);
    rig.resources.Ensure(BrokenLightFunctionAsset).state = MaterialRenderState::Ready;
    CHECK(rig.SwitchesTo(2));
}

// 올리는 중에 바뀐 메시가 같은 번호의 LOD를 그리게 되어도 옛 메시를 놓는다.
TEST(WorldIntegration_SkinnedLodReleasesPreloadOfReplacedMesh) {
    SkinnedLodRig rig;
    REQUIRE(rig.ShowSkinned());
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.SwitchesTo(2));
    REQUIRE(rig.Run(2));
    rig.resources.waitingLod = 0;
    rig.resources.waitingAsset = HeroAsset;
    REQUIRE(rig.MoveCamera(SkinnedDistances[0]));
    REQUIRE(rig.StaysFor(1));
    REQUIRE(rig.Users(HeroAsset) == 2);

    const SharedPtr<const SkinnedMeshShared> single = rig.assets.ReadWithLods(rig.allocator, 1);
    REQUIRE(single);
    REQUIRE(rig.Skinned(rig.component, [&](SkeletalMeshComponent& mesh) noexcept {
        SoftObjectRef<SkinnedAsset> villain(rig.allocator);
        return villain.TryAssign(VillainAsset, {}).IsOk() && mesh.SetSkinnedAsset(villain).IsOk() &&
               mesh.ApplyLoadedSkinnedMesh(VillainAsset, single).IsOk();
    }));
    REQUIRE(rig.Run(4));
    CHECK(rig.Lod(rig.component) == 0);
    CHECK(rig.Users(HeroAsset) == 0 && rig.Users(VillainAsset) == 1);
}

// LOD를 바꾸는 프레임의 어느 할당이 실패해도 다음 프레임들이 LOD를 바꾸고, 잡은 것을 남기지 않는다.
TEST(WorldIntegration_StaticLodRecoversFromAllocationFailure) {
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
        LodRig rig;
        // 처음부터 보이는 메시라 LOD 표와 view 목록도 이 프레임에 처음 할당한다.
        rig.Look(StaticDistances[2]);
        REQUIRE(rig.Begin() && rig.AddStatic());
        failed = rig.FailingFrame(attempt);
        REQUIRE(rig.Run(RecoveryFrames));
        CHECK(rig.Static([](StaticMeshComponent& mesh) noexcept { return mesh.RenderLod() == 2; }));
        CHECK(rig.Users(MeshAsset) == 1 && rig.scene->LivePrimitives() == 1);
    }

    CHECK(attempt > 2 && attempt < MaxFailedAttempts);
}

TEST(WorldIntegration_SkinnedLodRecoversFromAllocationFailure) {
    // 카메라를 옮긴 프레임 뒤, 올리기 시작하는 프레임과 바꾸는 프레임이다.
    for (const int32 before : {0, 1}) {
        uint64 attempt = 1;
        for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
            SkinnedLodRig rig;
            REQUIRE(rig.ShowSkinned() && rig.MoveCamera(SkinnedDistances[2]));
            REQUIRE(rig.StaysFor(before));
            failed = rig.FailingFrame(attempt);
            REQUIRE(rig.Run(RecoveryFrames));
            CHECK(rig.Lod(rig.component) == 2);
            CHECK(rig.Users(HeroAsset) == 1 && rig.Users(MaterialAsset) == 1);
        }

        CHECK(attempt > 2 && attempt < MaxFailedAttempts);
    }
}

// view 목록을 바꾸지 못하면 앞 목록을 그대로 쓴다. 연결을 떼면 비운다.
TEST(WorldIntegration_LodViewsSurviveAllocationFailure) {
    LodRig rig;
    REQUIRE(rig.ShowStatic());
    REQUIRE(rig.scene->LodViews().Size() == 1);
    const Vec3d before = rig.scene->LodViews()[0].origin;
    // 늘어난 자리를 처음 잡게 한다.
    render::ViewDesc many[RenderSceneMaxViewsPerWorld];
    for (uint32 index = 0; index < RenderSceneMaxViewsPerWorld; ++index) {
        rig.Fill(many[index], 0);
        many[index].id = render::ViewId{SlotHandle{index, 1}};
        many[index].cameraLocation = Vec3d(1.0, 2.0, 3.0);
    }

    rig.worldGate.FailOnAttempt(1);
    const Result<void> stored = rig.scene->SetStreamingViews(
        Span<const render::ViewDesc>(many, RenderSceneMaxViewsPerWorld));
    rig.worldGate.DisableFailure();
    CHECK(!stored && stored.Error() == ErrorCode::OutOfMemory);
    REQUIRE(rig.scene->LodViews().Size() == 1);
    CHECK(rig.scene->LodViews()[0].origin == before);

    // 그대로 남긴 view를 다시 그렸으면 새 자리 하나만 있다.
    rig.scene->KeepLodView(many[0].id);
    rig.scene->KeepLodView(many[0].id);
    REQUIRE(rig.scene->SetStreamingViews(Span<const render::ViewDesc>(many, 1)));
    REQUIRE(rig.scene->LodViews().Size() == 1);
    CHECK(rig.scene->LodViews()[0].origin == many[0].cameraLocation);

    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.scene->LodViews().IsEmpty());
}

} // namespace rocks::test
