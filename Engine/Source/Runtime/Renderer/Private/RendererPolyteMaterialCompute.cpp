#include <Renderer/RendererGpu.h>

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <RenderBase/ComputePipelineState.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>

#include "PolyteBinDraws.h"
#include "PolyteComputeDraws.h"
#include "RadiaLightingPasses.h"

// 표면을 미는 머티리얼을 compute로 visibility buffer에 그리는 pass다(Docs/Design/Polyte 13.4절, UE
// NaniteCullRaster.cpp의 소프트웨어 래스터 bin과 patch 래스터).
namespace rocks::render {

namespace polyte_material_compute {

TraceScopeName ClustersPassName("Renderer.PolyteMaterialCompute.Clusters");
TraceScopeName PatchesPassName("Renderer.PolyteMaterialCompute.Patches");

} // namespace polyte_material_compute

const char* RendererGpu::PreparePolyteComputePasses(const RenderMaterial& found,
                                                    uint32 textureCount,
                                                    MaterialGpu& target) noexcept {
    // 묶음이 갖춰졌는지는 MaterialHasPolytePasses가 이미 보았다. 장치나 형식이 wave 32를 고정하지
    // 못하면 하드웨어로 그린다(PolyteViewGpu와 PolyteListGpu가 같은 것을 보고 고른다).
    const auto open = [&](const shader::ShaderTypeName& type,
                          const shader::ShaderParameterLayout& layout, MaterialPassShaders& out,
                          bool& ready) noexcept {
        ready = false;
        auto entry =
            project_->FindMaterialEntry(found.bundleId, type.hash, PolyteVertexInputName.hash);
        if (!entry || !project_->EntryFeaturesSupported(entry.Value())) {
            return true;
        }

        ready = OpenMaterialComputePass(*project_, entry.Value(), {}, textureCount, out, &layout)
                    .IsOk();
        return ready;
    };

    const shader::ShaderParameterLayout& screen =
        shader::ShaderParameterLayoutOf<PolyteMaterialComputeParameters>();
    const shader::ShaderParameterLayout& shadow =
        shader::ShaderParameterLayoutOf<PolyteShadowMaterialComputeParameters>();
    bool ready[4] = {};
    const bool opened =
        open(PolyteMaterialRasterClusterComputeType, screen, target.polyteClusterCompute,
             ready[0]) &&
        open(PolyteMaterialRasterPatchComputeType, screen, target.polytePatchCompute, ready[1]) &&
        open(PolyteShadowMaterialClusterComputeType, shadow, target.polyteShadowClusterCompute,
             ready[2]) &&
        open(PolyteShadowMaterialPatchComputeType, shadow, target.polyteShadowPatchCompute,
             ready[3]);
    if (!opened) {
        return "Polyte compute binding maps could not be built";
    }

    target.hasPolyteCompute = ready[0] && ready[1];
    target.hasPolyteShadowCompute = ready[2] && ready[3];
    return nullptr;
}

Result<void> RendererGpu::RecordPolyteComputeBins(
    const SceneGpuFrame& frame, const PolyteComputeBins& list, GraphPassAccesses& accesses,
    ImportedTextures& importedTextures, Span<const polyte_bins::ComputeDraw>& out) noexcept {
    RenderGraph& graph = frame.graph;
    auto draws = graph.Arena().TryNewArray<polyte_bins::ComputeDraw>(list.bins.Size());
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    const bool patches = list.stage == PolyteMaterialRasterStage::Patches;
    DeclareRayMaterialResources(*list.parameters, accesses);
    DeclaredTextures declared(*allocator_);
    usize count = 0;
    for (const PolyteShadingBin& bin : list.bins) {
        const uint32 column = list.isVirtualShadow ? list.binColumns[bin.number] : bin.number;
        if (column == 0 || !IsPolyteDisplaced(bin.key.material)) {
            continue;
        }

        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
        MaterialGpu* const material = PrepareMaterial(frame.device, bin.key.material);
        auto bound = Result<const MaterialDraw*>::Failure(ErrorCode::NotFound);
        ComputePipelineRequest request;
        graphics::PipelineHandle pipeline;
        if (material != nullptr && material->polyte.Get() != nullptr) {
            const MaterialGpu& passes = *material->polyte;
            const MaterialPassShaders& shaders =
                list.isVirtualShadow
                    ? (patches ? passes.polyteShadowPatchCompute
                               : passes.polyteShadowClusterCompute)
                    : (patches ? passes.polytePatchCompute : passes.polyteClusterCompute);
            const bool ready =
                list.isVirtualShadow ? passes.hasPolyteShadowCompute : passes.hasPolyteCompute;
            request.set = shaders.computeSet;
            request.computeEntry = shaders.computeEntry;
            auto made = ready ? frame.cache.FindOrCreate(request)
                              : Result<graphics::PipelineHandle>::Failure(ErrorCode::Unsupported);
            bound = made ? RecordMaterialDraw(frame.device, frame.handles, graph, *material,
                                              shaders, accesses, importedTextures, declared)
                         : Result<const MaterialDraw*>::Failure(made.Error());
            if (!bound && !material->recordFailureReported) {
                material->recordFailureReported = true;
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} could not be drawn by Polyte "
                           "compute raster ({Error}); its displaced surfaces are missing",
                           bin.key.material.slot.index, bin.key.material.slot.generation,
                           ErrorCodeName(bound.Error()));
            }

            if (made) {
                pipeline = made.Value();
            }
        }

        if (!bound) {
            if (list.undrawnBins != nullptr) {
                if (auto pushed = list.undrawnBins->TryPushBack(bin.number); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        // cluster 목록의 compute 줄은 하드웨어의 줄들 뒤이고, patch의 줄은 번호 그대로다.
        const uint32 row = patches ? column : list.clusters->computeRows + column;
        polyte_bins::ComputeDraw& draw = draws.Value()[count++];
        draw.material.pipeline = pipeline;
        draw.material.material = bound.Value();
        draw.material.parameters = list.parameters;
        draw.material.draw.texCoordCount = RenderMeshMaxTexCoords;
        draw.material.draw.vertexInputRecord = column;
        draw.material.draw.instanceListOffset = row;
        draw.argumentOffset = PolyteShadingGpu::ArgumentOffset(row);
    }

    out = Span<const polyte_bins::ComputeDraw>(draws.Value().Data(), count);
    return Result<void>::Success();
}

Result<void> RendererGpu::AddPolyteMaterialCompute(const SceneGpuFrame& frame,
                                                   const PolyteMaterialRasterInputs& inputs,
                                                   const PolyteViewOutput& drawn,
                                                   const PolyteMaterialClusterOutput& clusters,
                                                   PolyteMaterialRasterStage stage,
                                                   ImportedTextures& importedTextures) noexcept {
    const bool patches = stage == PolyteMaterialRasterStage::Patches;
    if (clusters.computeRows == 0 || clusters.patches.IsEmpty()) {
        return Result<void>::Success();
    }

    RenderGraph& graph = frame.graph;
    auto* polyte = graph.AllocateParameters<PolyteMaterialComputeParameters>();
    if (polyte == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    PolyteComputeBins list;
    list.stage = stage;
    list.bins = inputs.bins;
    list.clusters = &clusters;
    list.parameters = inputs.parameters;
    Span<const polyte_bins::ComputeDraw> draws;
    if (auto recorded = RecordPolyteComputeBins(frame, list, accesses, importedTextures, draws);
        !recorded) {
        return recorded;
    }

    if (draws.IsEmpty()) {
        return Result<void>::Success();
    }

    radia_lighting::GraphViews views(graph);
    polyte->polytePages.view = inputs.view->meshes->pages;
    polyte->polyteAttachments.view = drawn.culled.attachments;
    polyte->polyteVisibleRead.view = views.Read(drawn.culled.visible);
    polyte->polyteSections.view = inputs.view->sections;
    polyte->polyteViews.view = drawn.culled.views;
    polyte->polyteDisplacement.view = clusters.patches.displacement;
    polyte->polytePatchTable.view = clusters.patches.patchTable;
    polyte->polyteVisibility.view = drawn.visibility.write;
    if (patches) {
        polyte->polytePatchSplitRead.view = views.Read(clusters.patches.patches);
    } else {
        polyte->polyteBinStateRead.view = views.Read(clusters.bins);
        polyte->polytePatchSplit.view = views.Write(clusters.patches.patches);
    }

    if (auto status = views.Status(); !status) {
        return status;
    }

    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<PolyteMaterialComputeParameters>(), polyte, nullptr);
        !collected) {
        return collected;
    }

    const GraphBuffer arguments = patches ? clusters.patches.rowArguments : clusters.arguments;
    accesses.Buffer(arguments, graphics::ResourceAccess::IndirectArgs);
    const polyte_bins::ComputePassRecord<PolyteMaterialComputeParameters> record{
        draws, *inputs.bindings, polyte, arguments, "material"};
    auto added = graph.AddPass(
        patches ? polyte_material_compute::PatchesPassName
                : polyte_material_compute::ClustersPassName,
        GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { (void)polyte_bins::Execute(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
