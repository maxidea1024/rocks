#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>

#include "PolyteBinDraws.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_material_raster {

TraceScopeName PassName("Renderer.PolyteMaterialRaster");
// 머티리얼 기능마다의 몫이다. 지형의 변위와 식생의 바람 가운데 어느 쪽이 비싼지 가른다.
polyte_bins::DrawKindScopes KindScopes{{TraceScopeName("Renderer.PolyteMaterialRaster.Displaced"),
                                        TraceScopeName("Renderer.PolyteMaterialRaster.WorldOffset"),
                                        TraceScopeName("Renderer.PolyteMaterialRaster.Masked"),
                                        TraceScopeName("Renderer.PolyteMaterialRaster.Other")}};

// 장면 깊이로 시험만 하고 visibility buffer에 남긴다. 버리는 쪽은 섹션마다 PS가 정한다.
graphics::PipelineDesc StateOf(graphics::PixelFormat depthFormat) noexcept {
    graphics::PipelineDesc state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.colorTargetCount = 0;
    state.colorFormats[0] = graphics::PixelFormat::Unknown;
    state.depthFormat = depthFormat;
    state.depthStencil.depthTest = true;
    state.depthStencil.depthWrite = false;
    state.depthStencil.depthCompare = graphics::CompareFunction::GreaterEqual;
    state.raster.cullMode = graphics::CullMode::None;
    state.sampleCount = 1;
    state.drawConstantBytes = sizeof(MeshDrawConstants);
    state.bindings = PolyteMeshPassBindingNames();
    return state;
}

} // namespace polyte_material_raster

bool RendererGpu::NeedsPolyteMaterialRaster(graphics::Device& device,
                                            Span<const PolyteShadingBin> bins) noexcept {
    for (const PolyteShadingBin& bin : bins) {
        const MaterialGpu* const material = PrepareMaterial(device, bin.key.material);
        if (material != nullptr && material->polyte.Get() != nullptr &&
            material->polyte->hasDepth) {
            return true;
        }
    }

    return false;
}

bool RendererGpu::IsPolyteDisplaced(RenderMaterialId id) const noexcept {
    const RenderMaterial* const material = renderer_->Materials().Find(id);
    return material != nullptr && material->traits.usesDisplacement;
}

Result<void>
RendererGpu::AppendPolyteDisplacedColumn(RenderMaterialId id, uint32 column,
                                         Array<PolyteDisplacedColumn>& out) const noexcept {
    if (!IsPolyteDisplaced(id)) {
        return Result<void>::Success();
    }

    return out.TryPushBack(
        PolyteDisplacedColumn{column, renderer_->Materials().Find(id)->displacement});
}

Result<void> RendererGpu::AddPolyteMaterialRaster(const SceneGpuFrame& frame,
                                                  const PolyteMaterialRasterInputs& inputs,
                                                  const PolyteViewOutput& drawn,
                                                  const PolyteMaterialClusterOutput& clusters,
                                                  GraphPassAccesses& accesses,
                                                  ImportedTextures& importedTextures) noexcept {
    RenderGraph& graph = frame.graph;
    auto draws = graph.Arena().TryNewArray<polyte_bins::Draw>(inputs.bins.Size());
    auto* polyte = graph.AllocateParameters<PolyteMaterialRasterParameters>();
    if (!draws || polyte == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto state =
        frame.cache.AddState(polyte_material_raster::StateOf(inputs.view->depth.format));
    DeclaredTextures declared(*allocator_);
    usize drawCount = 0;
    for (const PolyteShadingBin& bin : inputs.bins) {
        // 변위는 AddPolyteMaterialCompute가 그린다.
        const bool displaced = IsPolyteDisplaced(bin.key.material);
        if (displaced && clusters.computeRows != 0) {
            continue;
        }

        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
        MaterialGpu* const material = PrepareMaterial(frame.device, bin.key.material);
        if (material == nullptr || material->polyte.Get() == nullptr ||
            !material->polyte->hasDepth) {
            continue;
        }

        if (RecordPolyteBinDraw(frame, bin, *material, material->polyte->depth, state, accesses,
                                importedTextures, declared, draws.Value()[drawCount])) {
            draws.Value()[drawCount].displaced = displaced;
            ++drawCount;
        }
    }

    if (drawCount == 0) {
        return Result<void>::Success();
    }

    radia_lighting::GraphViews views(graph);
    polyte->polytePages.view = inputs.view->meshes->pages;
    polyte->polyteAttachments.view = drawn.culled.attachments;
    polyte->polyteVisibleRead.view = views.Read(drawn.culled.visible);
    polyte->polyteBinStateRead.view = views.Read(clusters.bins);
    polyte->polyteSections.view = inputs.view->sections;
    polyte->polyteVisibility.view = drawn.visibility.write;
    if (!clusters.displaced.IsEmpty()) {
        polyte->polyteTessellationRead.view = views.Read(clusters.displaced.tessellation);
        polyte->polyteDisplacement.view = clusters.displaced.displacement;
        polyte->polytePatchTable.view = clusters.displaced.patchTable;
        accesses.Buffer(clusters.displaced.arguments, graphics::ResourceAccess::IndirectArgs);
    }

    if (auto status = views.Status(); !status) {
        return status;
    }

    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteMaterialRasterParameters>(), polyte, nullptr);
        !collected) {
        return collected;
    }

    GraphDepthTarget depth;
    depth.texture = inputs.view->depth.texture;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    accesses.DepthTarget(depth).Buffer(clusters.arguments, graphics::ResourceAccess::IndirectArgs);
    polyte_bins::PassRecord<PolyteMaterialRasterParameters> record{
        Span<const polyte_bins::Draw>(draws.Value().Data(), drawCount), *inputs.bindings};
    record.parameters = inputs.parameters;
    record.polyte = polyte;
    record.arguments = clusters.arguments;
    record.displacedArguments = clusters.displaced.arguments;
    record.viewport = inputs.viewport;
    record.scissor = inputs.scissor;
    record.passName = "material raster";
    record.scopes = &polyte_material_raster::KindScopes;
    auto added =
        graph.AddPass(polyte_material_raster::PassName, GraphPassKind::Raster, GraphPassFlags::None,
                      accesses, [record](GraphPassContext& context) noexcept {
                          (void)polyte_bins::Execute(context, record);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
