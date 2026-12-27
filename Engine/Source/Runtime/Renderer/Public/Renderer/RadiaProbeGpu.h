#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/PostRadiaSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaLightingGpu.h>
#include <Renderer/RadiaProbeLayout.h>
#include <Renderer/RadiaRaySceneBinding.h>
#include <Renderer/RadiaSceneGpu.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaSurfaceFeedback.h>
#include <Renderer/RadiaSurfaceGpu.h>

// 화면 probe로 확산 간접광을 구하는 pass들이다(Docs/Design/Renderer 37.5m절 4–6, UE
// LumenScreenProbeGather). probe를 놓고, 화면의 깊이, 객체마다의 거리장, 전역 거리장, 하늘의 순서로
// 추적하고, 픽셀마다 읽어 지난 프레임과 섞는다. 렌더 lane에서만 부른다.
//
// 사용 예(장면 깊이와 HZB를 만든 뒤):
//   RadiaProbeInputs inputs;
//   inputs.layout = MakeRadiaProbeLayout(settings.probe, view.post.radia.finalGatherQuality,
//                                        view.renderSize);
//   ... // FindBinding으로 얻은 거리장·Radia 자원, 장면 깊이·HZB, 지난 프레임의 것
//   auto probes = AddRadiaProbePasses(frame, probeShaders, lightingShaders, inputs);
namespace rocks::render {

class RadiaWorldProbeGpu;
struct RadiaHitLighting;
struct SceneGpuFrame;

// 공유 상수를 읽는 CS 하나다.
struct RadiaProbeShaderPass {
    PostShaderPass shader;
    SharedConstantSlotMap slots;
};

// 하드웨어로 광선을 추적하는 CS의 단계들이다(Docs/Design/RayScene 8.4.2절). 셰이더 집합이나 장치가
// 받지 않는 것은 닫혀 있다.
struct RadiaRayTracePasses {
    // 한 번에 추적해 surface cache의 빛을 읽는다.
    RadiaProbeShaderPass trace;
    // 맞은 자리를 적고, 그 자리에서 비춘 빛을 읽어 나머지를 한다.
    RadiaProbeShaderPass record;
    RadiaProbeShaderPass resolve;
};

// 열린 CS들이다. 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaProbeShaders {
    RadiaProbeShaderPass place;
    RadiaProbeShaderPass placeExtra;
    RadiaProbeShaderPass adaptive;
    RadiaProbeShaderPass arguments;
    RadiaProbeShaderPass rays;
    RadiaProbeShaderPass screenTrace;
    RadiaProbeShaderPass compact;
    RadiaProbeShaderPass fieldTrace;
    // 하드웨어 광선 추적이다. trace가 닫혀 있으면 fieldTrace를 쓴다.
    RadiaRayTracePasses rayTrace;
    RadiaProbeShaderPass composite;
    RadiaProbeShaderPass filter;
    RadiaProbeShaderPass irradiance;
    RadiaProbeShaderPass rough;
    RadiaProbeShaderPass integrate;
    RadiaProbeShaderPass occlusion;
    // 짧은 거리 AO를 광선으로 찾는다. rayTrace와 같은 까닭으로 닫혀 있을 수 있다.
    RadiaProbeShaderPass rayOcclusion;
    RadiaProbeShaderPass temporal;

    bool IsOpen() const noexcept {
        return temporal.shader.map != nullptr;
    }
};

// 지난 프레임에서 이어 받는 것이다(그래프 자원). 없는 것은 null이고, 그러면 그것을 읽는 일을 하지
// 않는다.
struct RadiaProbeHistory {
    // probe의 위치와 필터 전의 빛이다. 배치(타일 크기와 칸 수, 격자)가 이번과 같아야 한다.
    GraphTexture probePosition;
    GraphTexture probeRadiance;
    // 장면 색과, 화면 UV를 그 텍스처의 UV로 옮기는 배율과 이동, 이번 노출로 바꾸는 배율이다.
    GraphTexture sceneColor;
    Vec2 sceneColorUvScale{1.0f, 1.0f};
    Vec2 sceneColorUvBias{0.0f, 0.0f};
    float sceneColorScale = 1.0f;
    // 선형 깊이(cm)다. 장면 색과 함께 있어야 화면 추적을 하고, gather와 함께 있어야 시간 누적을
    // 한다.
    GraphTexture sceneDepth;
    // 확산 간접광(RadiaProbeTargets::gather)이다. sceneDepth와 같은 프레임의 것이어야 한다.
    GraphTexture gather;
    // gather에 짧은 거리 AO의 칸이 있다(37.5n절 7). 거친 반사의 칸은 이번 프레임과 같아야 한다
    // (다르면 gather를 넣지 않는다).
    bool occlusion = false;
};

// 화면 probe가 읽는 world probe다(37.5n절 — Shared/RadiaWorldProbeLayout.h). 없으면 모두 null이다.
struct RadiaWorldProbeBinding {
    GraphBufferView table;
    GraphBufferView cells;
    // 테두리가 있는 빛의 atlas와, 맞은 거리의 atlas다.
    GraphTexture radiance;
    GraphTexture hitDistance;
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct RadiaProbeInputs {
    RadiaSettings settings;
    // 배치와, 그것을 만든 view 사각형의 크기다.
    RadiaProbeLayout layout;
    IntVec2 renderSize{0, 0};
    // view의 설정(PostSettings::radia)이다. finalGatherQuality는 layout을 만든 값과 같아야 한다.
    PostRadiaSettings quality{};
    // pageObjects가 있는 view의 전역 거리장이어야 한다.
    GlobalDistanceFieldBinding globalField{};
    DistanceFieldBinding meshFields{};
    RadiaRaySceneBinding rayScene{};
    // null이 아니면 광선이 맞은 자리를 머티리얼로 비춘다. 어느 기능이 그러는지는
    // RadiaRayTracingSettings::lighting이 정한다. null이면 surface cache의 빛을 읽는다.
    const RadiaHitLighting* hitLighting = nullptr;
    RadiaSceneBinding scene{};
    RadiaSurfaceBinding surface{};
    RadiaLightingBinding lighting{};
    // tileSize가 0이면 되먹임을 적지 않는다. 판은 늘 있어야 한다.
    RadiaFeedbackBinding feedback{};
    // View와 SkyLight가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture skyCube;
    GraphTexture blueNoise;
    // 1표본 장면 깊이와, view 사각형을 덮는 가장 가까운 깊이와 가장 먼 깊이의 HZB(mip 0이
    // 절반)다.
    GraphTexture sceneDepth;
    GraphTexture closestHzb;
    GraphTexture furthestHzb;
    // Deferred의 법선과 셰이딩 모델이다. null이면 법선을 깊이에서 구한다(Forward+).
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // clear coat의 coat 거칠기와 바닥 법선이다. null이면 clear coat 픽셀이 없는 것으로 본다.
    // clearCoatBottomNormal은 프로젝트가 바닥 법선을 담게 쿠킹했는가다(렌더러 32.4절).
    GraphTexture gbufferD;
    bool clearCoatBottomNormal = false;
    // null이면 맞은 표면이 움직이지 않는 것으로 본다.
    GraphTexture velocity;
    RadiaProbeHistory previous{};
    // 먼 빛을 담는 world probe다. 설정(RadiaSettings::worldProbe)이 켜져 있고 null이 아니면 화면
    // probe를 놓은 뒤 갱신해 읽는다. sceneId와 view는 그 상태의 주인이고, cameraLocation은
    // RenderView::cameraLocation이다.
    RadiaWorldProbeGpu* worldProbes = nullptr;
    RenderSceneId sceneId{};
    ViewId view{};
    Vec3d cameraLocation{0.0, 0.0, 0.0};
    // 지금 프레임 번호다(SceneGpuFrame::number).
    uint64 frameNumber = 0;
};

// 추적하고 모은 결과다(37.5m절 3). 그것을 만든 그래프에서만 쓴다.
struct RadiaProbeTargets {
    RadiaProbeLayout layout;
    GraphTexture position;
    GraphTexture normal;
    GraphBuffer counts;
    GraphBuffer pixels;
    GraphBuffer headers;
    // 뒤 pass의 간접 dispatch 인자다(Shared/RadiaProbeLayout.h의 RadiaProbe…Arguments).
    GraphBuffer arguments;
    GraphTexture rayInfo;
    GraphTexture traceRadiance;
    GraphTexture hits;
    // 칸마다의 빛(필터 전, a는 맞은 거리)이다. 다음 프레임이 광선을 고를 때 읽는다.
    GraphTexture radiance;
    // 필터한 빛으로 구한 법선 방향마다의 조도와, probe마다 움직인 광선의 비율이다.
    GraphTexture irradiance;
    GraphTexture moving;
    // 거친 반사가 방향마다 읽는, 테두리가 있는 빛이다(37.5o절 4.1 — GBuffer가 있는 view만).
    GraphTexture rough;
    // 확산 간접광(노출을 뺀 조도 ÷ π)이다. view 사각형 크기의 칸을 위에서부터 앞면, 양면 잎의
    // 뒷면, 거친 반사(roughReflection이 참일 때만 — 37.5o절 4), 짧은 거리 AO(occlusion이 참일 때만
    // — 37.5n절 7)로 쓴다. 조명 pass가 ForwardLightResources::indirectIrradiance로 읽는다.
    GraphTexture gather;
    bool roughReflection = false;
    bool occlusion = false;
    // view 사각형 크기의 선형 깊이(cm, 하늘은 0)다. 다음 프레임이 표면을 견준다.
    GraphTexture sceneDepth;
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRadiaProbes(Allocator& allocator, ShaderSet& shaders,
                                                const SharedConstantSlotTable& slots,
                                                RadiaProbeShaders& out) noexcept;

// 배치와 추적, 모으기, 적분과 시간 누적의 pass를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면
// InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RadiaProbeTargets>
AddRadiaProbePasses(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                    const RadiaLightingShaders& lighting, const RadiaProbeInputs& inputs) noexcept;

// 이미 구한 probe로 다른 표면의 확산 간접광을 하나 더 구한다(LayeredSurface 14.2절). 적분과 짧은
// 거리 AO, 시간 누적만 한다. probes는 AddRadiaProbePasses의 결과이고, inputs는 그때의 것에서
// gbufferA, gbufferB, gbufferD와 previous.gather만 그 표면의 것으로 바꾼 것이다. 돌려주는 것은 그
// 표면의 RadiaProbeTargets::gather이고 칸의 배치는 probes의 것과 같다. 오류: probes에 거친 반사가
// 없거나(GBuffer 없이 구한 view) 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddRadiaSurfaceGatherPasses(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                            const RadiaProbeInputs& inputs,
                            const RadiaProbeTargets& probes) noexcept;

// 화면 probe 없이 구한 확산 간접광을 마무리한다(Docs/Design/RayScene 9.3.4절): 짧은 거리 AO를
// 구하고 지난 프레임과 섞는다. integrated는 RadiaProbeIntegrateCompute의 결과와 같은 배치다(짧은
// 거리 AO의 칸은 없고, 거친 반사의 칸은 inputs.gbufferA가 있을 때만 있다). inputs에는 화면의
// 텍스처와 settings, quality, layout, previous의 gather와 sceneDepth만 있으면 된다. 결과는 gather와
// sceneDepth, occlusion, roughReflection만 채운다. 오류: 입력이 비었거나 열지 않은 셰이더면
// InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RadiaProbeTargets>
AddRadiaGatherTemporalPasses(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                             const RadiaProbeInputs& inputs, GraphTexture integrated) noexcept;

} // namespace rocks::render
