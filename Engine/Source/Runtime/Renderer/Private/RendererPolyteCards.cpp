#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteShadowView.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneGpuFrame.h>

// Radia 카드의 캡처를 Polyte로 그린다(Docs/Design/Polyte 5.8.4절). 페이지 하나가 view 하나이고
// 그리는 pass는 RendererPolyteListPass.cpp다.
namespace rocks::render {

Result<void> RendererGpu::AddPolyteCards(const SceneGpuFrame& frame,
                                         Span<const PolyteCardPage> pages,
                                         PolyteListPassInputs targets,
                                         const PolyteSceneBuffers& scene,
                                         GraphPassAccesses& accesses,
                                         Array<ImportedTexture>& importedTextures) noexcept {
    if (pages.IsEmpty()) {
        return Result<void>::Success();
    }

    PolyteListPlan plan(*allocator_);
    Array<PolyteCullView> views(*allocator_);
    Array<PolyteCullCandidate> candidates(*allocator_);
    Array<PolyteListTile> tiles(*allocator_);
    for (const PolyteCardPage& page : pages) {
        const uint32 view = static_cast<uint32>(views.Size());
        PolyteListTile tile = page.tile;
        tile.listView = view;
        if (!views.TryPushBack(page.view) || !tiles.TryPushBack(tile) ||
            !candidates.TryPushBack(PolyteCullCandidate{page.gpuRow, view})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto assigned = AssignPolyteListColumns(frame.device, PolyteListPass::RadiaCard,
                                                    page.tile.bins, plan);
            !assigned) {
            return assigned;
        }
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
    inputs.binColumns = plan.binColumns.View();
    inputs.columns = plan.columns;
    inputs.everyBin = true;
    // 카드는 다시 찍을 때까지 남는다.
    inputs.mustCount = true;
    auto lists = polyteCardLists_.AddLists(
        frame, PolyteCardSettingsOf(renderer_->Polyte().Settings()), inputs);
    if (!lists) {
        return Result<void>::Failure(lists.Error());
    }

    plan.lists = lists.Value();
    targets.pass = PolyteListPass::RadiaCard;
    targets.sections = scene.sections;
    targets.plan = &plan;
    targets.tiles = tiles.View();
    return AddPolyteListPass(frame, targets, accesses, importedTextures);
}

} // namespace rocks::render
