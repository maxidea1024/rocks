#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaProbeGpu.h>
#include <RendererShaders/RadiaProbeShaderParameters.h>
#include <ShaderCore/ShaderType.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaRayBindings.h"

// 화면 probe와 반사가 함께 쓰는, 광선을 추적하는 CS들의 자원과 상수다(Renderer 내부,
// Docs/Design/Renderer 37.5m절 4·37.5o절 5).
namespace rocks::render::radia_trace {

// 거리장을 추적하는 CS가 읽는 버퍼의 이름이다(열여섯을 다 쓴다).
graphics::PipelineBindingNames FieldNames() noexcept;

// read에, 추적하는 CS가 쓰는 자원의 이름을 더한다. read는 읽는 버퍼의 이름만 담고 있어야 한다.
graphics::PipelineBindingNames TraceNames(const graphics::PipelineBindingNames& read) noexcept;

// world probe가 없을 때 묶는 것이다. 표의 clipmap 수가 0이라 나머지는 읽지 않는다.
Result<RadiaWorldProbeBinding> MakeEmptyWorldProbes(RenderGraph& graph) noexcept;

// 화면의 표면, 지난 장면, 거리장, surface cache, 하늘, world probe, 되먹임 판을 채운다. missing은
// 없는 입력의 자리다(표지가 꺼져 있어 읽지 않는다). 오류는 views.Status()가 낸다.
void FillInputs(const RadiaProbeInputs& inputs, const RadiaWorldProbeBinding& worldProbes,
                GraphTexture missing, radia_lighting::GraphViews& views,
                RadiaProbeParameters& out) noexcept;

// 막힌 광선에 더하는 하늘이다(PostRadiaSettings::skylightLeaking). amount는 비율이고, 이
// 거리(cm)에서 다 더한다.
struct SkyLeak {
    Vec3 amount;
    float fullDistance = 0.0f;
};

SkyLeak SkyLeakOf(const RadiaProbeInputs& inputs) noexcept;

// probeControl.y의 표지 가운데 화면의 표면과 지난 장면의 것이다.
uint32 FlagsOf(const RadiaProbeInputs& inputs) noexcept;

// ---- 하드웨어 광선 추적(Docs/Design/RayScene 5장) ----

// 화면 probe와 반사의 광선을 추적하는 CS가 단계마다 쓰는 자원의 이름이다.
struct RayStageNames {
    graphics::PipelineBindingNames trace;
    graphics::PipelineBindingNames record;
    graphics::PipelineBindingNames resolve;
};

RayStageNames RayNames() noexcept;

// 광선을 추적하는 CS를 연다. 셰이더 집합에 없거나 장치가 받지 않으면 out을 닫힌 채 두고 성공이다.
// 오류: 자원 map 오류.
template <typename Parameters>
Result<void> OpenRayPass(Allocator& allocator, ShaderSet& shaders,
                         const SharedConstantSlotTable& slots, const shader::ShaderTypeName& type,
                         uint32 permutation, const graphics::PipelineBindingNames& names,
                         RadiaProbeShaderPass& out) noexcept {
    RadiaProbeShaderPass opened;
    auto made = radia_probe::OpenPass<Parameters>(allocator, shaders, slots, type, permutation,
                                                  names, opened);
    if (made && shaders.EntryFeaturesSupported(opened.shader.entry)) {
        out = Move(opened);
    }

    return IgnoreMissingRayPass(made);
}

// 화면 probe나 반사가 광선 추적을 쓰는가다. 거짓이면 거리장을 추적한다. feature는 그 기능의
// 설정이다.
bool ProbesTraceRays(const RadiaProbeInputs& inputs, const RadiaRayTracePasses& passes,
                     bool feature) noexcept;

// 히트에서 다시 튕기는 광선의 규칙이다(Docs/Design/RayScene 8.4.7절). bounces가 1이면 튕기지
// 않는다.
struct HitPathSettings {
    uint32 bounces = 1;
    // 지나온 표면의 거칠기를 쌓은 값이 상한을 넘으면 그만둔다. 상한 앞의 이 폭에서 서서히 옅어진다.
    float maxRoughness = 0.0f;
    float roughnessFade = 1.0f;
    // GGX 표본에서 꼬리를 자르는 비율이다.
    float samplingBias = 0.0f;
};

// 광선 목록 하나의 추적이다.
struct RayTraceRequest {
    const RadiaRayTracePasses& passes;
    // 단계마다의 pass 이름이다.
    TraceScopeName& trace;
    TraceScopeName& record;
    TraceScopeName& resolve;
    // 목록의 간접 인자와, 목록이 담을 수 있는 광선 수다.
    GraphBuffer arguments;
    uint64 rays = 0;
    // 히트를 그 자리에서 비추라는 설정(RadiaRayLightingOf)과, 그 히트에서 다시 튕기는 규칙이다.
    bool shadesHits = false;
    HitPathSettings paths;
};

// 목록의 광선을 추적하는 CS들을 넣는다. parameters와 constants는 거리장을 추적하는 CS의 것이다.
Result<void> AddRayTracePasses(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                               const RadiaProbeParameters& parameters,
                               const RadiaProbeConstants& constants,
                               const RayTraceRequest& request) noexcept;

// probePreviousColor, probeField, probeFeedback, probeScale을 채운다. 나머지는 부르는 쪽이 정한다.
RadiaProbeConstants MakeConstants(const RadiaProbeInputs& inputs) noexcept;

} // namespace rocks::render::radia_trace
