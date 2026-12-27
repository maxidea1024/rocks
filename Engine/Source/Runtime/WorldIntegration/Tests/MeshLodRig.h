#pragma once

#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 카메라가 있는 렌더 장면이다(Docs/Design/EngineRuntime 30.9절). 화면 크기로 메시 LOD를 고르는
// 시험과 가상 텍스처의 LOD 목록 시험이 함께 쓴다.
namespace rocks::test::mesh_lod_rig {

using namespace rocks::test::render_scene_test_support;

// 정적 메시의 LOD 문턱이다. 수평 90도인 정사각형 view에서 화면 크기는 반지름 ÷ 거리다.
inline constexpr float StaticSizes[] = {1.0f, 0.5f, 0.25f};
inline constexpr double StaticRadius = 100.0;
// LOD 0·1·2를 고르는 거리다. 스킨 시험 메시(반지름 √3000, 문턱 1·0.5·0.25, hysteresis 0.05)에도
// 맞다. LOD 1의 거리에서는 LOD 2에서 돌아올 때도 LOD 1이다.
inline constexpr double StaticDistances[] = {100.0, 300.0, 5000.0};

inline constexpr double FrameSeconds = 1.0 / 60.0;

inline const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

inline bool KeepsInstances(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.IsEmpty() && Changes(frame).removes.IsEmpty();
}

inline bool Switches(const RenderSceneFrame& frame) noexcept {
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

} // namespace rocks::test::mesh_lod_rig
