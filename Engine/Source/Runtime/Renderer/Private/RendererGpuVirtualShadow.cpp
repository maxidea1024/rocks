#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteVirtualShadowMaterials.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>

#include "PolyteBinDraws.h"
#include "PolyteComputeDraws.h"

// 가상 그림자의 셰이더를 열고 Polyte 물체를 그린다(Docs/Design/VirtualShadows 8장). 보통 메시와
// 화면의 차례는 RendererGpu.cpp의 장면 pass가 한다.
namespace rocks::render {

// 머티리얼이 깊이를 정하는 섹션을 그리는 쪽이다(5.6절). PolyteVirtualShadowGpu가 그리기 pass마다
// 부른다.
class RendererGpu::VirtualShadowMaterials final : public PolyteVirtualShadowMaterials {
public:
    VirtualShadowMaterials(RendererGpu& renderer, Span<const PolyteShadingBin> bins,
                           PolyteListPlan& plan, const MeshPassParameters& parameters,
                           ImportedTextures& importedTextures) noexcept
        : renderer_(renderer), bins_(bins), plan_(plan), parameters_(parameters),
          importedTextures_(importedTextures) {
    }

    Result<Span<const polyte_bins::Draw>>
    RecordDraws(const SceneGpuFrame& frame, const graphics::PipelineDesc& state,
                const PolyteListOutput& lists, GraphPassAccesses& accesses) noexcept override {
        using Out = Result<Span<const polyte_bins::Draw>>;
        const PolyteListBins list{PolyteListPass::Shadow, bins_, plan_.binColumns.View(), &lists, 0,
                                  &plan_.undrawnBins};
        DeclaredTextures declared(*renderer_.allocator_);
        Span<const polyte_bins::Draw> draws;
        if (auto recorded = renderer_.RecordPolyteListBins(frame, list, state, accesses,
                                                           importedTextures_, declared, draws);
            !recorded) {
            return Out::Failure(recorded.Error());
        }

        return Out::Success(draws);
    }

    Result<Span<const polyte_bins::ComputeDraw>>
    RecordComputeDraws(const SceneGpuFrame& frame, PolyteMaterialRasterStage stage,
                       const PolyteListOutput& lists,
                       GraphPassAccesses& accesses) noexcept override {
        using Out = Result<Span<const polyte_bins::ComputeDraw>>;
        const PolyteComputeBins list{stage,
                                     bins_,
                                     &lists.clusters,
                                     &parameters_,
                                     true,
                                     plan_.binColumns.View(),
                                     &plan_.undrawnBins};
        Span<const polyte_bins::ComputeDraw> draws;
        if (auto recorded =
                renderer_.RecordPolyteComputeBins(frame, list, accesses, importedTextures_, draws);
            !recorded) {
            return Out::Failure(recorded.Error());
        }

        return Out::Success(draws);
    }

private:
    RendererGpu& renderer_;
    Span<const PolyteShadingBin> bins_;
    PolyteListPlan& plan_;
    const MeshPassParameters& parameters_;
    ImportedTextures& importedTextures_;
};

void RendererGpu::OpenVirtualShadows(ShaderSet& shaders,
                                     const SharedConstantSlotTable& slots) noexcept {
    virtualShadowsOpen_ = false;
    // 지원하지 않는 형식의 집합에는 없다. 쓰려고 하면 렌더러가 Info를 한 번 낸다.
    if (!shaders.FindEntry(VirtualShadowDepthVertexType.hash, StaticMeshVertexInputName.hash)) {
        return;
    }

    if (auto opened = OpenVirtualShadowDepth(shaders, slots); !opened) {
        Log::Error(LogRenderer,
                   "The virtual shadow shaders could not be opened: {Error}; the shadow atlas is "
                   "used",
                   ErrorCodeName(opened.Error()));
        return;
    }

    virtualShadowsOpen_ = true;
    virtualShadowsReopened_ = true;
}

Result<void> RendererGpu::OpenVirtualShadowDepth(ShaderSet& shaders,
                                                 const SharedConstantSlotTable& slots) noexcept {
    for (uint32 input = 0; input < EditorMeshInputCount; ++input) {
        const shader::VertexInputTypeId vertexInput = EditorMeshInputOf(input);
        if (auto opened =
                OpenPass(shaders, slots, VirtualShadowDepthVertexType, VirtualShadowDepthPixelType,
                         vertexInput, virtualShadowDepthShaders_[input], vertexInput,
                         &shader::ShaderParameterLayoutOf<VirtualShadowDrawParameters>());
            !opened) {
            return opened;
        }
    }

    return virtualShadows_.Open(shaders, slots);
}

Result<void> RendererGpu::AddVirtualShadowPolyte(const SceneGpuFrame& frame,
                                                 const VirtualShadowViewFrame& view,
                                                 const PolyteSceneBuffers& scene, bool materials,
                                                 const MeshPassParameters& parameters,
                                                 ImportedTextures& importedTextures,
                                                 Array<uint32>& undrawnBins) noexcept {
    undrawnBins.Clear();
    if (view.polyteLights.IsEmpty()) {
        return Result<void>::Success();
    }

    PolyteListPlan plan(*allocator_);
    if (materials) {
        if (auto assigned = AssignPolyteListColumns(frame.device, PolyteListPass::Shadow,
                                                    view.polyteBins.View(), plan);
            !assigned) {
            return assigned;
        }
    }

    VirtualShadowMaterials recorder(*this, view.polyteBins.View(), plan, parameters,
                                    importedTextures);
    PolyteVirtualShadowDrawInputs inputs;
    inputs.meshes = polyte_.Binding();
    inputs.scene = scene.instances;
    inputs.skin = scene.skin;
    inputs.instanceGroups = scene.instanceGroups;
    inputs.instanceCustomData = scene.instanceCustomData;
    inputs.sections = scene.sections;
    inputs.binColumns = plan.binColumns.View();
    inputs.columns = plan.columns;
    inputs.displaced = plan.displaced.View();
    if (plan.columns > 1) {
        inputs.materials = &recorder;
        inputs.materialParameters = &parameters;
    }

    if (auto drawn = virtualShadows_.AddPolyte(frame, inputs); !drawn) {
        return drawn;
    }

    plan.undrawnBins.Sort([](uint32 left, uint32 right) noexcept { return left < right; });
    return undrawnBins.TryAppend(plan.undrawnBins.View());
}

} // namespace rocks::render
