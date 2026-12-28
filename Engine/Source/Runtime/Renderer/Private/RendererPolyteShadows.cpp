#include <Renderer/RendererGpu.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteShadowView.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneGpuFrame.h>

// Polyte 그림자의 목록이다(Docs/Design/Polyte 5.8.2절). 그림자 묶음마다 그림자 view들의 cluster를
// 한 번에 고른다. 그리는 것은 RendererPolyteListPass.cpp다.
namespace rocks::render {

Result<void> RendererGpu::PreparePolyteShadows(const SceneGpuFrame& frame,
                                               const ShadowFrame& shadows, uint32 groupIndex,
                                               Span<const ShadowCacheMode> modes,
                                               const PolyteSceneBuffers& scene,
                                               PolyteShadowPlan& plan) noexcept {
    const ShadowViewGroup& group = shadows.groups[groupIndex];
    for (Array<uint32>* const listViews : {&plan.atlasViews, &plan.cacheViews}) {
        if (auto resized = listViews->TryResize(group.shadowCount); !resized) {
            return resized;
        }

        for (uint32& view : *listViews) {
            view = NoPolyteListView;
        }
    }

    Array<PolyteCullView> views(*allocator_);
    Array<PolyteCullCandidate> candidates(*allocator_);
    // 물체가 있으면 view 하나를 만들고 그 번호를 out에 적는다.
    const auto addView = [&](const ShadowViewSetup& setup, Span<const uint32> casters,
                             uint32& out) noexcept -> Result<void> {
        if (casters.IsEmpty()) {
            return Result<void>::Success();
        }

        const uint32 view = static_cast<uint32>(views.Size());
        // 거리는 보통 메시의 그림자와 같은 화면에서 잰다.
        const Span<const RenderViewResult> cameras =
            ShadowInstanceDistanceViews(ShadowDistanceViews(renderer_->Views(), group, setup));
        if (auto pushed = views.TryPushBack(PolyteShadowViewOf(setup, cameras)); !pushed) {
            return pushed;
        }

        for (const uint32 caster : casters) {
            if (auto pushed = candidates.TryPushBack(PolyteCullCandidate{caster, view}); !pushed) {
                return pushed;
            }
        }

        out = view;
        return Result<void>::Success();
    };
    for (uint32 index = 0; index < group.shadowCount; ++index) {
        const uint32 shadow = group.firstShadow + index;
        const ShadowViewSetup& setup = shadows.views[shadow];
        const ShadowViewBatches& range = shadows.ranges[shadow];
        if (!setup.placed || range.polyteCount == 0) {
            continue;
        }

        const Span<const uint32> casters =
            shadows.polyteCasters.View().Slice(range.polyteOffset, range.polyteCount);
        const ShadowCacheMode mode = modes.IsEmpty() ? ShadowCacheMode::Uncached : modes[shadow];
        // 캐시를 쓰는 view의 정적 몫은 캐시를 다시 그릴 때만 그린다.
        const uint32 skipped = mode == ShadowCacheMode::Uncached ? 0u : range.polyteStaticCount;
        if (mode == ShadowCacheMode::Refresh) {
            if (auto added = addView(setup, casters.Left(skipped), plan.cacheViews[index]);
                !added) {
                return added;
            }
        }

        if (auto added = addView(setup, casters.Slice(skipped, casters.Size() - skipped),
                                 plan.atlasViews[index]);
            !added) {
            return added;
        }

        if (plan.cacheViews[index] == NoPolyteListView &&
            plan.atlasViews[index] == NoPolyteListView) {
            continue;
        }

        if (auto assigned = AssignPolyteListColumns(
                frame.device, PolyteListPass::Shadow,
                shadows.polyteBins.View().Slice(range.polyteBinOffset, range.polyteBinCount),
                plan.clusters);
            !assigned) {
            return assigned;
        }
    }

    if (views.IsEmpty()) {
        return Result<void>::Success();
    }

    PolyteListInputs inputs;
    inputs.meshes = polyte_.Binding();
    inputs.scene = scene.instances;
    inputs.skin = scene.skin;
    inputs.instanceGroups = scene.instanceGroups;
    inputs.instanceCustomData = scene.instanceCustomData;
    inputs.sections = scene.sections;
    inputs.candidates = candidates.View();
    inputs.views = views.View();
    inputs.binColumns = plan.clusters.binColumns.View();
    inputs.columns = plan.clusters.columns;
    inputs.displaced = plan.clusters.displaced.View();
    inputs.isShadow = true;
    // 묶음 0만 캐시를 쓴다. 넘친 결과가 캐시에 남지 않게 그 카운터를 꼭 읽는다.
    inputs.mustCount = !modes.IsEmpty();
    auto lists = polyteShadowLists_.AddLists(
        frame, PolyteShadowSettingsOf(renderer_->Polyte().Settings(), renderer_->ShadowConfig()),
        inputs);
    if (!lists) {
        return Result<void>::Failure(lists.Error());
    }

    plan.clusters.lists = lists.Value();
    return Result<void>::Success();
}

} // namespace rocks::render
