#pragma once

#include "RenderSceneTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 화면 크기로 메시 LOD를 고르는 시험들이 함께 쓰는 장면이다(Docs/Design/EngineRuntime 30.9절).
namespace rocks::test::mesh_lod_test_support {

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

inline const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

inline bool KeepsInstances(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.IsEmpty() && Changes(frame).removes.IsEmpty() &&
           Changes(frame).meshUpdates.IsEmpty();
}

// 인스턴스 하나를 둔 채 메시만 바꾼다(EngineRuntime 30.9.7절).
inline bool Swaps(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.IsEmpty() && Changes(frame).removes.IsEmpty() &&
           Changes(frame).meshUpdates.Size() == 1;
}

// 인스턴스 하나를 빼고 새로 넣는다.
inline bool Switches(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.Size() == 1 && Changes(frame).removes.Size() == 1 &&
           Changes(frame).meshUpdates.IsEmpty();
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
        view.cameraRotation.yaw = cameraYaws[camera];
        view.horizontalFov = math::Pi<double> * 0.5;
        view.renderSize = IntVec2(1000, 1000);
        view.bufferSize = IntVec2(1000, 1000);
        view.outputSize = IntVec2(1000, 1000);
        view.renderPath = renderPaths[camera];
        view.renderMode = renderMode;
        view.post.dynamicGlobalIlluminationMethod = gi;
        view.radiaVisualization = radiaVisualization;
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
        RenderSceneFrame frame;
        return FailingFrame(attempt, frame);
    }

    // 위와 같고, 보낸 packet을 준다. 만들지 못했으면 비어 있다.
    bool FailingFrame(uint64 attempt, RenderSceneFrame& frame) noexcept {
        failOnAttempt = attempt;
        // 호스트는 만들지 못한 packet도 거부된 것으로 알린다.
        const bool built = ViewFrame(frame);
        connection->Commit(built);
        if (!built) {
            frame = RenderSceneFrame{};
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

    // 바꿀 메시의 준비를 요청하는 프레임 하나를 보내는지다. LOD를 고를 view가 없으면 요청하지
    // 않으므로 아무것도 보내지 않는다. 받는 렌더러가 없어, 요청은 다음 프레임에 실패로 끝난다.
    bool RequestsPrepare() noexcept {
        if (scene->LodViews().IsEmpty()) {
            return true;
        }

        RenderSceneFrame frame;
        const bool requested =
            ViewFrame(frame) && KeepsInstances(frame) && Changes(frame).meshPrepares.Size() == 1;
        connection->Commit(true);
        return requested;
    }

    // 준비를 요청하고, 그다음 프레임에 인스턴스를 둔 채 메시를 lod로 바꾸는지다.
    bool SwitchesTo(uint32 lod) noexcept {
        if (!RequestsPrepare()) {
            return false;
        }

        RenderSceneFrame frame;
        if (!ViewFrame(frame)) {
            return false;
        }

        const bool swapped = Swaps(frame);
        const render::RenderInstanceId swappedId =
            swapped ? Changes(frame).meshUpdates[0].id : render::RenderInstanceId{};
        connection->Commit(true);
        return swapped && scene->FindInstanceLod(swappedId) == lod;
    }

    // 다음 프레임 하나에 옛 인스턴스를 빼고 lod인 새 인스턴스를 넣는지다. 컴포넌트가 렌더 상태를
    // 다시 만들면 이렇게 바뀐다.
    bool RebuildsTo(uint32 lod) noexcept {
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
    // 0도이면 카메라가 원점을 본다(Look). 180도이면 등진다.
    double cameraYaws[MaxCameras] = {};
    render::RenderPath renderPaths[MaxCameras] = {render::RenderPath::ForwardPlus,
                                                  render::RenderPath::ForwardPlus};
    render::RenderMode renderMode = render::RenderMode::Raster;
    render::DynamicGiMethod gi = render::DynamicGiMethod::None;
    render::RadiaVisualization radiaVisualization = render::RadiaVisualization::None;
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

    // 다음 세 프레임에 lod로 바뀌는지다: 렌더러에 준비를 맡긴 프레임, 끝난 것을 보고 컴포넌트에
    // 알린 프레임, 컴포넌트가 바꾼 프레임이다. instances는 함께 바뀌는 메시 수다.
    bool SwitchesTo(int32 lod, usize instances = 1) noexcept {
        RenderSceneFrame frame;
        if (!StaysFor(2) || !ViewFrame(frame)) {
            return false;
        }

        // 행을 둔 채 메시를 바꾸고, 새 LOD의 자세 하나를 같은 packet에 싣는다.
        const render::SceneChangeList& changes = Changes(frame);
        bool switched = changes.adds.IsEmpty() && changes.removes.IsEmpty() &&
                        changes.meshUpdates.Size() == instances && Lod(component) == lod;
        for (const render::RenderInstanceMeshUpdate& update : changes.meshUpdates) {
            usize poses = 0;
            for (const render::RenderSkinPose& pose : changes.skinPoses) {
                poses += pose.id == update.id ? 1u : 0u;
                switched = switched && (pose.id != update.id ||
                                        pose.morphWeights.Size() == static_cast<usize>(lod) + 1);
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

} // namespace rocks::test::mesh_lod_test_support
