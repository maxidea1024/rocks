#include "RendererMaterialPassState.h"

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

#include <Core/Assert.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/MotionVectorOffsetGpu.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RoughRefractionGpu.h>
#include <Renderer/RuntimeVirtualTexturePageTargets.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <Renderer/TranslucentShadows.h>
#include <Renderer/VoxelConeTracingGpu.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

bool IsEditorMeshPass(MeshPass pass) noexcept {
    return pass == MeshPass::HitProxy || pass == MeshPass::HitProxyTranslucent ||
           pass == MeshPass::EditorSelection;
}

bool IsVirtualShadowPass(MeshPass pass) noexcept {
    return pass == MeshPass::VirtualShadowDepth || pass == MeshPass::VirtualShadowMaterial;
}

graphics::PixelFormat EditorMeshPassColorFormat(MeshPass pass) noexcept {
    return pass == MeshPass::EditorSelection ? RendererEditorSelectionFormat
                                             : RendererHitProxyFormat;
}

void SetEditorMeshPassTargets(graphics::PipelineDesc& state, MeshPass pass) noexcept {
    const bool hitProxy = pass != MeshPass::EditorSelection;
    state.colorTargetCount = hitProxy ? 2 : 1;
    state.colorFormats[0] = EditorMeshPassColorFormat(pass);
    if (hitProxy) {
        state.colorFormats[1] = EditorMeshPassColorFormat(pass);
    }

    state.depthStencil = DepthReadWrite();
}

void SetMaterialPassState(graphics::PipelineDesc& state,
                          const MaterialPassStateDesc& desc) noexcept {
    const RenderMaterial* material = desc.material;
    // 하늘 메시(53.2절 FU2)는 base pass 셰이더·대상을 쓰고 깊이 상태만 다르다.
    const bool basePass = desc.pass == MeshPass::BasePass || desc.pass == MeshPass::Sky;
    if (basePass) {
        if (desc.layered) {
            SetLayeredBasePassColorTargets(state, desc.attached.staticShadow,
                                           desc.written.staticShadow);
        } else {
            SetBasePassColorTargets(state, desc.gbuffer, desc.attached, desc.written);
        }

        // prepass 켬: 깊이 쓰기 없이 GreaterEqual, early pass에서 마스크한 머티리얼만
        // Equal(UE MaskedInEarlyPass — 결정 RB3). 끔: 쓰기와 함께 GreaterEqual.
        graphics::DepthStencilState depth = desc.prepass ? DepthRead() : DepthReadWrite();
        if (desc.prepass && desc.hasDepth && material != nullptr &&
            material->state.usesOpacityMask) {
            depth.depthCompare = graphics::CompareFunction::Equal;
        }

        // 하늘은 깊이를 쓰지 않고 decal도 받지 않는다(UE SkyPassRendering.cpp —
        // DepthRead·GreaterEqual).
        state.depthStencil = desc.pass == MeshPass::Sky
                                 ? DepthRead()
                                 : WithStencilBit(depth, RendererStencilReceiveDecal);
    } else if (desc.pass == MeshPass::Translucent) {
        // 투명(28.3절): SceneColor 하나, 깊이 시험만(쓰기 없음), 머티리얼 블렌드 모드의
        // UE 블렌드다.
        state.colorTargetCount = 1;
        state.colorFormats[0] = RendererSceneColorFormat;
        state.blend[0] = TranslucentBlendFor(
            material != nullptr ? material->traits.blendMode : BlendMode::Translucent,
            material != nullptr
                ? TransmittanceBlendOf(material->traits.blendMode, material->traits.shadingModels,
                                       material->traits.composesTransmittance,
                                       desc.dualSourceBlending)
                : TransmittanceBlend::None,
            desc.translucentBlend);
        state.depthStencil = desc.withoutDepth ? graphics::DepthStencilState{}
                             : desc.responsiveStencil
                                 ? WithStencilBit(DepthRead(), RendererStencilResponsiveAA)
                                 : DepthRead();
    } else if (desc.pass == MeshPass::TranslucencyVolumeMark) {
        // voxel 마커(52.11절 TLV5b2 — UE 깊이 시험 없음·기본 블렌드): 버리는 색 대상 하나
        // (쓰기 마스크 0), 깊이 없음, PS storage image 둘(쓰기 slot 0 inner·1 outer)이다.
        state.colorTargetCount = 1;
        state.colorFormats[0] = TranslucencyVolumeMarkTargetFormat;
        state.blend[0].writeMask = graphics::ColorWriteMask::None;
        state.depthStencil = graphics::DepthStencilState{};
    } else if (desc.pass == MeshPass::TranslucentShadowDepth) {
        // 물체별 반투명 그림자 깊이(52.12절 TLV6c2 — UE 덧셈 blend·깊이 없음): RGBA16F 둘
        // (Fourier 계수)에 One·One 가산이다.
        graphics::ColorTargetBlend additive;
        additive.enable = true;
        additive.sourceColor = graphics::BlendFactor::One;
        additive.destinationColor = graphics::BlendFactor::One;
        additive.sourceAlpha = graphics::BlendFactor::One;
        additive.destinationAlpha = graphics::BlendFactor::One;
        state.colorTargetCount = TranslucentShadowSurfaceCount;
        for (uint32 target = 0; target < TranslucentShadowSurfaceCount; ++target) {
            state.colorFormats[target] = TranslucentShadowAtlasFormat;
            state.blend[target] = additive;
        }

        state.depthStencil = graphics::DepthStencilState{};
    } else if (desc.pass == MeshPass::SingleLayerWater) {
        // 물(32.13절 RS9d3a): Forward+는 장면 색, Deferred는 장면 색 + GBuffer A·B·C(D·E
        // 없음), 깊이 쓰기(UE depth prepass 없는 갈래 — DepthWrite).
        SetBasePassColorTargets(state, desc.gbuffer, {}, {});
        state.depthStencil = DepthReadWrite();
    } else if (desc.pass == MeshPass::Distortion) {
        // 굴절 누적(28.4절): offset 가산(One·One, 색·alpha), 깊이 대상 없음(셰이더가 장면
        // 깊이와 비교해 버린다).
        state.colorTargetCount = 1;
        state.colorFormats[0] = RendererDistortionFormat;
        graphics::ColorTargetBlend additive;
        additive.enable = true;
        additive.sourceColor = graphics::BlendFactor::One;
        additive.destinationColor = graphics::BlendFactor::One;
        additive.sourceAlpha = graphics::BlendFactor::One;
        additive.destinationAlpha = graphics::BlendFactor::One;
        state.blend[0] = additive;
        if (desc.roughDistortion) {
            // 분산·coverage는 더하고 거리는 가장 가까운 것을 남긴다(53.10절 FU10).
            state.colorTargetCount = 3;
            state.colorFormats[1] = RoughRefractionVarianceFormat;
            state.blend[1] = additive;
            state.colorFormats[2] = RoughRefractionDistanceFormat;
            graphics::ColorTargetBlend nearest = additive;
            nearest.colorOperation = graphics::BlendOperation::Min;
            nearest.alphaOperation = graphics::BlendOperation::Min;
            state.blend[2] = nearest;
        }

        state.depthStencil = graphics::DepthStencilState{};
    } else if (desc.pass == MeshPass::Wireframe || desc.pass == MeshPass::LightmapDensity) {
        // 보기 모드 pass(42.5c절 RN6c, Ignis 14.19.3절): 장면 색 하나, 깊이 시험·쓰기다.
        state.colorTargetCount = 1;
        state.colorFormats[0] = RendererSceneColorFormat;
        state.depthStencil = DepthReadWrite();
    } else if (IsEditorMeshPass(desc.pass)) {
        // 편집 hit proxy·선택 깊이(49.4·49.5절 SP-RN2)다.
        SetEditorMeshPassTargets(state, desc.pass);
    } else if (desc.pass == MeshPass::MaterialVelocity) {
        // 머티리얼 velocity(53.5절 FU5): 위치 전용 velocity와 같은 대상·깊이 읽기다.
        state.colorTargetCount = 1;
        state.colorFormats[0] = desc.sceneVelocityFormat;
        state.depthStencil = DepthRead();
    } else if (desc.pass == MeshPass::MotionVectorOffset) {
        // motion vector offset(54.7절 TS5b): velocity 뒤에 offset 대상이 하나 더 있다.
        state.colorTargetCount = 2;
        state.colorFormats[0] = desc.sceneVelocityFormat;
        state.colorFormats[1] = MotionVectorOffsetFormat;
        state.depthStencil = DepthRead();
    } else if (desc.pass == MeshPass::TranslucentVelocity) {
        // 반투명 velocity(54.6절 TS5a): velocity를 덮어쓰고 깊이도 쓴다(1표본).
        state.colorTargetCount = 1;
        state.colorFormats[0] = desc.sceneVelocityFormat;
        state.depthStencil = DepthReadWrite();
    } else if (desc.pass == MeshPass::RadiaFrontLayer) {
        // Radia 앞층(37.5r절): 법선과 GBuffer B를 쓰고, 불투명한 장면의 깊이에서 시작한
        // 자기 깊이에 시험하고 쓴다.
        state.colorTargetCount = 2;
        state.colorFormats[0] = RadiaFrontLayerNormalFormat;
        state.colorFormats[1] = RendererGBufferBFormat;
        state.depthStencil = DepthReadWrite();
    } else if (desc.pass == MeshPass::ShadowMaterial) {
        state.colorTargetCount = 0;
        state.depthStencil = ShadowDepthState();
    } else if (IsVirtualShadowPass(desc.pass)) {
        // 가상 그림자의 풀: 붙인 대상이 없고 PS가 풀에 직접 쓴다.
        state.colorTargetCount = 0;
        state.depthStencil = graphics::DepthStencilState{};
    } else if (desc.pass == MeshPass::VoxelMaterial) {
        // 재질 voxel화 slice(36.4b절 VC4a): RGBA16Float 셋 가산(겹친 조각 합 — 모으기가
        // 덮음으로 나눈다), 깊이 없음.
        state.colorTargetCount = VoxelMaterialAtlasCount;
        graphics::ColorTargetBlend additive;
        additive.enable = true;
        additive.sourceColor = graphics::BlendFactor::One;
        additive.destinationColor = graphics::BlendFactor::One;
        additive.sourceAlpha = graphics::BlendFactor::One;
        additive.destinationAlpha = graphics::BlendFactor::One;
        for (uint32 target = 0; target < VoxelMaterialAtlasCount; ++target) {
            state.colorFormats[target] = VoxelSliceFormat;
            state.blend[target] = additive;
        }

        state.depthStencil = graphics::DepthStencilState{};
    } else if (desc.pass == MeshPass::RadiaCardCapture) {
        // Radia 카드(37.5g절 3.1): 대상 셋에 덮어쓰고, 따로 지운 깊이에 시험하고 쓴다.
        state.colorTargetCount = RadiaCaptureColorCount;
        for (uint32 target = 0; target < RadiaCaptureColorCount; ++target) {
            state.colorFormats[target] = RadiaCaptureColorFormats[target];
        }

        state.depthStencil = DepthReadWrite();
    } else if (desc.pass == MeshPass::CustomDepth) {
        // custom depth(51.9.5절 PP6b): 색 없음, 따로 지운 1표본 깊이·스텐실이다.
        state.colorTargetCount = 0;
        state.depthStencil = CustomDepthStencilState(desc.customDepthStencil);
    } else if (desc.pass == MeshPass::RuntimeVirtualTexture) {
        // 가상 텍스처 페이지(Docs/Design/VirtualTexture 6.3절): 그리는 순서로 덮으므로 깊이가
        // 없고, 머티리얼이 내지 않는 채널은 닫는다.
        ROCKS_ASSERT(desc.pageTargets != nullptr && material != nullptr);
        const RuntimeVirtualTexturePageTargets& targets = *desc.pageTargets;
        const uint8 outputs = RuntimeVirtualTextureMaterialOutputs(material->traits);
        state.colorTargetCount = targets.count;
        for (uint32 target = 0; target < targets.count; ++target) {
            state.colorFormats[target] = targets.formats[target];
            state.blend[target] = RuntimeVirtualTexturePageBlend(targets.output, target, outputs);
        }

        state.depthStencil = graphics::DepthStencilState{};
    } else {
        state.colorTargetCount = 0;
        state.depthStencil = DepthReadWrite();
    }

    state.depthFormat =
        desc.pass == MeshPass::ShadowMaterial ? RendererShadowAtlasFormat
        : desc.pass == MeshPass::Distortion || desc.pass == MeshPass::VoxelMaterial ||
                desc.pass == MeshPass::TranslucencyVolumeMark ||
                desc.pass == MeshPass::TranslucentShadowDepth ||
                desc.pass == MeshPass::RuntimeVirtualTexture || IsVirtualShadowPass(desc.pass) ||
                (desc.pass == MeshPass::Translucent && desc.withoutDepth)
            ? graphics::PixelFormat::Unknown
            : desc.sceneDepthFormat;
    state.sampleCount =
        desc.pass == MeshPass::ShadowMaterial || desc.pass == MeshPass::VoxelMaterial ||
                desc.pass == MeshPass::TranslucencyVolumeMark ||
                desc.pass == MeshPass::TranslucentShadowDepth ||
                desc.pass == MeshPass::CustomDepth || desc.pass == MeshPass::TranslucentVelocity ||
                desc.pass == MeshPass::RadiaCardCapture || desc.pass == MeshPass::RadiaFrontLayer ||
                desc.pass == MeshPass::RuntimeVirtualTexture || IsVirtualShadowPass(desc.pass) ||
                IsEditorMeshPass(desc.pass)
            ? 1u
            : desc.viewSamples;
    // 재질 voxel화는 양면이다(slice 안 조각은 어느 쪽 면이든 표면이다).
    state.raster =
        RasterFor(desc.pass == MeshPass::VoxelMaterial ? graphics::CullMode::None : desc.cull);
    if (desc.pass == MeshPass::Wireframe || desc.wireframe) {
        state.raster.fillMode = graphics::FillMode::Wireframe;
    }

    state.drawConstantBytes = sizeof(MeshDrawConstants);
    state.bindings = desc.pass == MeshPass::ShadowMaterial || IsVirtualShadowPass(desc.pass)
                         ? ShadowMaterialBindingNames()
                         : MeshPassBindingNames();
    if (desc.pass == MeshPass::TranslucencyVolumeMark) {
        state.bindings.writableTextures[0] = TranslucencyVolumeMarkInnerName;
        state.bindings.writableTextures[1] = TranslucencyVolumeMarkOuterName;
    } else if (basePass && desc.layered) {
        state.bindings.writableTextures[0] = LayeredStorageName;
    }
}

bool MaterialPassReadsViewSamples(MeshPass pass) noexcept {
    return pass != MeshPass::ShadowMaterial && pass != MeshPass::VoxelMaterial &&
           pass != MeshPass::TranslucentShadowDepth && !IsVirtualShadowPass(pass);
}

} // namespace rocks::render
