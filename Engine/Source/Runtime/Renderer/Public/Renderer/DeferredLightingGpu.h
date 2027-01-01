#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredClosureLimit.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VolumetricCloudShadow.h>

// Deferred 조명 pass의 그래프 쪽이다(Docs/Design/Renderer 7.3절·25.4절 RS2b). 엔진 셰이더
// FullscreenTriangleVertex·DeferredLightingPixel로 SceneColor에 직접광을 가산한다(깊이 attachment
// 없음 — 깊이·GBuffer A·B·C는 SRV, 광원 데이터·grid는 버퍼 view). RendererGpu가 Deferred view마다
// GBuffer base pass 뒤에 넣는다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 pass 하나):
//   render::DeferredLightingShaders shaders;
//   if (render::OpenDeferredLighting(allocator, engineSet, slots, shaders).Error() ==
//       ErrorCode::NotFound) { /* Deferred를 쿠킹하지 않았다 — Deferred view는 그리지 않는다 */ }
//   render::DeferredLightingInputs inputs{...};
//   render::AddDeferredLightingPass(graph, cache, engineSet, shaders, inputs);

namespace rocks::render {

// 열린 조명 pass 셰이더다.
struct DeferredLightingShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;
};

// view 하나의 조명 pass 입력이다(그래프 자원 — 같은 그래프의 것).
struct DeferredLightingInputs {
    GraphTexture sceneColor;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    // GBuffer D(32.3절 RS9a1 — D가 없는 view는 CreateGBufferDEmptyTexture의 1×1 0)다.
    GraphTexture gbufferD;
    // 화면 AO(30.4절 RS7c1 — 장면 크기 R, 꺼지면 1×1 흰 텍스처)다.
    GraphTexture screenAmbientOcclusion;
    // 화면 확산 irradiance(36.4b절 VC4c — VoxelConeTracing 모드 ≥ 1, 아니면 1×1 검은 텍스처)다.
    GraphTexture screenIndirectIrradiance;
    // 간접광 볼륨의 배치와 그 world probe다(37.5p절). 볼륨 안개의 산란 pass만 읽고 null을 거부한다.
    // 볼륨이 있으면 screenIndirectIrradiance가 그 볼륨이다.
    GraphBufferView radiaTranslucency;
    GraphBufferView radiaWorldProbeTable;
    GraphBufferView radiaWorldProbeCells;
    // voxel 반사(36.4d절 VC6 — 모드 2, 아니면 1×1 0)다.
    GraphTexture screenVoxelSpecular;
    // screen-space 반사(34.2절 RS10b — 반사 합성 PS만 읽는다, 없으면 1×1 0)다.
    GraphTexture screenSpaceReflections;
    GraphBufferView lightData;
    GraphBufferView lightGrid;
    // 장면 그림자 atlas(26.7절)다.
    GraphTexture shadowAtlas;
    // 가상 그림자의 표와 풀이다(Docs/Design/VirtualShadows 8.8절). 직접광, 물 합성, 볼륨 안개가
    // 읽는다. 없는 화면도 빈 것을 준다.
    VirtualShadowReads virtualShadows;
    // sky light cube·SH 텍스처·PreintegratedGF(30.2절 RS7a2 — sky light가 없으면 검은 cube·0
    // 버퍼)다.
    GraphTexture skyLightCube;
    GraphTexture skyIrradiance;
    GraphTexture preintegratedGf;
    // 광원 profile atlas(32.14.6절 RS9e3 — slice 0 rect light LTC 표, 1부터 IES)다.
    GraphTexture lightProfileAtlas;
    // rect light source texture atlas(32.14.5절 RS9e2c)다.
    GraphTexture rectLightAtlas;
    // 반사 capture cube array(30.3절 RS7b3)다.
    GraphTexture reflectionCubeArray;
    // subsurface profile atlas(32.6.13절 RS9b2a — profile BxDF가 Load로 읽는다)다.
    GraphTexture subsurfaceProfileAtlas;
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b3 — 직접광 pass만 읽는다, 없는 광원은
    // CreateVolumetricCloudShadowBlackTexture의 1×1 검정). 직접광 pass는 null을 거부하고 반사
    // 합성 pass는 읽지 않는다.
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
    // 이종 볼륨 Beer 그림자 맵 배열(47.5e절 HV6a — 직접광 pass만 읽는다, 맵이 없는 view는
    // CreateHeterogeneousVolumeShadowMapEmpty의 1×1×1). 직접광 pass는 null을 거부한다.
    GraphTexture heterogeneousVolumeShadowMaps;
    // 이종 볼륨 AVSM 버퍼(47.5e절 HV6b — 직접광 pass만 읽는다, AVSM 맵이 없는 view는
    // CreateHeterogeneousVolumeShadowAvsmEmpty의 원소 넷). 직접광 pass는 null을 거부한다.
    GraphBufferView heterogeneousVolumeShadowAvsm;
    // 물체별 반투명 그림자 atlas(52.12절 TLV6c4 — 직접광 pass만 읽는다, 그림자가 없는 프레임은 빈
    // atlas). 직접광 pass는 null을 거부한다.
    GraphTexture translucentShadowAtlas;
    // 광선 추적 그림자 마스크(Docs/Design/RayScene 7.2절 — 직접광 pass만 읽는다, 없는 프레임은
    // CreateRayShadowMaskEmpty의 1×1×1). 직접광 pass는 null을 거부한다.
    GraphTexture rayShadowMask;
    // 가상 그림자의 화면 마스크다(Docs/Design/VirtualShadows 6.1절 — 직접광 pass만 읽는다).
    // 마스크가 없는 프레임은 FillEmptyVirtualShadowMasks의 1×1이고, 그 종류의 광원은 그림자 맵을 한
    // 번 읽는다. 직접광 pass는 null을 거부한다.
    GraphTexture virtualShadowDirectionalMask;
    GraphTexture virtualShadowLocalMask;
    // 다층 표면 화소 데이터의 단어 배열(LayeredSurface 8.7절)이다. closure 조명 PS를 연 pass만
    // 읽는다. GBuffer 조명 pass에서는 비운다.
    GraphTexture layeredSurface;
    // specular profile atlas(LayeredSurface 12.3절)다. layeredSurface와 함께 준다.
    GraphTexture specularProfileAtlas;
    // closure 조명이 더하는 빛(LayeredLight* — Shared/LayeredSurfaceLayout.h, LayeredSurface
    // 11.2절)이다. 다른 pass는 읽지 않는다.
    uint32 layeredLight = 0;
    // closure 조명 pass가 그리는 closure 번호의 구간 [처음, 끝)과, screenIndirectIrradiance와
    // screenSpaceReflections가 그 closure의 것인가다(LayeredIndirect* — LayeredSurface 14.3절).
    // 뒤의 것은 반사 pass만 읽고, 0이면 화면 전체의 값에서 어림한다.
    uint32 layeredClosureFirst = 0;
    uint32 layeredClosureEnd = LayeredClosureLimit;
    uint32 layeredIndirect = 0;
    // 참이면 더하기 전에 sceneColor를 0으로 지운다(거친 굴절의 최상층 빛 텍스처를 처음 쓸 때).
    bool clearSceneColor = false;
    // toon profile atlas(ToonShading 5절)다. Toon 조명 PS를 연 pass만 읽는다. 다른 pass에서는
    // 비운다.
    GraphTexture toonProfileAtlas;
    // view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View·SkyLight 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
};

// 엔진 집합에서 조명 pass 셰이더를 연다. clearCoatBottomNormal·irisNormal은 DeferredLightingPixel
// 퍼뮤테이션 CLEAR_COAT_BOTTOM_NORMAL·IRIS_NORMAL 값이다(32.4절 RS9a2·32.10.4절 RS9b5b — 렌더러
// 설정). 실패: 집합에 DeferredLightingPixel이 없음(렌더 경로 집합에 Deferred가 없는 쿠킹) NotFound
// — 로그 없음(호출자가 Deferred view를 만날 때 알린다), 타입은 있는데 그 퍼뮤테이션이 없음은 Log
// Error와 NotFound가 아닌 Unsupported(대체 없음), FullscreenTriangleVertex가 없거나 공유 상수·자원
// 지도를 만들 수 없음은 Log Error와 그 오류다.
// type은 DeferredLightingPixelType, ReflectionEnvironmentPixelType(34.2절 RS10a),
// DeferredDefaultLitPixelType(43.5b절 BW2) 또는 여러 겹 화소의 LayeredClosureLightingPixelType·
// LayeredClosureReflectionPixelType(LayeredSurface 8.7절), Toon 픽셀의
// DeferredToonLightingPixelType· ReflectionEnvironmentToonPixelType(ToonShading 6.5절)이다(같은
// 파라미터·퍼뮤테이션). typePermutation은 그 타입에만 있는 퍼뮤테이션 비트다
// (DeferredToonUnifiedDiffuse, ReflectionEnvironmentToonQuantization — 다른 타입은 0). 그 타입의
// 결과를 바꾸지 않는 설정은 무시한다(DeferredLightingPermutationMask).
ROCKS_RENDERER_API Result<void>
OpenDeferredLighting(Allocator& allocator, ShaderSet& shaders, const SharedConstantSlotTable& slots,
                     bool clearCoatBottomNormal, bool irisNormal, DeferredLightingShaders& out,
                     const shader::ShaderTypeName& type, uint32 typePermutation = 0) noexcept;

// view의 Deferred 직접광에 DefaultLit 전용 PS(DeferredDefaultLitPixelType — 43.5b절 BW2)를
// 쓰는가다. shadingModelMask는 view base pass 묶음의 shading model 비트
// OR(RendererSceneOutput::shadingModelMask — 비트 번호는 ShadingModel 값)이다. mask가 0이 아니고
// DefaultLit·Unlit 비트만 있으며 GBuffer D에 커스텀 데이터가 없으면 참이다(UE 모바일 Deferred
// "DefaultLit만" 경로 — ShadingModelMaskInView).
ROCKS_RENDERER_API bool DeferredLightingUsesDefaultLitPixel(uint32 shadingModelMask,
                                                            bool hasCustomData) noexcept;

// view 하나의 조명 pass를 넣는다(SceneColor Load·가산, view 사각형 viewport·scissor). 실패: 그래프
// arena·파이프라인 오류(그래프 오류로도 남는다).
// reflection이 참이면 반사 합성 pass 이름으로 기록한다(34.2절 RS10a — 같은 가산 전체 화면 PS).
// inputs.layeredSurface가 있으면 여러 겹 화소의 조명 pass다(opened가 closure 조명 PS여야 한다).
// specularProfileAtlas도 있어야 한다.
// inputs.toonProfileAtlas가 있으면 Toon 픽셀의 조명 pass다(opened가 Toon 조명 PS여야 한다). 둘을
// 함께 주면 InvalidArgument다.
ROCKS_RENDERER_API Result<void> AddDeferredLightingPass(RenderGraph& graph, PipelineCache& cache,
                                                        ShaderSet& shaders,
                                                        const DeferredLightingShaders& opened,
                                                        const DeferredLightingInputs& inputs,
                                                        bool reflection = false) noexcept;

// GBuffer D가 없는 view의 조명 pass 입력인 1×1 RGBA8Unorm 0 배열 텍스처(층 하나)를 그래프에
// 만든다(32.3절 RS9a1 — 그래프 수명, 여러 view가 같이 쓴다). 실패: 그래프 텍스처 생성·업로드 오류.
ROCKS_RENDERER_API Result<GraphTexture> CreateGBufferDEmptyTexture(RenderGraph& graph) noexcept;

} // namespace rocks::render
