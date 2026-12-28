#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "PolyteBinDraws.h"
#include "RendererMaterialDraw.h"

namespace rocks::render {

namespace polyte_base_pass {

TraceScopeName PassName("Renderer.BasePass.Polyte");

} // namespace polyte_base_pass

const char* RendererGpu::PreparePolytePasses(graphics::Device& device, const RenderMaterial& found,
                                             uint32 textureCount, uint32 renderPaths,
                                             MaterialGpu& target) noexcept {
    const uint64 input = PolyteVertexInputName.hash;
    const auto open = [&](const shader::ShaderTypeName& vertexType,
                          const shader::ShaderTypeName& pixelType,
                          const shader::ShaderParameterLayout& polyte, MaterialPassShaders& out,
                          uint32 pixelPermutation = 0) noexcept -> const char* {
        auto vertex = project_->FindMaterialEntry(found.bundleId, vertexType.hash, input);
        auto pixel =
            project_->FindMaterialEntry(found.bundleId, pixelType.hash, input, pixelPermutation);
        if (!vertex || !pixel) {
            return "Polyte shaders are missing from the project shader set";
        }

        const bool opened = OpenMaterialPass(*project_, vertex.Value(), *project_, pixel.Value(),
                                             textureCount, out, &polyte)
                                .IsOk();
        return opened ? nullptr : "Polyte binding maps could not be built";
    };
    const shader::ShaderParameterLayout& surface =
        shader::ShaderParameterLayoutOf<PolyteSurfaceParameters>();
    // 깊이를 정하는 머티리얼은 스스로 래스터한다(5.7절).
    if (DepthPassVertexNeeded(found.traits)) {
        if (const char* reason = open(
                PolyteMaterialRasterVertexType, PolyteMaterialRasterPixelType,
                shader::ShaderParameterLayoutOf<PolyteMaterialRasterParameters>(), target.depth)) {
            return reason;
        }

        target.hasDepth = true;
        // 5.8.3절
        const shader::ShaderParameterLayout& lists =
            shader::ShaderParameterLayoutOf<PolyteClusterListParameters>();
        const struct {
            const shader::ShaderTypeName& pixel;
            MaterialPassShaders& out;
        } passes[] = {{PolyteViewDepthMaterialPixelType, target.polyteCustomDepth},
                      {PolyteHitProxyMaterialPixelType, target.hitProxy},
                      {PolyteEditorSelectionMaterialPixelType, target.editorSelection}};
        for (const auto& pass : passes) {
            if (const char* reason =
                    open(PolyteViewDepthMaterialVertexType, pass.pixel, lists, pass.out)) {
                return reason;
            }
        }

        target.hasHitProxy = true;
    }

    // 5.8.2절
    if (PolyteMaterialShadowNeeded(found.traits)) {
        if (const char* reason = open(
                PolyteShadowMaterialVertexType, PolyteShadowMaterialPixelType,
                shader::ShaderParameterLayoutOf<PolyteClusterListParameters>(), target.shadow)) {
            return reason;
        }

        target.hasShadow = true;
    }

    // 6.1.2절
    if (PolyteMaterialVelocityNeeded(found.traits)) {
        if (const char* reason = open(VelocityMaterialVertexType, VelocityMaterialPixelType,
                                      surface, target.velocity)) {
            return reason;
        }

        target.hasVelocity = true;
    }

    // 가상 텍스처의 피드백을 적는 퍼뮤테이션이다(VirtualTexture 7.8절).
    const shader::ShaderFormatFacts& facts = project_->Library().Facts();
    const bool feedback = UsesVirtualTextureFeedback(device, found.traits, 0);
    // 5.8.4절
    if (const char* reason = open(PolyteRadiaCardVertexType, PolyteRadiaCardPixelType,
                                  shader::ShaderParameterLayoutOf<PolyteClusterListParameters>(),
                                  target.radia, VirtualTextureFeedbackPermutation(feedback))) {
        return reason;
    }

    target.hasRadia = true;
    // 두 저장의 조건은 보통 메시의 것과 같다(PrepareMaterial).
    if ((renderPaths & shader::ShaderRenderPathDeferredLayered) != 0 &&
        device.Caps().features.pixelStores) {
        const bool layeredFeedback =
            UsesVirtualTextureFeedback(device, found.traits, LayeredStorageImages);
        if (const char* reason =
                open(LayeredGBufferVertexType, LayeredGBufferPixelType, surface,
                     target.layeredGBuffer, VirtualTextureFeedbackPermutation(layeredFeedback))) {
            return reason;
        }
    }

    if ((renderPaths & shader::ShaderRenderPathDeferred) != 0) {
        target.gbufferUnsupported = !GBufferPassFitsFormat(found.traits, facts);
        if (!target.gbufferUnsupported) {
            return open(GBufferVertexType, GBufferPixelType, surface, target.gbuffer,
                        StaticLightingFeedbackPermutation(StaticLightingPolicy::None, feedback));
        }
    }

    return nullptr;
}

bool RendererGpu::RecordPolyteBinDraw(const SceneGpuFrame& frame, const PolyteShadingBin& bin,
                                      MaterialGpu& material, const MaterialPassShaders& shaders,
                                      const graphics::PipelineDesc& state,
                                      GraphPassAccesses& accesses,
                                      Array<ImportedTexture>& importedTextures,
                                      Array<GraphTexture>& declared,
                                      polyte_bins::Draw& out) noexcept {
    GraphicsPipelineRequest request;
    request.set = shaders.vertexSet;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelSet = shaders.pixelSet;
    request.pixelEntry = shaders.pixelEntry;
    request.state = state;
    auto pipeline = frame.cache.FindOrCreate(request);
    auto bound = pipeline ? RecordMaterialDraw(frame.device, frame.handles, frame.graph, material,
                                               shaders, accesses, importedTextures, declared)
                          : Result<const MaterialDraw*>::Failure(pipeline.Error());
    if (!bound) {
        if (!material.recordFailureReported) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} Polyte draw could not be recorded "
                       "({Error}{Link}); its surfaces are missing",
                       bin.key.material.slot.index, bin.key.material.slot.generation,
                       ErrorCodeName(bound.Error()), frame.cache.LastLinkFailure());
            material.recordFailureReported = true;
        }

        return false;
    }

    // 보통 메시의 묶음이 받는 값과 같다(ExecuteMeshPass). 셰이더는 메시의 UV 수를 page에서 읽는다.
    const BasePassDrawState& drawState = bin.key.state;
    out.constants = MeshDrawConstants{};
    out.constants.texCoordCount = RenderMeshMaxTexCoords;
    out.constants.drawFlags = (drawState.receivesDecals ? MeshDrawFlagReceivesDecals : 0u) |
                              (drawState.castContactShadow ? MeshDrawFlagCastContactShadow : 0u) |
                              (drawState.alphaHoldout ? MeshDrawFlagAlphaHoldout : 0u) |
                              (drawState.selfShadowOnly ? MeshDrawFlagSelfShadowOnly : 0u);
    out.constants.vertexInputRecord = bin.number;
    out.pipeline = pipeline.Value();
    out.material = bound.Value();
    out.polyteMap = shaders.polyteMap.Get();
    polyte_bins::UseListRow(out, bin.number);
    return true;
}

Result<void> RendererGpu::AddPolyteBasePass(const SceneGpuFrame& frame,
                                            const polyte_bins::TilePassInputs& tiles,
                                            const PolyteBasePassInputs& inputs,
                                            GraphPassAccesses& accesses,
                                            Array<ImportedTexture>& importedTextures) noexcept {
    auto draws = frame.graph.Arena().TryNewArray<polyte_bins::Draw>(tiles.bins.Size());
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    const bool layered = !inputs.layeredStorage.IsNull();
    const graphics::DeviceFeatures& features = frame.device.Caps().features;
    Array<GraphTexture> declared(*allocator_);
    usize drawCount = 0;
    for (const PolyteShadingBin& bin : tiles.bins) {
        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다. Polyte 셰이더가 없는 머티리얼의
        // 섹션은 PolyteSectionTable이 Polyte로 그리지 않는다.
        MaterialGpu* const material = PrepareMaterial(frame.device, bin.key.material);
        if (material == nullptr || material->polyte.Get() == nullptr) {
            continue;
        }

        const MaterialPassShaders& shaders =
            layered ? material->polyte->layeredGBuffer : material->polyte->gbuffer;
        const uint8 failure =
            layered ? uint8{0} : GBufferDrawFailure(*material->polyte, inputs.gbufferD, features);
        if (failure != 0) {
            ReportGBufferDrawFailure(*material, failure);
            continue;
        }

        if (!shaders.ready) {
            continue;
        }

        graphics::PipelineDesc state = polyte_bins::TilePassState();
        if (layered) {
            SetLayeredBasePassColorTargets(state);
            state.bindings.writableTextures[0] = LayeredStorageName;
        } else {
            SetBasePassColorTargets(state, true, inputs.gbufferD, WritesGBufferD(shaders));
        }

        if (RecordPolyteBinDraw(frame, bin, *material, shaders, state, accesses, importedTextures,
                                declared, draws.Value()[drawCount])) {
            ++drawCount;
        }
    }

    if (drawCount == 0) {
        return Result<void>::Success();
    }

    polyte_bins::TilePassTargets targets;
    targets.colors = inputs.targets;
    targets.layeredStorage = inputs.layeredStorage;
    targets.passName = "base pass";
    return polyte_bins::AddTilePass(frame.graph, polyte_base_pass::PassName, tiles, targets,
                                    Span<const polyte_bins::Draw>(draws.Value().Data(), drawCount),
                                    accesses);
}

} // namespace rocks::render
