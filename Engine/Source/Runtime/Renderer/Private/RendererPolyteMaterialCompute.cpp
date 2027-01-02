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
#include "RadiaLightingPasses.h"
#include "RayMaterialDispatch.h"

// 표면을 미는 머티리얼을 compute로 visibility buffer에 그리는 pass다(Docs/Design/Polyte 13.4절, UE
// NaniteCullRaster.cpp의 소프트웨어 래스터 bin과 patch 래스터).
namespace rocks::render {

namespace polyte_material_compute {

TraceScopeName ClustersPassName("Renderer.PolyteMaterialCompute.Clusters");
TraceScopeName PatchesPassName("Renderer.PolyteMaterialCompute.Patches");

// bin 하나의 dispatch다(그래프 arena).
struct Dispatch {
    RayMaterialDispatch material;
    uint64 argumentOffset = 0;
};

struct Record {
    Span<const Dispatch> dispatches;
    SharedConstantBindings bindings;
    const PolyteMaterialComputeParameters* polyte = nullptr;
    GraphBuffer arguments;
};

// 묶지 못한 bin은 건너뛰고 pass마다 한 번 알린다.
void Execute(GraphPassContext& pass, const Record& record) noexcept {
    bool reported = false;
    for (const Dispatch& dispatch : record.dispatches) {
        const char* failed = BindRayMaterial(pass, record.bindings, dispatch.material);
        if (failed == nullptr &&
            !pass.SetParameters(*dispatch.material.material->passMap, record.polyte)) {
            failed = "Polyte resources";
        }

        if (failed == nullptr) {
            pass.Commands().DispatchIndirect(pass.Buffer(record.arguments),
                                             dispatch.argumentOffset);
        } else if (!reported) {
            reported = true;
            Log::Error(LogRenderer,
                       "Polyte material compute raster could not bind its {What}; the displaced "
                       "surface is missing this frame",
                       failed);
        }
    }
}

} // namespace polyte_material_compute

const char* RendererGpu::PreparePolyteComputePasses(const RenderMaterial& found,
                                                    uint32 textureCount,
                                                    MaterialGpu& target) noexcept {
    const struct {
        const shader::ShaderTypeName& type;
        MaterialPassShaders& out;
    } passes[] = {{PolyteMaterialRasterClusterComputeType, target.polyteClusterCompute},
                  {PolyteMaterialRasterPatchComputeType, target.polytePatchCompute}};
    for (const auto& pass : passes) {
        auto entry =
            project_->FindMaterialEntry(found.bundleId, pass.type.hash, PolyteVertexInputName.hash);
        // 장치나 형식이 wave 32를 고정하지 못하면 하드웨어로 그린다(PolyteViewGpu가 같은 것을
        // 보고 고른다). 묶음이 갖춰졌는지는 MaterialHasPolytePasses가 이미 보았다.
        if (!entry || !project_->EntryFeaturesSupported(entry.Value())) {
            return nullptr;
        }

        if (!OpenMaterialComputePass(
                *project_, entry.Value(), {}, textureCount, pass.out,
                &shader::ShaderParameterLayoutOf<PolyteMaterialComputeParameters>())) {
            return "Polyte compute binding maps could not be built";
        }
    }

    target.hasPolyteCompute = true;
    return nullptr;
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
    auto dispatches =
        graph.Arena().TryNewArray<polyte_material_compute::Dispatch>(inputs.bins.Size());
    auto* polyte = graph.AllocateParameters<PolyteMaterialComputeParameters>();
    if (!dispatches || polyte == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    DeclareRayMaterialResources(*inputs.parameters, accesses);
    DeclaredTextures declared(*allocator_);
    usize count = 0;
    for (const PolyteShadingBin& bin : inputs.bins) {
        if (!IsPolyteDisplaced(bin.key.material)) {
            continue;
        }

        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
        MaterialGpu* const material = PrepareMaterial(frame.device, bin.key.material);
        if (material == nullptr || material->polyte.Get() == nullptr) {
            continue;
        }

        const MaterialGpu& passes = *material->polyte;
        const MaterialPassShaders& shaders =
            patches ? passes.polytePatchCompute : passes.polyteClusterCompute;
        ComputePipelineRequest request;
        request.set = shaders.computeSet;
        request.computeEntry = shaders.computeEntry;
        auto pipeline = passes.hasPolyteCompute
                            ? frame.cache.FindOrCreate(request)
                            : Result<graphics::PipelineHandle>::Failure(ErrorCode::Unsupported);
        auto bound = pipeline ? RecordMaterialDraw(frame.device, frame.handles, graph, *material,
                                                   shaders, accesses, importedTextures, declared)
                              : Result<const MaterialDraw*>::Failure(pipeline.Error());
        if (!bound) {
            if (!material->recordFailureReported) {
                material->recordFailureReported = true;
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} could not be drawn by Polyte "
                           "compute raster ({Error}); its displaced surfaces are missing",
                           bin.key.material.slot.index, bin.key.material.slot.generation,
                           ErrorCodeName(bound.Error()));
            }

            continue;
        }

        // cluster 목록의 compute 줄은 bin 줄들의 뒤이고, patch의 줄은 bin 번호 그대로다.
        const uint32 row = patches ? bin.number : clusters.computeRows + bin.number;
        polyte_material_compute::Dispatch& dispatch = dispatches.Value()[count++];
        dispatch.material.pipeline = pipeline.Value();
        dispatch.material.material = bound.Value();
        dispatch.material.parameters = inputs.parameters;
        dispatch.material.draw.texCoordCount = RenderMeshMaxTexCoords;
        dispatch.material.draw.vertexInputRecord = bin.number;
        dispatch.material.draw.instanceListOffset = row;
        dispatch.argumentOffset = PolyteShadingGpu::ArgumentOffset(row);
    }

    if (count == 0) {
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
    polyte_material_compute::Record record{
        Span<const polyte_material_compute::Dispatch>(dispatches.Value().Data(), count),
        *inputs.bindings, polyte, arguments};
    auto added = graph.AddPass(patches ? polyte_material_compute::PatchesPassName
                                       : polyte_material_compute::ClustersPassName,
                               GraphPassKind::Compute, GraphPassFlags::None, accesses,
                               [record](GraphPassContext& pass) noexcept {
                                   polyte_material_compute::Execute(pass, record);
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
