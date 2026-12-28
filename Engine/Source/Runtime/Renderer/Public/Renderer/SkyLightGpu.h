#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/LightGrid.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <Renderer/SkyLight.h>

// sky light capture의 그래프 쪽이다(Docs/Design/Renderer 30.2절 RS7a1 — UE 5.8
// ReflectionEnvironmentRealTimeCapture.cpp). 장면마다 view 그리기 전에: capture CS(하늘·안개·아래
// 반구 → capture cube mip 0) → 축소 CS(mip 1..) → 필터 CS(convolved cube 모든 mip) → SH
// CS(convolved cube → irradiance 8×1 텍스처). cube는 RGBA16Float, irradiance는 RGBA32Float다.
// 셰이더는 /Engine/Private/Sky/SkyLightCapture.rsf, CPU 참조는 Renderer/SkyLight.h다.
//
// 사용 예(엔진 집합을 열 때 한 번, capture하는 프레임마다):
//   render::SkyLightShaders shaders;
//   render::OpenSkyLight(allocator, engineSet, slots, shaders);
//   render::SkyLightCaptureInputs in;  in.bindings = &captureBindings;  in.size = 128;  ...
//   auto captured = render::AddSkyLightCapturePasses(graph, cache, engineSet, shaders, in);
namespace rocks::render {

// sky light capture cube 크기 범위(30.2절 — SH mip log₂N − 4 ≥ 0, 상한은 Rocks 선택)와 SH가 읽는
// face 크기(UE 16×16 — log₂ 4)다.
inline constexpr uint32 MinSkyLightCubemapResolution = 16;
inline constexpr uint32 MaxSkyLightCubemapResolution = 1024;
inline constexpr uint32 SkyIrradianceSourceSizeLog2 = 4;
// sky light cube·irradiance 형식이다.
inline constexpr graphics::PixelFormat SkyLightCubeFormat = graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat SkyIrradianceFormat = graphics::PixelFormat::RGBA32Float;

// capture cube 크기다: 2의 거듭제곱으로 올리고 [16, 1024]로 자른다(0은 기본 128). clamped는 원래
// 값이 범위 밖이었는지다(호출자가 Warning 한 번).
ROCKS_RENDERER_API uint32 ResolveSkyLightCubemapResolution(uint32 requested,
                                                           bool& clamped) noexcept;

// 셰이딩의 sky light cube 샘플러(UE SF_Trilinear clamp — 30.2절 RS7a2)다.
ROCKS_RENDERER_API graphics::SamplerDesc SkyLightCubeSampler() noexcept;

// 크기 size인 convolved cube의 설명(TextureCube, mip 사슬 전체, Storage)이다. 만들 때와 다음 프레임
// import(GraphImportOptions의 mip·면 수 — SkyLightCubeImportOptions)가 같은 값을 쓴다.
ROCKS_RENDERER_API graphics::TextureDesc SkyLightConvolvedCubeDesc(uint32 size) noexcept;

// 이전 프레임에 export한 convolved cube를 import할 때의 선언(mip 사슬·6면)이다.
ROCKS_RENDERER_API GraphImportOptions SkyLightCubeImportOptions(uint32 size) noexcept;

// cube 크기 N의 mip 수(log₂N + 1 — UE CeilLogTwo(N) + 1)다.
ROCKS_RENDERER_API uint32 SkyLightCubeMipCount(uint32 size) noexcept;

// 열린 sky light capture 셰이더다(CS 넷 — capture·축소·필터·SH 순).
struct SkyLightShaders {
    // sky light CS 넷 + 반사 capture CS 둘(30.3절 RS7b2 — face 옮기기·배열 복사) + 지정 cube 복사
    // CS(30.3절 RS7b5b) + 반사 capture 평균 밝기 CS(30.6.8절 RS7e3) + 조도 행 옮기기 CS(30.6.12절 —
    // 엔진 집합에 없을 수 있다)다.
    static constexpr uint32 Count = 9;
    uint32 entries[Count] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                             NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                             NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[Count];
    UniquePtr<ShaderResourceMap> resources[Count];
    // 실시간 capture 구름 합성 PS(44.5f절 VC6d1 — FullscreenTriangleVertex와 짝)다.
    FullscreenPixelShader cloudCompose;
};

// capture 입력이다(그래프 자원 — 같은 그래프의 것).
struct SkyLightCaptureInputs {
    // View·SkyAtmosphere·Fog 상수(capture 위치 값 — 대기가 없으면 0 상수, 안개가 없으면
    // NoHeightFogConstants)가 묶인 묶음이다.
    const SharedConstantBindings* bindings = nullptr;
    // 대기 LUT 셋(대기가 없으면 null — 1×1 검은 텍스처를 대신 묶는다)이다. 먼 하늘빛 LUT는 capture
    // 안개의 하늘 ambient(28.8절 RS5g)다.
    GraphTexture transmittanceLut{};
    GraphTexture multiScatteringLut{};
    GraphTexture distantSkyLightLut{};
    // 대기 ray march가 곱하는 대기 광원 0·1의 구름 그림자(44.5d절 VC4b5b — 맵 공간 주인 view의 맵
    // 둘, 없는 광원은 검정 1×1, 표본 값은 capture 위치 기준 CloudShadowSamplingConstants를 올린
    // buffer view)와 광원 0 다중 산란에 곱하는 구름 sky AO 맵(44.5e절 VC5b — 주인 view의 맵, 없으면
    // 검정 1×1)이다. capture CS를 돌릴 때(지정 cube 아님) 넷 모두 있어야 한다.
    SkyAtmosphereCloudShadow cloudShadow{};
    // cube 크기(ResolveSkyLightCubemapResolution 결과)와 capture 노출(30.2절 — real-time 2⁻⁴)이다.
    uint32 size = 0;
    float exposure = 1.0f;
    bool atmosphere = false;
    bool fog = false;
    // 아래 반구 색(rgb — 노출 전)과 덮는 비율(w — 음수면 덮지 않음)이다.
    Vec4 lowerHemisphere{0.0f, 0.0f, 0.0f, -1.0f};
    // 지정 cube(30.3절 RS7b5b — ImportSkyLightSpecifiedCubemap)다. null이 아니면 capture CS 대신
    // 복사 CS가 capture cube mip 0을 채운다(대기·안개·노출은 쓰지 않는다). 회전은 도(Z축)다.
    GraphTexture specifiedCubemap{};
    float sourceCubemapAngle = 0.0f;
    // capture CS가 쓸 capture cube(시간 분할 — 43.5e절 BW4, 이전 프레임에 만든 것)다. null이면
    // 새로 만든다. 면 [firstFace, firstFace + faceCount)만 찍는다(지정 cube 복사는 늘 여섯 면).
    GraphTexture captureTarget{};
    uint32 firstFace = 0;
    uint32 faceCount = CubeFaceCount;
};

// 실시간 capture 구름 합성 입력이다(44.5f절 VC6d1 — UE ApplyLowerHemisphereColor pass). capture는
// capture cube(RenderTarget | Storage — AddSkyCapturePass가 만든 것)이고 face의 mip 0에 그린다.
// cloud는 그 face의 저해상도 구름(휘도, 투과율 — null이면 구름 없음)이다. 아래 반구는
// SkyLightCaptureInputs와 같다(w 음수면 덮지 않음).
struct SkyCloudComposeInputs {
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture capture{};
    uint32 face = 0;
    uint32 size = 0;
    float exposure = 1.0f;
    Vec4 lowerHemisphere{0.0f, 0.0f, 0.0f, -1.0f};
    GraphTexture cloud{};
};

// capture 결과다: capture cube(원본 + 축소 mip), convolved cube(필터 — 셰이딩이 읽는다),
// irradiance 텍스처(8×1 — SH 7 + 평균 밝기). 호출자가 export한다.
struct SkyLightCaptureOutputs {
    GraphTexture capture;
    GraphTexture convolved;
    GraphTexture irradiance;
};

// 엔진 집합에서 CS 넷을 연다. 실패: 타입 없음(엔진 셰이더 쿠킹이 오래됨) NotFound, 지도 생성 실패 —
// 모두 Log Error와 그 오류. 조도 행 옮기기 CS만은 없어도 성공한다(Log Error 한 번 —
// AddSkyIrradianceRowsPass가 null을 준다).
ROCKS_RENDERER_API Result<void> OpenSkyLight(Allocator& allocator, ShaderSet& shaders,
                                             const SharedConstantSlotTable& slots,
                                             SkyLightShaders& out) noexcept;

// capture CS 하나를 넣는다(capture cube를 만들고 mip 0을 쓴다 — 하늘·안개만, 아래 반구는
// AddSkyCloudComposePass 몫). 실패: bindings null·크기 범위 밖·
// 구름 그림자 맵 둘 또는 표본 buffer 없음 InvalidArgument(Log Error), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddSkyCapturePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                  const SkyLightShaders& opened, const SkyLightCaptureInputs& inputs) noexcept;

// 실시간 capture 구름 합성 PS 하나를 넣는다(44.5f절 VC6d1): capture cube face mip 0에 rgb = out.rgb
// + dst × out.a(UE ApplyLowerHemisphereColorPS — 알파는 쓰지 않는다). 구름도 아래 반구도 없으면
// 넣지 않는다(UE :976). 실패: bindings null·capture null·face 6 이상·크기 범위 밖
// InvalidArgument(Log Error), 그래프·파이프라인 오류.
//
// 사용 예(face마다 — 구름 추적 결과를 합성):
//   render::SkyCloudComposeInputs compose;
//   compose.bindings = &bindings; compose.capture = capture; compose.face = face;
//   compose.size = 128; compose.exposure = 1.0f / 16.0f; compose.cloud = cloudColor;
//   render::AddSkyCloudComposePass(graph, cache, engineSet, opened, compose);
ROCKS_RENDERER_API Result<void>
AddSkyCloudComposePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const SkyLightShaders& opened, const SkyCloudComposeInputs& inputs) noexcept;

// 지정 cube 복사 CS 하나를 넣는다(capture cube를 만들고 mip 0을 쓴다 — UE
// CopyCubemapToCubeFaceColorPS, 30.3절 RS7b5b). inputs.specifiedCubemap이 원본이다. 실패: bindings
// null·크기 범위 밖·원본 null InvalidArgument(Log Error), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddSkyCubemapCopyPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                      const SkyLightShaders& opened, const SkyLightCaptureInputs& inputs) noexcept;

// 게임 lane이 보낸 지정 cube(lane 텍스처 handle)를 그래프에 들인다(선언: mips mip × 6면). 장치가
// 구성을 알려 주면 면의 수를 import 앞에서 대조한다 — import의 대조는 그래프 전체를 실패로 만들어,
// 이 cube 하나 때문에 프레임이 사라진다. mip 수는 보낸 뒤에 스트리밍이 바꿀 수 있어 장치의 값을
// 쓴다. 실패: null 참조·mips 0·면이 여섯이 아님 InvalidArgument(Log Error — 그래프는 그대로 쓸 수
// 있다), import 오류(Ready가 아닌 handle 등).
ROCKS_RENDERER_API Result<GraphTexture>
ImportSkyLightSpecifiedCubemap(const graphics::Device& device, RenderHandleTable& handles,
                               RenderGraph& graph, RenderTextureRef cubemap, uint32 mips) noexcept;

// capture cube의 mip 1..을 앞 mip에서 만든다(mip 0은 채워져 있어야 한다). size는 cube 크기다.
ROCKS_RENDERER_API Result<void>
AddSkyCubeDownsamplePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const SkyLightShaders& opened, const SharedConstantBindings& bindings,
                           GraphTexture capture, uint32 size,
                           graphics::Filter sourceFilter = graphics::Filter::Point) noexcept;

// capture cube에서 convolved cube(모든 mip)를 만든다.
ROCKS_RENDERER_API Result<GraphTexture>
AddSkyCubeFilterPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const SkyLightShaders& opened, const SharedConstantBindings& bindings,
                       GraphTexture capture, uint32 size) noexcept;

// convolved cube의 mip [firstMip, firstMip + mipCount), 면 [firstFace, firstFace + faceCount)만
// capture cube에서 필터한다(시간 분할 — 43.5e절 BW4). 실패: 크기·범위 밖 InvalidArgument(Log
// Error), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddSkyCubeFilterRange(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                      const SkyLightShaders& opened, const SharedConstantBindings& bindings,
                      GraphTexture capture, GraphTexture convolved, uint32 size, uint32 firstMip,
                      uint32 mipCount, uint32 firstFace, uint32 faceCount) noexcept;

// convolved cube의 mip log₂N − 4에서 irradiance 텍스처를 만든다.
ROCKS_RENDERER_API Result<GraphTexture>
AddSkyIrradiancePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                     const SkyLightShaders& opened, const SharedConstantBindings& bindings,
                     GraphTexture convolved, uint32 size) noexcept;

// 조도 텍스처(AddSkyIrradiancePass 결과) 여덟 칸을 float bit 그대로 새 버퍼(R32Uint 32칸)에
// 옮긴다(30.6.12절). 구운 조명 정책이 있는 Forward+ pass는 텍스처 자리를 아끼려고 조도를 광원
// 데이터 버퍼에서 읽는다. 셰이더가 엔진 집합에 없으면 null 버퍼다(OpenSkyLight가 이미 알렸다). 공유
// 상수를 읽지 않는다.
//
// 사용 예:
//   auto rows = render::AddSkyIrradianceRowsPass(graph, cache, engineSet, opened, bindings,
//                                                irradiance);
//   render::AddSkyIrradianceUploadPass(graph, rows.Value(), view.lightGrid, lightData);
ROCKS_RENDERER_API Result<GraphBuffer>
AddSkyIrradianceRowsPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const SkyLightShaders& opened, const SharedConstantBindings& bindings,
                         GraphTexture irradiance) noexcept;

// 옮긴 버퍼를 grid의 조도 행(ViewLightGrid::skyIrradianceStart)에 복사한다. lightData는 그 grid를
// 올린 버퍼다. rows가 null이면 아무것도 하지 않는다(행은 0으로 남는다).
ROCKS_RENDERER_API Result<void> AddSkyIrradianceUploadPass(RenderGraph& graph, GraphBuffer rows,
                                                           const ViewLightGrid& grid,
                                                           GraphBuffer lightData) noexcept;

// 네 단계를 차례로 넣는다. 지정 cube가 아니고 아래 반구를 덮으면(w ≥ 0) capture CS 뒤 face마다
// 구름 없는 합성 PS가 덮는다(44.5f절 VC6d1 — 구름까지 합성하려면 AddSkyCapturePass·
// AddSkyCloudComposePass·AddSkyLightFilterPasses를 따로 부른다).
ROCKS_RENDERER_API Result<SkyLightCaptureOutputs>
AddSkyLightCapturePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const SkyLightShaders& opened,
                         const SkyLightCaptureInputs& inputs) noexcept;

// sky capture cube(TextureCube, mip 사슬, RenderTarget | Storage — 구름 합성 PS가 face에 그린다)를
// 만든다. 장면 capture sky(30.3절 RS7b5c2)는
// capture view의 face 옮기기(AddReflectionCaptureFacePass)가 mip 0을 채운다.
// 실패: 크기 범위 밖 InvalidArgument(Log Error), 그래프 오류.
ROCKS_RENDERER_API Result<GraphTexture> CreateSkyLightCaptureCube(RenderGraph& graph,
                                                                  uint32 size) noexcept;

// mip 0이 채워진 capture cube에 원본 뒤 단계(축소·필터·SH — 30.2절)를
// 넣는다(AddSkyLightCapturePasses의 뒤 셋). 실패는 각 단계와 같다.
ROCKS_RENDERER_API Result<SkyLightCaptureOutputs>
AddSkyLightFilterPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const SkyLightShaders& opened, const SharedConstantBindings& bindings,
                        GraphTexture capture, uint32 size) noexcept;

// 반사 capture(Docs/Design/Renderer 30.3절 RS7b2)의 GPU 단계다. capture cube(scratch — 크기 size,
// mip 사슬)에 face view 장면 색을 옮기고(AddReflectionCaptureFacePass, face마다), bilinear
// 축소(AddSkyCubeDownsamplePasses sourceFilter Bilinear) 뒤 trilinear 필터 결과를 장면 cube array의
// slot 층(slot × 6 …)에 쓴다 (AddReflectionCaptureFilterPasses). 배열을 키울 때는 옛 층을 새 배열로
// 복사한다 (AddReflectionCaptureArrayCopyPasses). 실패는 그래프·파이프라인 오류(Log Error 뒤
// 반환)다.

// 반사 capture face 옮기기 입력이다.
struct ReflectionCaptureFaceInputs {
    const SharedConstantBindings* bindings = nullptr;
    // face view의 장면 색(RGBA16Float)과 깊이(reversed-Z)다. 크기는 size × size다.
    GraphTexture sceneColor{};
    GraphTexture sceneDepth{};
    // CreateReflectionCaptureScratch가 만든 capture cube다.
    GraphTexture scratch{};
    uint32 face = 0;
    uint32 size = 0;
    // device z → view z 계수다(z = depthScale ÷ (device + depthOffset)). 무한 원평면은 (near,
    // 0)이고 먼 평면을 준 view(53.9절)는 투영 행렬 값이다 — SetReflectionCaptureDepth가 채운다.
    float depthScale = 0.0f;
    float depthOffset = 0.0f;
    bool skyLightPresent = false;
    float skyDistanceThreshold = 0.0f;
    // 아래 반구 색(rgb)과 덮는 비율(w — 음수면 덮지 않음)이다. 장면 capture sky(30.3절 RS7b5c2 —
    // UE CopySceneColorToCubeFaceColorPS의 sky light 몫)만 쓰고, 반사 capture는 −1이다.
    Vec4 lowerHemisphere{0.0f, 0.0f, 0.0f, -1.0f};
};

// face view의 투영(행 벡터 viewToClip)에서 깊이 계수를 채운다.
ROCKS_RENDERER_API void SetReflectionCaptureDepth(const Mat4d& viewToClip,
                                                  ReflectionCaptureFaceInputs& inputs) noexcept;

// 1층 검은 cube array(1×1, mip 하나, 0으로 올림 — capture가 없을 때 셰이딩 자리, 30.3절 RS7b3)를
// 만든다.
ROCKS_RENDERER_API Result<GraphTexture>
CreateReflectionCaptureBlackArray(RenderGraph& graph) noexcept;

// capture cube(TextureCube RGBA16Float, mip 사슬, Storage)를 만든다.
ROCKS_RENDERER_API Result<GraphTexture> CreateReflectionCaptureScratch(RenderGraph& graph,
                                                                       uint32 size) noexcept;

// 장면 cube array 설명(TextureCubeArray RGBA16Float, mip 사슬, Storage, cube 수 cubes)과 import
// 선언이다.
ROCKS_RENDERER_API graphics::TextureDesc ReflectionCaptureArrayDesc(uint32 size,
                                                                    uint32 cubes) noexcept;
ROCKS_RENDERER_API GraphImportOptions ReflectionCaptureArrayImportOptions(uint32 size,
                                                                          uint32 cubes) noexcept;

ROCKS_RENDERER_API Result<void>
AddReflectionCaptureFacePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const SkyLightShaders& opened,
                             const ReflectionCaptureFaceInputs& inputs) noexcept;

ROCKS_RENDERER_API Result<void>
AddReflectionCaptureFilterPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                 const SkyLightShaders& opened,
                                 const SharedConstantBindings& bindings, GraphTexture scratch,
                                 uint32 size, GraphTexture cubeArray, uint32 slot) noexcept;

// 축소가 끝난 capture cube(1×1 mip까지 채운 것)의 평균 밝기를 재어 brightness의 slot 자리에
// 쓴다(30.6.8절 RS7e3 — UE ComputeAverageBrightness: 여섯 면의 평균 × 0.3333의 합). UE처럼 알파를
// 곱하기 전의 색으로 재야 하므로, 하늘을 뺀 capture는 하늘을 빼지 않고 옮긴 cube를 넘긴다.
// brightness는 CreateReflectionBrightnessBuffer(ReflectionBrightnessGpu.h)로 만든다. 공유 상수를
// 읽지 않는다. 실패는 필터 단계와 같다.
ROCKS_RENDERER_API Result<void>
AddReflectionCaptureBrightnessPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const SkyLightShaders& opened,
                                   const SharedConstantBindings& bindings, GraphTexture cube,
                                   uint32 size, GraphBuffer brightness, uint32 slot) noexcept;

// 지정 cube 반사 capture(30.3절 RS7b5c)다. 원본(ImportSkyLightSpecifiedCubemap으로 들인 cube)을
// Z축으로 angleDegrees(도) 돌려 capture cube mip 0에 복사하고(AddSkyCubemapCopyPass — 아래 반구
// 없음, UE capture 복사는 bIsSkyLight 거짓), bilinear 축소 뒤 trilinear 필터 결과를 cubeArray의
// slot 층에 쓰고 평균 밝기를 brightness에 남긴다(face 찍기 경로와 같은 뒤 단계). 복사·축소·필터는
// 공유 상수를 읽지 않는다. 실패는 AddSkyCubemapCopyPass·필터 단계와 같다.
ROCKS_RENDERER_API Result<void> AddReflectionCaptureCubemapPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, const SkyLightShaders& opened,
    const SharedConstantBindings& bindings, GraphTexture cubemap, float angleDegrees, uint32 size,
    GraphTexture cubeArray, GraphBuffer brightness, uint32 slot) noexcept;

// cubeArray의 slot 층(모든 mip)을 검고 투명하게(0) 쓴다 — 셰이딩이 읽는 slot을 채우지 못했을 때
// 기여하지 않게(α 0, 30.3절 RS7b5c). 1×1 검은 cube를 필터 단계로 쓴다. 실패는 필터 단계와 같다.
ROCKS_RENDERER_API Result<void>
AddReflectionCaptureClearPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                const SkyLightShaders& opened,
                                const SharedConstantBindings& bindings, uint32 size,
                                GraphTexture cubeArray, uint32 slot) noexcept;

ROCKS_RENDERER_API Result<void>
AddReflectionCaptureArrayCopyPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const SkyLightShaders& opened,
                                    const SharedConstantBindings& bindings, GraphTexture source,
                                    GraphTexture target, uint32 cubes, uint32 size) noexcept;

} // namespace rocks::render
