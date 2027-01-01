#pragma once

#include "PolyteSceneBench.h"
#include "RendererTestInstances.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <Task/WorkerScheduler.h>

// 가상 그림자가 물체의 바뀜을 찾는 상태의 시험이 함께 쓰는 장면이다(Docs/Design/VirtualShadows
// 9.1절, 13.3절).
namespace rocks::virtual_shadow_scene_state_test {

using namespace rocks::render;
using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::PlainInstanceFlags;

// 상자가 [low, high]를 감싸는가다. 여유는 시험이 따로 구한 상자의 반올림이다.
inline bool Covers(const VirtualShadowChange& change, const Vec3d& low,
                   const Vec3d& high) noexcept {
    constexpr double Slack = 1.0e-3;
    const Vec3d extent(static_cast<double>(change.extent.x), static_cast<double>(change.extent.y),
                       static_cast<double>(change.extent.z));
    const Vec3d from = change.center - extent;
    const Vec3d to = change.center + extent;
    return from.x <= low.x + Slack && from.y <= low.y + Slack && from.z <= low.z + Slack &&
           to.x >= high.x - Slack && to.y >= high.y - Slack && to.z >= high.z - Slack;
}

// 장면 하나와 그 상태다. Update는 렌더러처럼 그림자를 드리우는 행을 모아 넘긴다.
struct StateBench {
    explicit StateBench(uint32 growthRows = GpuSceneGrowthRows)
        : scene(growthRows), scheduler(scene.allocator), state(scene.allocator),
          rows(scene.allocator), screens(scene.allocator), readers(scene.allocator),
          idle(scene.allocator) {
    }

    // 원점에서 x로 떨어진 카메라를 가진 화면을 더한다.
    bool AddScreen(double x) noexcept {
        if (!screens.TryEmplaceBack(scene.allocator)) {
            return false;
        }

        screens.Last().view.projection = ViewProjection::Perspective;
        screens.Last().view.cameraLocation = Vec3d(x, 0.0, 0.0);
        return true;
    }

    Result<void> TryUpdate(VirtualShadowSceneState& target) noexcept {
        rows.Clear();
        for (uint32 row = 0; row < scene.scene.RowCount(); ++row) {
            if (scene.scene.IsRowAlive(row) &&
                (scene.scene.Flags(row) & RenderInstanceCastShadow) != 0 &&
                scene.scene.HasInstances(row) && !rows.TryPushBack(row)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        const PolyteRowSource polyte(scene.scene, scene.gpu, scene.meshes, scene.polyte);
        Array<VirtualShadowStateView> views(scene.allocator);
        for (const uint32 reader : readers) {
            if (!views.TryPushBack(
                    VirtualShadowStateView{KeyOf(reader), &screens[reader], shifts[reader]})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        VirtualShadowStateInputs inputs;
        inputs.scene = &scene.scene;
        inputs.polyte = &polyte;
        inputs.casterRows = rows.View();
        inputs.views = views.View();
        inputs.idleViews = idle.View();
        inputs.screens = screens.View();
        inputs.materials = &scene.materials.table;
        inputs.scheduler = &scheduler;
        return target.Update(inputs);
    }

    bool Update() noexcept {
        return TryUpdate(state).IsOk();
    }

    // 장면이 그대로인 갱신을 count번 한다. 마지막의 상자가 남는다.
    bool Rest(uint32 count) noexcept {
        for (uint32 step = 0; step < count; ++step) {
            if (!scene.Apply() || !Update()) {
                return false;
            }
        }

        return true;
    }

    static uint64 KeyOf(uint32 screen) noexcept {
        return 100 + screen;
    }

    bool Move(uint32 row, const Mat4d& localToWorld, uint32 generation = 1) noexcept {
        RenderInstanceTransform moved;
        moved.id = renderer_test::InstanceId(row, generation);
        moved.localToWorld = localToWorld;
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        return scene.Apply(changes);
    }

    bool SetFlags(uint32 row, uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{renderer_test::InstanceId(row), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return scene.Apply(changes);
    }

    // 물체 하나를 캐시 방식을 정해 더한다. 원점에서 y로 (1000 × row)만큼 떨어져 있다.
    bool AddWith(uint32 row, RenderShadowCacheBehavior behavior, RenderMaterialId material,
                 uint32 flags = PlainInstanceFlags, double offsetDistance = 0.0) noexcept {
        RenderInstanceAdd add = renderer_test::InstanceAddOf(
            row, renderer_test::TranslationOf(0.0, 1000.0 * row), flags);
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        add.desc.shadowCacheBehavior = behavior;
        add.desc.worldPositionOffsetDisableDistance = offsetDistance;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return scene.Apply(changes);
    }

    // 자리마다 x로 500 떨어진 묶음을 캐시 방식을 정해 더한다. material이 null이면 보통
    // 머티리얼이다.
    bool AddGroupWith(uint32 row, RenderShadowCacheBehavior behavior,
                      const RenderInstanceGroupValues& values,
                      const RenderMaterialId* material = nullptr,
                      double offsetDistance = 0.0) noexcept {
        RenderInstanceAdd add =
            renderer_test::GroupAddOf(row, renderer_test::TranslationOf(0.0, 1000.0 * row));
        add.desc.shadowCacheBehavior = behavior;
        add.desc.worldPositionOffsetDisableDistance = offsetDistance;
        if (material != nullptr) {
            add.desc.sectionMaterials = Span<const RenderMaterialId>(material, 1);
        }

        const RenderInstanceGroupUpdate update = renderer_test::AllSlots(
            renderer_test::InstanceId(row), values,
            renderer_test::MakeLinePayload(scene.allocator, values.slotCount, 500.0));
        return scene.Apply(renderer_test::GroupChanges(update, &add));
    }

    // 상자가 count개이고 모두 정적 층에 닿는가(touchesStatic)가 같은가다.
    bool HasChanges(usize count, bool touchesStatic) const noexcept {
        for (const VirtualShadowChange& change : state.Changes()) {
            if (change.touchesStatic != touchesStatic) {
                return false;
            }
        }

        return state.Changes().Size() == count;
    }

    PolyteSceneBench scene;
    WorkerScheduler scheduler;
    VirtualShadowSceneState state;
    Array<uint32> rows;
    Array<RenderViewResult> screens;
    // 읽는 화면(screens의 번호)과 쉬는 화면의 key다.
    Array<uint32> readers;
    Array<uint64> idle;
    // 화면마다 WPO를 끄는 단계의 값이다.
    int32 shifts[4] = {VirtualShadowNoDirectionalShift, VirtualShadowNoDirectionalShift,
                       VirtualShadowNoDirectionalShift, VirtualShadowNoDirectionalShift};
};

} // namespace rocks::virtual_shadow_scene_state_test
