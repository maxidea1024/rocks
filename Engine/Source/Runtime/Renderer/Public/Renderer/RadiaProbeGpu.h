#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaLightingGpu.h>
#include <Renderer/RadiaProbeLayout.h>
#include <Renderer/RadiaSceneGpu.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaSurfaceFeedback.h>
#include <Renderer/RadiaSurfaceGpu.h>

// 화면 probe를 놓고 광선을 추적해 모으는 pass들이다(Docs/Design/Renderer 37.5m절 4·5, UE
// LumenScreenProbeGather). 화면의 깊이, 객체마다의 거리장, 전역 거리장, 하늘의 순서로 추적한다.
// 렌더 lane에서만 부른다.
//
// 사용 예(장면 깊이와 HZB를 만든 뒤):
//   RadiaProbeInputs inputs;
//   inputs.layout = MakeRadiaProbeLayout(settings.probe, quality, view.renderSize);
//   ... // FindBinding으로 얻은 거리장·Radia 자원, 장면 깊이·HZB, 지난 프레임의 것
//   auto probes = AddRadiaProbePasses(frame, probeShaders, lightingShaders, inputs);
namespace rocks::render {

struct SceneGpuFrame;

// 공유 상수를 읽는 CS 하나다.
struct RadiaProbeShaderPass {
    PostShaderPass shader;
    SharedConstantSlotMap slots;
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
    RadiaProbeShaderPass composite;
    RadiaProbeShaderPass filter;
    RadiaProbeShaderPass irradiance;

    bool IsOpen() const noexcept {
        return irradiance.shader.map != nullptr;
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
    // 선형 깊이(cm)다. 장면 색과 함께 있어야 화면 추적을 한다.
    GraphTexture sceneDepth;
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct RadiaProbeInputs {
    RadiaSettings settings;
    RadiaProbeLayout layout;
    // 광선이 가는 가장 먼 거리(cm)와, 맞은 광선에 더하는 하늘의 비율이다.
    float maxTraceDistance = 20000.0f;
    float skylightLeaking = 0.0f;
    // pageObjects가 있는 view의 전역 거리장이어야 한다.
    GlobalDistanceFieldBinding globalField{};
    DistanceFieldBinding meshFields{};
    RadiaSceneBinding scene{};
    RadiaSurfaceBinding surface{};
    RadiaLightingBinding lighting{};
    // tileSize가 0이면 되먹임을 적지 않는다. 판은 늘 있어야 한다.
    RadiaFeedbackBinding feedback{};
    // View와 SkyLight가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture skyCube;
    GraphTexture blueNoise;
    // 1표본 장면 깊이와, view 사각형을 덮는 가장 가까운 깊이의 HZB(mip 0이 절반)다.
    GraphTexture sceneDepth;
    GraphTexture closestHzb;
    // Deferred의 법선과 셰이딩 모델이다. null이면 법선을 깊이에서 구한다(Forward+).
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // null이면 맞은 표면이 움직이지 않는 것으로 본다.
    GraphTexture velocity;
    RadiaProbeHistory previous{};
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
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRadiaProbes(Allocator& allocator, ShaderSet& shaders,
                                                const SharedConstantSlotTable& slots,
                                                RadiaProbeShaders& out) noexcept;

// 배치와 추적, 모으기의 pass를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그
// 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RadiaProbeTargets>
AddRadiaProbePasses(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                    const RadiaLightingShaders& lighting, const RadiaProbeInputs& inputs) noexcept;

} // namespace rocks::render
