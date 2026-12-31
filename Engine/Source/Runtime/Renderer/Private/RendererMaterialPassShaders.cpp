// 머티리얼 메시 pass가 쓸 셰이더 고르기다(Docs/Design/Renderer 24.5절·45.2.12절 TNR1d2 — 메시
// 그리기와 지형 그리기가 같이 쓴다).
#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

RendererGpu::MaterialPassShaderChoice
RendererGpu::ChooseMaterialPassShaders(const graphics::DeviceFeatures& features, MaterialGpu& owner,
                                       MaterialGpu& passes,
                                       const MaterialPassSelection& selection) noexcept {
    MaterialPassShaderChoice choice;
    // 고른 pass의 정적 조명 정책 셰이더다(정책이 없는 pass는 null).
    const StaticLightingPassShaders* baked = nullptr;
    switch (selection.pass) {
    case MeshPass::MaterialDepth:
        // Deferred view의 머티리얼 depth는 GBuffer가 거부하는 머티리얼을 뺀다(깊이만 남아 검은
        // 실루엣이 뒤를 가리지 않게 — 원인 Error는 base pass가 낸다). 다층 저장 view는 거부 규칙이
        // 없다(LayeredSurface 8.6절).
        if (passes.hasDepth && (!selection.gbuffer || selection.layered ||
                                GBufferDrawFailure(passes, true, features) == 0)) {
            choice.shaders = &passes.depth;
        }

        break;
    case MeshPass::MaterialVelocity:
    case MeshPass::MotionVectorOffset:
        // 머티리얼 velocity(53.5절 FU5·54.7절 TS5b)도 머티리얼 depth와 같은 규칙으로 뺀다.
        if (passes.hasVelocity && (!selection.gbuffer || selection.layered ||
                                   GBufferDrawFailure(passes, true, features) == 0)) {
            choice.shaders = &passes.velocity;
        }

        break;
    case MeshPass::TranslucentVelocity:
        choice.shaders = passes.hasVelocity ? &passes.velocity : nullptr;
        break;
    case MeshPass::RadiaCardCapture:
        if (passes.hasRadia) {
            choice.shaders = &passes.radia;
        } else if (!passes.radiaMissingReported) {
            passes.radiaMissingReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no Radia card capture "
                         "shaders (recook it); the Radia scene has no surface where it is used",
                         owner.id.slot.index, owner.id.slot.generation);
        }

        break;
    case MeshPass::RadiaFrontLayer:
        if (passes.hasFrontLayer) {
            choice.shaders = &passes.frontLayer;
        } else if (!passes.frontLayerMissingReported) {
            passes.frontLayerMissingReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no Radia front layer "
                         "shaders (recook it); it reflects only the indirect lighting probes",
                         owner.id.slot.index, owner.id.slot.generation);
        }

        break;
    case MeshPass::RuntimeVirtualTexture:
        choice.shaders =
            passes.virtualTexture[static_cast<uint32>(selection.virtualTextureOutput)].Get();
        if (choice.shaders == nullptr && !passes.virtualTextureMissingReported) {
            passes.virtualTextureMissingReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no runtime virtual texture "
                         "shaders (recook it); it is not drawn into virtual textures",
                         owner.id.slot.index, owner.id.slot.generation);
        }

        break;
    case MeshPass::CustomDepth:
        choice.shaders = passes.hasDepth ? &passes.depth : nullptr;
        break;
    case MeshPass::BasePass:
    case MeshPass::Sky:
        if (!selection.gbuffer) {
            choice.shaders = &passes.base;
            baked = &passes.baseBaked;
            break;
        }

        if (selection.layered) {
            choice.shaders = &passes.layeredGBuffer;
            baked = &passes.layeredGBufferBaked;
            break;
        }

        // GBuffer D 그리기 거부(32.3절 RS9a1 — 조용히 대체하지 않는다, 원인마다 revision마다 Error
        // 한 번)다.
        choice.written.customData = WritesGBufferD(passes.gbuffer);
        if (const uint8 failure =
                GBufferDrawFailure(passes, selection.attached.customData, features);
            failure != 0) {
            ReportGBufferDrawFailure(owner, failure);
            break;
        }

        choice.shaders = &passes.gbuffer;
        baked = &passes.gbufferBaked;
        break;
    case MeshPass::ShadowMaterial:
    case MeshPass::VirtualShadowMaterial:
        choice.shaders = passes.hasShadow ? &passes.shadow : nullptr;
        break;
    case MeshPass::Translucent:
        if (!passes.hasTranslucent) {
            break;
        }

        if (!selection.translucentVolumeView || !passes.translucentVolumeLighting) {
            choice.shaders = &passes.translucent;
            baked = &passes.translucentBaked;
            break;
        }

        // 볼륨 방식 머티리얼의 볼륨 셰이더가 없는 Deferred view 그리기는 뺀다(조용히 Forward
        // 조명으로 대체하지 않는다 — 52.12절 TLV6a).
        if (!passes.hasTranslucentVolume) {
            if (!passes.translucentVolumeMissingReported) {
                passes.translucentVolumeMissingReported = true;
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} uses volumetric translucency "
                           "lighting but has no TranslucentVolume shaders (recook it with the "
                           "Deferred render path); Deferred views do not draw it",
                           owner.id.slot.index, owner.id.slot.generation);
            }

            break;
        }

        choice.shaders = &passes.translucentVolume;
        baked = &passes.translucentVolumeBaked;
        choice.translucentVolume = true;
        break;
    case MeshPass::TranslucencyVolumeMark:
        if (passes.hasTranslucencyVolumeMark) {
            choice.shaders = &passes.translucencyVolumeMark;
            break;
        }

        if (passes.hasTranslucent) {
            choice.translucencyVolumeMarkMissing = true;
            if (!translucencyVolumeMarkMaterialReported_) {
                translucencyVolumeMarkMaterialReported_ = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no translucency volume "
                             "mark shaders (recook it); views drawing it light every "
                             "translucency volume voxel (reported once)",
                             owner.id.slot.index, owner.id.slot.generation);
            }
        }

        break;
    case MeshPass::TranslucentShadowDepth:
        if (passes.hasTranslucentShadowDepth) {
            choice.shaders = &passes.translucentShadowDepth;
            break;
        }

        if (passes.hasTranslucent && !passes.translucentShadowAsMasked &&
            !translucentShadowDepthMaterialReported_) {
            translucentShadowDepthMaterialReported_ = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no translucent shadow depth "
                         "shaders (recook it); it casts no per-object translucent shadow "
                         "(reported once)",
                         owner.id.slot.index, owner.id.slot.generation);
        }

        break;
    case MeshPass::Distortion:
        choice.shaders = passes.hasDistortion ? &passes.distortion : nullptr;
        break;
    case MeshPass::SingleLayerWater: {
        const MaterialPassShaders& water = selection.gbuffer ? passes.waterGBuffer : passes.water;
        choice.shaders = passes.hasWater && water.ready ? &water : nullptr;
        baked = selection.gbuffer ? &passes.waterGBufferBaked : &passes.waterBaked;
        break;
    }
    case MeshPass::VoxelMaterial:
        choice.shaders = passes.hasVoxel ? &passes.voxel : nullptr;
        break;
    case MeshPass::Wireframe:
        choice.shaders = passes.hasWireframe ? &passes.wireframe : nullptr;
        break;
    case MeshPass::LightmapDensity:
        choice.shaders = passes.hasLightmapDensity ? &passes.lightmapDensity : nullptr;
        break;
    case MeshPass::HitProxy:
    case MeshPass::HitProxyTranslucent:
        choice.shaders = passes.hasHitProxy ? &passes.hitProxy : nullptr;
        break;
    case MeshPass::EditorSelection:
        choice.shaders = passes.hasHitProxy ? &passes.editorSelection : nullptr;
        break;
    case MeshPass::PositionDepth:
    case MeshPass::Velocity:
    case MeshPass::ShadowDepth:
    case MeshPass::VirtualShadowDepth:
    case MeshPass::VolumetricFogVoxelize:
        // 머티리얼을 묶지 않거나(위치 전용) 자기 기록 함수가 따로 있는 pass다.
        break;
    }

    // 하늘 메시와 holdout 누적은 조명을 쓰지 않으므로 정책 없이 그린다.
    const bool readsBakedLighting = selection.pass != MeshPass::Sky &&
                                    (selection.pass != MeshPass::Translucent ||
                                     selection.translucentBlend != TranslucentBlendPass::Holdout);
    if (choice.shaders != nullptr && baked != nullptr && readsBakedLighting) {
        ChooseBakedShaders(owner, passes, *baked, selection, choice);
    }

    return choice;
}

void RendererGpu::ChooseBakedShaders(const MaterialGpu& owner, const MaterialGpu& passes,
                                     const StaticLightingPassShaders& baked,
                                     const MaterialPassSelection& selection,
                                     MaterialPassShaderChoice& choice) noexcept {
    const bool wantsVolume =
        !selection.lightmap && selection.volumeLightmap && passes.receivesStaticLighting;
    if (!selection.lightmap && !wantsVolume) {
        return;
    }

    const MaterialPassShaders& shaders = selection.lightmap ? baked.lightmap : baked.volume;
    if (shaders.ready) {
        choice.lightmap = selection.lightmap;
        choice.volumeLightmap = wantsVolume;
        choice.shaders = &shaders;
        choice.written.staticShadow =
            selection.pass == MeshPass::BasePass && selection.gbuffer && WritesGBufferE(shaders);
        return;
    }

    // 자리가 모자란 형식에서 정책이 없는 것은 투명과 지형이다(StaticLightingPassFitsFormat).
    const bool translucent = selection.pass == MeshPass::Translucent;
    bool& reported = baked.formatIsFull   ? (translucent ? translucentBakedUnavailableReported_
                                                         : terrainBakedUnavailableReported_)
                     : selection.lightmap ? lightmapUnavailableReported_
                                          : volumeLightmapUnavailableReported_;
    if (reported) {
        return;
    }

    reported = true;
    Log::Warning(LogRenderer,
                 "Render material {Index}:{Generation} is drawn without its {Lighting}: {Reason} "
                 "(reported once)",
                 owner.id.slot.index, owner.id.slot.generation,
                 selection.lightmap ? "baked lightmap" : "volume lightmap of the scene",
                 !baked.formatIsFull ? "the project shaders were cooked without static lighting"
                 : translucent       ? "the shader format has too few texture slots for baked "
                                       "lighting on translucent surfaces"
                                     : "the shader format has too few texture slots for baked "
                                       "lighting on terrain in Forward+ views");
}

} // namespace rocks::render
