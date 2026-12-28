#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/EditorPickPlan.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteListRows.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneGpuFrame.h>

// 장면 view의 custom depth, 집기, 선택을 Polyte로 그린다(Docs/Design/Polyte 5.8.3절). 그리는 pass는
// RendererPolyteListPass.cpp다.
namespace rocks::render {

Result<void> RendererGpu::PreparePolyteViewLists(const SceneGpuFrame& frame,
                                                 const RenderViewResult& view,
                                                 const PolyteSceneBuffers& scene,
                                                 PolyteListPlan& plan) noexcept {
    const PolyteListRows& rows = view.polyteLists;
    if (rows.views.IsEmpty()) {
        return Result<void>::Success();
    }

    const Vec3d direction = ViewForwardOf(view.view);
    const shader::ShaderFloat3 forward{static_cast<float>(direction.x),
                                       static_cast<float>(direction.y),
                                       static_cast<float>(direction.z)};
    ViewConstants customDepth;
    MakeCustomDepthViewConstants(view.view, view.constants, customDepth);
    PolyteCullView customDepthView = MakePolyteCullView(customDepth, forward, view.view.renderSize);
    customDepthView.raster = PolyteRasterMode::Hardware;
    Array<PolyteCullView> views(*allocator_);
    for (const PolyteListView& list : rows.views) {
        PolyteCullView cullView = customDepthView;
        if (list.use != PolyteListUse::CustomDepth) {
            cullView =
                MakePolyteCullView(view.editorConstants, forward, EditorPickOutputSize(view.view));
            cullView.raster = PolyteRasterMode::Hardware;
        }

        if (auto pushed = views.TryPushBack(cullView); !pushed) {
            return pushed;
        }

        // 세 pass의 머티리얼 셰이더는 늘 같이 있다.
        if (auto assigned = AssignPolyteListColumns(frame.device, PolyteListPass::CustomDepth,
                                                    rows.BinsOf(list), plan);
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
    inputs.candidates = rows.candidates.View();
    inputs.views = views.View();
    inputs.binColumns = plan.binColumns.View();
    inputs.columns = plan.columns;
    inputs.displaced = plan.displaced.View();
    auto lists = polyteViewLists_.AddLists(frame, renderer_->Polyte().Settings(), inputs);
    if (!lists) {
        return Result<void>::Failure(lists.Error());
    }

    plan.lists = lists.Value();
    return Result<void>::Success();
}

Result<void> RendererGpu::AddPolyteViewList(const SceneGpuFrame& frame, const PolyteListRows& rows,
                                            const PolyteListPlan& plan,
                                            const PolyteViewListInputs& inputs,
                                            GraphPassAccesses& accesses,
                                            Array<ImportedTexture>& importedTextures) noexcept {
    // bindings는 그래프가 실행할 때까지 살아야 한다.
    auto bindings = frame.graph.Arena().TryNew<SharedConstantBindings>(*inputs.bindings);
    if (!bindings) {
        return Result<void>::Failure(bindings.Error());
    }

    Array<PolyteListTile> tiles(*allocator_);
    for (usize index = 0; index < rows.views.Size(); ++index) {
        const PolyteListView& view = rows.views[index];
        if (view.use != inputs.use) {
            continue;
        }

        PolyteListTile tile;
        tile.listView = static_cast<uint32>(index);
        tile.bins = rows.BinsOf(view);
        tile.bindings = bindings.Value();
        tile.viewport = inputs.viewport;
        tile.scissor = inputs.scissor;
        tile.customStencil = CustomDepthStencil{inputs.writesStencil, view.stencilMask};
        tile.stencilReference = view.stencilValue;
        if (auto pushed = tiles.TryPushBack(tile); !pushed) {
            return pushed;
        }
    }

    PolyteListPassInputs pass;
    pass.pass = inputs.use == PolyteListUse::HitProxy          ? PolyteListPass::HitProxy
                : inputs.use == PolyteListUse::EditorSelection ? PolyteListPass::EditorSelection
                                                               : PolyteListPass::CustomDepth;
    pass.plan = &plan;
    pass.tiles = tiles.View();
    const GraphTexture colors[] = {inputs.color, inputs.section};
    const usize colorCount = inputs.color.IsNull() ? 0 : inputs.section.IsNull() ? 1 : 2;
    pass.colors = Span<const GraphTexture>(colors, colorCount);
    pass.depth = inputs.depth;
    pass.parameters = inputs.parameters;
    pass.sections = inputs.sections;
    return AddPolyteListPass(frame, pass, accesses, importedTextures);
}

} // namespace rocks::render
