#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineFailureText.h>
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
    const material::MaterialShaderTraitsFixed traits =
        MaterialTraitsForVertexInput(found.traits, input);
    const auto open =
        [&](const shader::ShaderTypeName& vertexType, const shader::ShaderTypeName& pixelType,
            const shader::ShaderParameterLayout& polyte, MaterialPassShaders& out,
            uint32 pixelPermutation = 0, uint32 vertexPermutation = 0) noexcept -> const char* {
        auto vertex =
            project_->FindMaterialEntry(found.bundleId, vertexType.hash, input, vertexPermutation);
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
    if (DepthPassVertexNeeded(traits)) {
        if (const char* reason = open(
                PolyteMaterialRasterVertexType, PolyteMaterialRasterPixelType,
                shader::ShaderParameterLayoutOf<PolyteMaterialRasterParameters>(), target.depth)) {
            return reason;
        }

        target.hasDepth = true;
        if (traits.usesDisplacement) {
            if (const char* reason = PreparePolyteComputePasses(found, textureCount, target)) {
                return reason;
            }
        }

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
    if (PolyteMaterialShadowNeeded(traits)) {
        if (const char* reason = open(
                PolyteShadowMaterialVertexType, PolyteShadowMaterialPixelType,
                shader::ShaderParameterLayoutOf<PolyteClusterListParameters>(), target.shadow)) {
            return reason;
        }

        target.hasShadow = true;
    }

    // 6.1.2절
    if (PolyteMaterialVelocityNeeded(traits)) {
        if (const char* reason = open(VelocityMaterialVertexType, VelocityMaterialPixelType,
                                      surface, target.velocity)) {
            return reason;
        }

        target.hasVelocity = true;
    }

    // 가상 텍스처의 피드백을 적는 퍼뮤테이션이다(VirtualTexture 7.8절).
    const shader::ShaderFormatFacts& facts = project_->Library().Facts();
    const bool feedback = UsesVirtualTextureFeedback(device, traits, 0);
    // 5.8.4절
    if (const char* reason = open(PolyteRadiaCardVertexType, PolyteRadiaCardPixelType,
                                  shader::ShaderParameterLayoutOf<PolyteClusterListParameters>(),
                                  target.radia, VirtualTextureFeedbackPermutation(feedback))) {
        return reason;
    }

    target.hasRadia = true;
    // base pass 하나의 셰이더와 그 정적 조명 정책 둘(Renderer 30.7.13절, 30.8절)을 연다.
    const auto openBasePass = [&](const shader::ShaderTypeName& vertexType,
                                  const shader::ShaderTypeName& pixelType, MaterialPassShaders& out,
                                  StaticLightingPassShaders& baked,
                                  bool writesFeedback) noexcept -> const char* {
        const char* reason =
            open(vertexType, pixelType, surface, out,
                 StaticLightingFeedbackPermutation(StaticLightingPolicy::None, writesFeedback));
        const struct {
            StaticLightingPolicy policy;
            MaterialPassShaders& shaders;
        } policies[] = {{StaticLightingPolicy::Lightmap, baked.lightmap},
                        {StaticLightingPolicy::Volume, baked.volume}};
        for (const auto& entry : policies) {
            if (reason == nullptr &&
                StaticLightingPolicyNeeded(StaticLightingPass::GBuffer, entry.policy, found.traits,
                                           input, facts)) {
                reason = open(vertexType, pixelType, surface, entry.shaders,
                              StaticLightingFeedbackPermutation(entry.policy, writesFeedback),
                              static_cast<uint32>(entry.policy));
            }
        }

        return reason;
    };
    // 두 저장의 조건은 보통 메시의 것과 같다(PrepareMaterial).
    if ((renderPaths & shader::ShaderRenderPathDeferredLayered) != 0 &&
        device.Caps().features.pixelStores) {
        const bool layeredFeedback =
            UsesVirtualTextureFeedback(device, traits, LayeredStorageImages);
        if (const char* reason =
                openBasePass(LayeredGBufferVertexType, LayeredGBufferPixelType,
                             target.layeredGBuffer, target.layeredGBufferBaked, layeredFeedback)) {
            return reason;
        }
    }

    if ((renderPaths & shader::ShaderRenderPathDeferred) != 0) {
        target.gbufferUnsupported = !GBufferPassFitsFormat(traits, facts);
        if (!target.gbufferUnsupported) {
            return openBasePass(GBufferVertexType, GBufferPixelType, target.gbuffer,
                                target.gbufferBaked, feedback);
        }
    }

    return nullptr;
}

bool RendererGpu::RecordPolyteBinDraw(const SceneGpuFrame& frame, const PolyteShadingBin& bin,
                                      MaterialGpu& material, const MaterialPassShaders& shaders,
                                      const Result<PipelineStateId>& state,
                                      GraphPassAccesses& accesses,
                                      ImportedTextures& importedTextures,
                                      DeclaredTextures& declared, polyte_bins::Draw& out,
                                      const StaticLightingTextures& staticLighting) noexcept {
    const PipelineShaders stages{shaders.vertexSet, shaders.vertexEntry, shaders.pixelEntry,
                                 shaders.pixelSet};
    auto pipeline = state ? frame.cache.FindOrCreate(stages, state.Value())
                          : Result<graphics::PipelineHandle>::Failure(state.Error());
    auto bound =
        pipeline ? RecordMaterialDraw(frame.device, frame.handles, frame.graph, material, shaders,
                                      accesses, importedTextures, declared, staticLighting)
                 : Result<const MaterialDraw*>::Failure(pipeline.Error());
    if (!bound) {
        if (!material.recordFailureReported) {
            // 상태를 등록하지 못했으면 캐시의 문구는 그사이 성공한 다른 묶음이 지웠을 수 있다.
            PipelineFailureText reason;
            if (state) {
                reason = frame.cache.LastFailure();
            } else {
                reason.Assign(ErrorCodeName(state.Error()));
            }

            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} Polyte draw could not be recorded "
                       "({Error}; pipeline: {Reason}); its surfaces are missing",
                       bin.key.material.slot.index, bin.key.material.slot.generation,
                       ErrorCodeName(bound.Error()), reason.View());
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
    if (const RenderMaterial* const source = renderer_->Materials().Find(bin.key.material);
        source != nullptr) {
        out.kind = source->traits.usesDisplacement  ? polyte_bins::DrawKind::Displaced
                   : source->traits.usesWpo         ? polyte_bins::DrawKind::WorldOffset
                   : source->traits.usesOpacityMask ? polyte_bins::DrawKind::Masked
                                                    : polyte_bins::DrawKind::Other;
    }

    polyte_bins::UseListRow(out, bin.number);
    return true;
}

bool RendererGpu::FindPolyteLightmap(const RenderHandleTable& handles, const PolyteShadingBin& bin,
                                     const MaterialPassShaders& shaders,
                                     RenderHandle (&out)[LightmapTextureCount]) noexcept {
    const RenderLightmapAtlasDesc* const atlas =
        bin.key.lightmapAtlas.IsNull() ? nullptr
                                       : renderer_->LightmapAtlases().Find(bin.key.lightmapAtlas);
    if (atlas == nullptr) {
        return false;
    }

    if (!shaders.ready) {
        if (!lightmapUnavailableReported_) {
            lightmapUnavailableReported_ = true;
            Log::Warning(
                LogRenderer,
                "Render material {Index}:{Generation} is drawn by Polyte without its baked "
                "lightmap: the project shaders were cooked without static lighting "
                "(reported once)",
                bin.key.material.slot.index, bin.key.material.slot.generation);
        }

        return false;
    }

    LightmapAtlasHandles(*atlas, out);
    for (const RenderHandle& handle : out) {
        auto state = handles.State(handle);
        if (!state || state.Value() != RenderResourceState::Ready) {
            return false;
        }
    }

    return true;
}

Result<void> RendererGpu::AddPolyteBasePass(const SceneGpuFrame& frame,
                                            const polyte_bins::TilePassInputs& tiles,
                                            const PolyteBasePassInputs& inputs,
                                            GraphPassAccesses& accesses,
                                            ImportedTextures& importedTextures) noexcept {
    auto draws = frame.graph.Arena().TryNewArray<polyte_bins::Draw>(tiles.bins.Size());
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    const bool layered = !inputs.layeredStorage.IsNull();
    const graphics::DeviceFeatures& features = frame.device.Caps().features;
    DeclaredTextures declared(*allocator_);
    usize drawCount = 0;
    // 셰이더가 GBuffer D와 E를 쓰는가에 따라 갈리는 상태 넷이다. 처음 쓰는 묶음이 등록한다
    // (NotReady는 아직 등록하지 않았다는 뜻이다).
    const auto unregistered = []() noexcept {
        return Result<PipelineStateId>::Failure(ErrorCode::NotReady);
    };
    Result<PipelineStateId> states[2][2] = {{unregistered(), unregistered()},
                                            {unregistered(), unregistered()}};
    for (const PolyteShadingBin& bin : tiles.bins) {
        // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다. Polyte 셰이더가 없는 머티리얼의
        // 섹션은 PolyteSectionTable이 Polyte로 그리지 않는다.
        MaterialGpu* const material = PrepareMaterial(frame.device, bin.key.material);
        if (material == nullptr || material->polyte.Get() == nullptr) {
            continue;
        }

        const MaterialGpu& passes = *material->polyte;
        // Unlit 머티리얼에는 정적 조명 정책이 없다. 정적 조명 없이 쿠킹한 프로젝트에도 없다.
        const StaticLightingPassShaders& baked =
            layered ? passes.layeredGBufferBaked : passes.gbufferBaked;
        StaticLightingTextures staticLighting;
        staticLighting.volume = inputs.volumeLightmap;
        const bool lightmapDraw =
            FindPolyteLightmap(frame.handles, bin, baked.lightmap, staticLighting.lightmap);
        const bool volumeDraw =
            bin.key.lightmapAtlas.IsNull() && !inputs.volumeLightmap.IsNull() && baked.volume.ready;
        const MaterialPassShaders& shaders = lightmapDraw ? baked.lightmap
                                             : volumeDraw ? baked.volume
                                             : layered    ? passes.layeredGBuffer
                                                          : passes.gbuffer;
        const uint8 failure =
            layered ? uint8{0} : GBufferDrawFailure(passes, inputs.attached.customData, features);
        if (failure != 0) {
            ReportGBufferDrawFailure(*material, failure);
            continue;
        }

        if (!shaders.ready) {
            continue;
        }

        const bool writesStaticShadow = (lightmapDraw || volumeDraw) && WritesGBufferE(shaders);
        const bool writesCustomData = !layered && WritesGBufferD(shaders);
        Result<PipelineStateId>& state =
            states[writesCustomData ? 1 : 0][writesStaticShadow ? 1 : 0];
        if (!state && state.Error() == ErrorCode::NotReady) {
            graphics::PipelineDesc desc = polyte_bins::TilePassState();
            if (layered) {
                SetLayeredBasePassColorTargets(desc, inputs.attached.staticShadow,
                                               writesStaticShadow);
                desc.bindings.writableTextures[0] = LayeredStorageName;
            } else {
                GBufferOptionalTargets written;
                written.customData = writesCustomData;
                written.staticShadow = writesStaticShadow;
                SetBasePassColorTargets(desc, true, inputs.attached, written);
            }

            state = frame.cache.AddState(desc);
        }

        if (RecordPolyteBinDraw(frame, bin, *material, shaders, state, accesses, importedTextures,
                                declared, draws.Value()[drawCount], staticLighting)) {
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
