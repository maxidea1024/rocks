#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RadiaTranslucencyLayout.h>

// 반투명과 볼륨 안개가 받는 간접광 볼륨의 pass다(Docs/Design/Renderer 37.5p절, UE
// LumenTranslucencyVolumeLighting). 볼륨이 읽을 world probe를 갱신하고, 칸마다 추적해 이웃 칸과
// 지난 프레임에 섞는다. 렌더 lane에서만 부른다.
//
// 사용 예:
//   RadiaTranslucencyInputs inputs;
//   inputs.trace = &probeInputs;          // 화면 probe의 입력
//   inputs.worldProbes = &volumeProbes;   // 화면 probe의 것과 다른 캐시
//   auto made = AddRadiaTranslucencyPasses(frame, shaders, lightingShaders, inputs);
//   ... made.Value().binding을 조명 자원에 넣는다 ...
namespace rocks::render {

class RadiaWorldProbeGpu;
class RenderGraph;
struct SceneGpuFrame;

// 열린 CS들이다. 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaTranslucencyShaders {
    RadiaProbeShaderPass mark;
    RadiaProbeShaderPass trace;
    // 하드웨어 광선 추적이다. 셰이더 집합이나 장치가 받지 않으면 닫혀 있고 trace를 쓴다.
    RadiaProbeShaderPass rayTrace;
    RadiaProbeShaderPass filter;
    RadiaProbeShaderPass temporal;
    RadiaProbeShaderPass pack;

    bool IsOpen() const noexcept {
        return pack.shader.map != nullptr;
    }
};

struct RadiaTranslucencyInputs {
    // 화면 깊이와 가장 먼 깊이의 HZB, 거리장, surface cache, 하늘, 설정이다. 화면의 표면과 지난
    // 장면은 읽지 않는다. pass를 넣는 동안만 읽는다.
    const RadiaProbeInputs* trace = nullptr;
    // 이 볼륨만 쓰는 캐시다. null이거나 설정에서 껐으면 광선을 끝까지 추적한다.
    RadiaWorldProbeGpu* worldProbes = nullptr;
    // 비어 있지 않아야 한다.
    RadiaTranslucencyLayout layout;
    // 지난 프레임의 RadiaTranslucencyTargets::accumulated다. 배치가 이번과 같아야 한다. null이면
    // 이력이 없다.
    GraphTexture previous;
    // 앞층의 깊이(장치 깊이)와 그 표면의 반사 층(RadiaReflectionTargets::layer)이다. 둘 다 장면
    // 버퍼와 같은 크기다. null이면 앞층이 없다(37.5r절).
    GraphTexture frontLayerDepth;
    GraphTexture frontLayerReflection;
};

// 조명 자원(ForwardLightResources)에 넣는 것이다.
struct RadiaTranslucencyBinding {
    // 볼륨 안개가 indirectIrradiance로 읽는, 시간 누적 전의 볼륨이다. 볼륨이 없으면 null이다.
    GraphTexture volume;
    // 반투명이 indirectIrradiance로 읽는, 누적한 볼륨과 world probe의 빛, 앞층의 반사다. 볼륨이
    // 없으면 null이다.
    GraphTexture lighting;
    // 배치와, world probe의 표와 칸이다. 볼륨이 없어도 늘 있다.
    GraphBufferView grid;
    GraphBufferView probeTable;
    GraphBufferView probeCells;
};

// 결과다. 그것을 만든 그래프에서만 쓴다.
struct RadiaTranslucencyTargets {
    RadiaTranslucencyLayout layout;
    // 다음 프레임이 읽는 볼륨이다. 누적하지 않으면 null이다.
    GraphTexture accumulated;
    // 다음 프레임이 읽는 앞층의 선형 깊이다. 앞층이 없으면 null이다.
    GraphTexture frontLayerDepth;
    RadiaTranslucencyBinding binding;
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRadiaTranslucency(Allocator& allocator, ShaderSet& shaders,
                                                      const SharedConstantSlotTable& slots,
                                                      RadiaTranslucencyShaders& out) noexcept;

// 볼륨이 없는 view가 묶는 것이다. slice 수가 0이라 셰이더가 하늘과 capture를 쓴다.
ROCKS_RENDERER_API Result<RadiaTranslucencyBinding>
MakeEmptyRadiaTranslucency(RenderGraph& graph) noexcept;

// 볼륨을 만드는 pass를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RadiaTranslucencyTargets>
AddRadiaTranslucencyPasses(const SceneGpuFrame& frame, const RadiaTranslucencyShaders& shaders,
                           const RadiaLightingShaders& lighting,
                           const RadiaTranslucencyInputs& inputs) noexcept;

} // namespace rocks::render
