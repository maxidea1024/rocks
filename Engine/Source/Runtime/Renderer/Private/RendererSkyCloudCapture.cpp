#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include "RendererMaterialDraw.h"

// 실시간 sky light capture의 구름이다(Docs/Design/Renderer 44.5f절 VC6d1 — UE 5.8
// ReflectionEnvironmentRealTimeCapture.cpp:668–990). face마다 저해상도 face view(Renderer가 채운
// SkyLightFrame::cloudFaces)로 구름 머티리얼을 추적하고, 합성 PS가 그 결과와 아래 반구 색을 capture
// cube mip 0에 섞는다.
namespace rocks::render {

namespace {

// 구름 capture의 먼 깊이 지우기 pass 이름이다(trace 범위).
TraceScopeName SkyCloudCaptureFarDepthPassName("Renderer.SkyCloudCaptureFarDepth");

// 시험 호스트가 받을 그래프 텍스처를 export한다(44.5f절 VC6d2). 이번 프레임에 이미 export했으면
// 그대로 둔다(프레임 시작에 놓으므로 한 프레임 한 번이다).
Result<void> ExportSkyCloudTexture(RenderGraph& graph, GraphTexture texture,
                                   RenderHandle& out) noexcept {
    if (!out.IsNull() || texture.IsNull()) {
        return Result<void>::Success();
    }

    auto exported = graph.ExportTexture(texture);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    out = exported.Value();
    return Result<void>::Success();
}

// 장면마다 한 번 만드는 constant block이다(PerFrame — 프레임마다 값을 다시 쓴다).
bool EnsureSkyCloudBlock(Allocator& allocator, UniquePtr<ConstantBlock>& block,
                         const shader::ShaderParameterLayout& layout) noexcept {
    if (block) {
        return true;
    }

    auto made = UniquePtr<ConstantBlock>::TryMake(allocator, allocator, layout,
                                                  ConstantBlockLifetime::PerFrame);
    if (!made || !made.Value()->Initialize()) {
        return false;
    }

    block = Move(made.Value());
    return true;
}

template <typename T>
Result<void> CommitSkyCloudBlock(graphics::Device& device, ConstantBlock& block,
                                 const T& value) noexcept {
    if (auto set = block.SetStruct(value); !set) {
        return set;
    }

    return block.Commit(device);
}

// 구름 추적이 읽는 깊이다(face 크기 R32Float, reversed-Z 먼 값 0 — capture view에는 불투명 장면이
// 없다, UE 저해상도 capture view의 빈 깊이).
Result<GraphTexture> CreateSkyCloudFarDepth(RenderGraph& graph, uint32 size) noexcept {
    graphics::TextureDesc desc;
    desc.width = size;
    desc.height = size;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto depth = graph.CreateTexture(desc, "SkyCloudCaptureFarDepth");
    if (!depth) {
        return depth;
    }

    GraphColorTarget target;
    target.texture = depth.Value();
    target.load = GraphLoadAction::Clear;
    target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(target);
    if (auto added =
            graph.AddPass(SkyCloudCaptureFarDepthPassName, GraphPassKind::Raster,
                          GraphPassFlags::None, accesses, [](GraphPassContext&) noexcept {});
        !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return depth;
}

// sky light 조도가 아직 없을 때 구름이 읽는 0 SH(7 + 평균 — 30.2절 형식)다.
Result<GraphTexture> CreateSkyCloudZeroIrradiance(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = SkyIrradianceElementCount;
    desc.height = 1;
    desc.format = SkyIrradianceFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto zero = graph.CreateTexture(desc, "SkyCloudCaptureZeroIrradiance");
    if (!zero) {
        return zero;
    }

    const shader::ShaderFloat4 zeros[SkyIrradianceElementCount] = {};
    if (auto uploaded = graph.UploadTexture(
            zero.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(zeros), sizeof(zeros)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return zero;
}

} // namespace

Result<void> RendererGpu::AddSkyCloudCapturePasses(graphics::Device& device,
                                                   RenderHandleTable& handles, RenderGraph& graph,
                                                   PipelineCache& cache, SceneBuffers& buffers,
                                                   const SkyCaptureCloudShadowSource& source,
                                                   const SkyLightCaptureInputs& inputs,
                                                   GraphTexture capture, uint32 firstFace,
                                                   uint32 faceCount) noexcept {
    if (inputs.bindings == nullptr || capture.IsNull() || firstFace >= CubeFaceCount ||
        faceCount > CubeFaceCount - firstFace) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SkyLightFrame& frame = renderer_->SkyLight();
    // 구름은 추적 문맥(머티리얼 장면 파라미터·구름 셰이더·파란 잡음)이 있을 때만 그린다. 없으면
    // 아래 반구만 합성하고 한 번 알린다.
    bool cloud = frame.cloud;
    if (cloud && (source.sceneParameters == nullptr || source.importedTextures == nullptr ||
                  source.shadowAtlas.IsNull() || !volumetricCloud_.IsOpen() ||
                  systemTextures_.blueNoise.IsNull())) {
        if (!skyCloudCaptureReported_) {
            skyCloudCaptureReported_ = true;
            Log::Warning(LogRenderer,
                         "The real-time sky light capture cannot trace volumetric clouds (no "
                         "material scene, volumetric cloud shaders or blue noise); the capture has "
                         "no clouds");
        }

        cloud = false;
    }

    // face 크기 추적 결과(휘도, 투과율)다. 구름이 없으면 null로 합성한다.
    GraphTexture cloudColors[CubeFaceCount];
    if (cloud) {
        const uint32 size = static_cast<uint32>(frame.cloudFaces[0].view.renderSize.x);
        if (!EnsureSkyCloudBlock(*allocator_, buffers.skyCloudFog,
                                 shader::ShaderParameterLayoutOf<HeightFogConstants>()) ||
            !EnsureSkyCloudBlock(*allocator_, buffers.skyCloudShadowSampling,
                                 shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>()) ||
            !EnsureSkyCloudBlock(*allocator_, buffers.skyCloudSkyAoSampling,
                                 shader::ShaderParameterLayoutOf<CloudSkyAoSamplingConstants>())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 구름 그림자·sky AO 표본 값(capture 위치 — capture CS와 같은 맵 공간 주인 view)이다.
        const RenderLightDesc noLights[VolumetricCloudShadowMaxLights] = {};
        const int32 noDirectional[VolumetricCloudShadowMaxLights] = {-1, -1};
        const RenderViewResult* owner = source.owner;
        // 맵이 있는 광원만 공간을 준다(RendererGpu 대기 capture CS와 같은 규칙 — 없으면 null).
        const VolumetricCloudShadowMap* spaces[VolumetricCloudShadowMaxLights] = {};
        for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
            if (source.spaces != nullptr && !source.maps[light].IsNull()) {
                spaces[light] = &source.spaces[light];
            }
        }

        const CloudShadowSamplingConstants shadowSampling = ComputeCloudShadowSamplingConstants(
            spaces, owner != nullptr ? owner->volumetricCloudShadowLights : noLights,
            owner != nullptr ? owner->volumetricCloudShadowDirectional : noDirectional,
            owner != nullptr ? CloudShadowVertexPasses(owner->volumetricCloudSettings) : 0u,
            frame.desc.capturePosition);
        const CloudSkyAoSamplingConstants skyAoSampling = ComputeCloudSkyAoSamplingConstants(
            source.skyAo.IsNull() ? nullptr : source.skyAoSpace, frame.desc.capturePosition);
        if (auto committed =
                CommitSkyCloudBlock(device, *buffers.skyCloudFog, frame.cloudFogConstants);
            !committed) {
            return committed;
        }

        if (auto committed =
                CommitSkyCloudBlock(device, *buffers.skyCloudShadowSampling, shadowSampling);
            !committed) {
            return committed;
        }

        if (auto committed =
                CommitSkyCloudBlock(device, *buffers.skyCloudSkyAoSampling, skyAoSampling);
            !committed) {
            return committed;
        }

        auto skyLightBlock = SkyLightConstantBlock(buffers);
        if (!skyLightBlock) {
            return Result<void>::Failure(skyLightBlock.Error());
        }

        // face들이 함께 읽는 자원이다: 먼 깊이, 먼 하늘빛 LUT(대기가 없으면 검정), 직전 sky
        // 조도(없으면 0), 파란 잡음, AP 볼륨(대기가 있으면 capture 위치 360 방식 — 44.5f절 VC6d2,
        // 없으면 빈 볼륨), 빈 분리 AP·볼륨 안개 볼륨(capture는 읽지 않는다 — 44장 VC6d 세부),
        // 불투명 그림자 광원 데이터(VC6d3 — 끄면 읽지 않는 빈 한 행)다.
        auto farDepth = CreateSkyCloudFarDepth(graph, size);
        if (!farDepth) {
            return Result<void>::Failure(farDepth.Error());
        }

        GraphTexture distantLight = inputs.distantSkyLightLut;
        if (distantLight.IsNull()) {
            auto black = CreateSkyAtmosphereBlackLut(graph, "SkyCloudCaptureDistantLightBlack");
            if (!black) {
                return Result<void>::Failure(black.Error());
            }

            distantLight = black.Value();
        }

        GraphTexture irradiance;
        const auto readyHandle = [&](RenderHandle handle) noexcept {
            auto state = handles.State(handle);
            return state && state.Value() == RenderResourceState::Ready;
        };
        if (!buffers.skyIrradiance.IsNull() && readyHandle(buffers.skyIrradiance)) {
            auto imported = graph.ImportTexture(buffers.skyIrradiance, "SkyLightIrradiance");
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            irradiance = imported.Value();
        } else {
            auto zero = CreateSkyCloudZeroIrradiance(graph);
            if (!zero) {
                return Result<void>::Failure(zero.Error());
            }

            irradiance = zero.Value();
        }

        auto blueNoise = ImportTextureOnce(device, handles, graph, *source.importedTextures,
                                           systemTextures_.blueNoise);
        if (!blueNoise) {
            return Result<void>::Failure(blueNoise.Error());
        }

        auto emptyVolume = AddSkyAtmosphereEmptyVolume(graph);
        if (!emptyVolume) {
            return Result<void>::Failure(emptyVolume.Error());
        }

        // 360 방식 AP 볼륨(UE :613–622 — capture view의 AP는 capture 위치 위도·경도 볼륨)이다.
        // capture 묶음(View·SkyAtmosphere — Renderer가 360 마커를 켠 capture 상수)과 capture CS의
        // 구름 그림자 입력(capture 위치 표본 값)을 쓴다.
        GraphTexture aerialPerspective = emptyVolume.Value();
        if (inputs.atmosphere) {
            const SkyAtmosphereSceneLuts sceneLuts{
                inputs.transmittanceLut, inputs.multiScatteringLut, inputs.distantSkyLightLut};
            auto volume = AddSkyAtmosphereAerialPerspective360Pass(
                graph, cache, *shaders_, skyAtmosphere_, sceneLuts, *inputs.bindings,
                inputs.cloudShadow);
            if (!volume) {
                return Result<void>::Failure(volume.Error());
            }

            aerialPerspective = volume.Value();
            if (desc_.exportCaptureFaces) {
                if (auto exported = ExportSkyCloudTexture(graph, aerialPerspective,
                                                          buffers.latestSkyCloudAerialPerspective);
                    !exported) {
                    return exported;
                }
            }
        }

        // 표본마다 대기 투과율(44.5f절 VC6f)의 투과율 LUT다(대기가 없으면 검정 — 읽지 않는다).
        GraphTexture transmittanceLut = inputs.transmittanceLut;
        if (!inputs.atmosphere || transmittanceLut.IsNull()) {
            auto black = CreateSkyAtmosphereBlackLut(graph, "SkyCloudTransmittanceBlackLut");
            if (!black) {
                return Result<void>::Failure(black.Error());
            }

            transmittanceLut = black.Value();
        }

        // 불투명 그림자(44.5f절 VC6d3)를 읽으면 capture 위치 기준 cascade 데이터, 아니면 빈 한
        // 행이다.
        const shader::ShaderFloat4 noLightData[1] = {};
        const Span<const shader::ShaderFloat4> lightRows =
            frame.cloudOpaqueShadow ? Span<const shader::ShaderFloat4>(frame.cloudOpaqueShadowData)
                                    : Span<const shader::ShaderFloat4>(noLightData);
        auto lightData = UploadFloat4Buffer(graph, lightRows, "SkyCloudCaptureLightData");
        if (!lightData) {
            return Result<void>::Failure(lightData.Error());
        }

        // 추적 안 지역 안개 볼륨(44.5g절 VC8d)은 실시간 capture face에서 늘 꺼진다(UE — capture
        // view는 지역 안개 볼륨을 거르지 않는다). face 상수의 표지가 0이라 읽지 않는 1원소 버퍼다.
        const shader::ShaderFloat4 noLocalFogData[1] = {};
        const uint32 noLocalFogTiles[1] = {};
        auto localFogData =
            UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(noLocalFogData),
                               "SkyCloudCaptureLocalFogVolumeData");
        auto localFogTiles = UploadUintBuffer(graph, Span<const uint32>(noLocalFogTiles),
                                              "SkyCloudCaptureLocalFogVolumeTiles");
        if (!localFogData || !localFogTiles) {
            return Result<void>::Failure(!localFogData ? localFogData.Error()
                                                       : localFogTiles.Error());
        }

        for (uint32 face = firstFace; face < firstFace + faceCount; ++face) {
            const SkyCloudCaptureFace& faceValues = frame.cloudFaces[face];
            if (!EnsureSkyCloudBlock(*allocator_, buffers.skyCloudView[face],
                                     shader::ShaderParameterLayoutOf<ViewConstants>()) ||
                !EnsureSkyCloudBlock(*allocator_, buffers.skyCloudConstants[face],
                                     shader::ShaderParameterLayoutOf<VolumetricCloudConstants>())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto committed =
                    CommitSkyCloudBlock(device, *buffers.skyCloudView[face], faceValues.constants);
                !committed) {
                return committed;
            }

            if (auto committed = CommitSkyCloudBlock(device, *buffers.skyCloudConstants[face],
                                                     faceValues.cloudConstants);
                !committed) {
                return committed;
            }

            SharedConstantBindings bindings(*slots_);
            if (!bindings.Bind("View", buffers.skyCloudView[face].Get()) ||
                !bindings.Bind("Scene", buffers.sceneConstants.Get()) ||
                !bindings.Bind("SkyLight", skyLightBlock.Value()) ||
                !bindings.Bind("VolumetricCloud", buffers.skyCloudConstants[face].Get()) ||
                !bindings.Bind("SkyAtmosphere", buffers.skyCaptureAtmosphere.Get()) ||
                !bindings.Bind("Fog", buffers.skyCloudFog.Get()) ||
                !bindings.Bind("CloudShadowSampling", buffers.skyCloudShadowSampling.Get()) ||
                !bindings.Bind("CloudSkyAoSampling", buffers.skyCloudSkyAoSampling.Get())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            VolumetricCloudTraceInputs trace;
            trace.traceSize = IntVec2(static_cast<int32>(size), static_cast<int32>(size));
            trace.halfDepth = farDepth.Value();
            trace.distantSkyLightLut = distantLight;
            trace.skyIrradiance = irradiance;
            trace.blueNoise = blueNoise.Value();
            for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
                trace.cloudShadowMaps[light] = inputs.cloudShadow.maps[light];
            }

            trace.lightData = lightData.Value();
            trace.shadowAtlas = source.shadowAtlas;
            trace.virtualShadows = source.virtualShadows;
            trace.aerialPerspective = aerialPerspective;
            trace.aerialPerspectiveSeparated = emptyVolume.Value();
            trace.volumetricFogIntegrated = emptyVolume.Value();
            trace.transmittanceLut = transmittanceLut;
            trace.localFogVolumeData = localFogData.Value();
            trace.localFogVolumeTiles = localFogTiles.Value();
            // CS 추적(44.5g절 VC8a)은 주인 view의 설정을 따른다(주인이 없으면 CVar 기본값).
            trace.disableCompute =
                owner != nullptr && owner->volumetricCloudSettings.disableCompute;
            auto traced = AddVolumetricCloudTracePass(
                device, handles, graph, cache, *source.importedTextures, *source.sceneParameters,
                bindings, frame.cloudMaterial, trace);
            if (!traced) {
                return Result<void>::Failure(traced.Error());
            }

            // 머티리얼에 추적 PS가 없으면(Warning 한 번 — 추적 pass) 이 face는 구름 없이 합성한다.
            cloudColors[face] = traced.Value().color;
            if (desc_.exportCaptureFaces && face == SkyCloudCaptureExportFace) {
                if (auto exported = ExportSkyCloudTexture(graph, traced.Value().color,
                                                          buffers.latestSkyCloudTraceColor);
                    !exported) {
                    return exported;
                }

                if (auto exported = ExportSkyCloudTexture(graph, traced.Value().depth,
                                                          buffers.latestSkyCloudTraceDepth);
                    !exported) {
                    return exported;
                }
            }
        }
    }

    for (uint32 face = firstFace; face < firstFace + faceCount; ++face) {
        SkyCloudComposeInputs compose;
        compose.bindings = inputs.bindings;
        compose.capture = capture;
        compose.face = face;
        compose.size = inputs.size;
        compose.exposure = inputs.exposure;
        compose.lowerHemisphere = inputs.lowerHemisphere;
        compose.cloud = cloudColors[face];
        if (auto composed = AddSkyCloudComposePass(graph, cache, *shaders_, skyLight_, compose);
            !composed) {
            return composed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
