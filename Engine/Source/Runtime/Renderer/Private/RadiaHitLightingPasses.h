#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RayHitGatherGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RadiaShaderTypes.h>

#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaTraceBindings.h"

// 광선을 쏘는 CS를 둘로 나누고 그 사이에서 히트를 비추는 pass들이다(Renderer 내부,
// Docs/Design/RayScene 8.4.2절).
//
// 사용 예:
//   if (ShadesHits(frame, inputs, passes, wanted, rays)) {
//       auto streams = CreateHitStreams(frame.graph, rays);
//       ... // FillHitStreams로 두 단계의 자원을 채우고 passes.record를 넣는다
//       AddHitLighting(frame, inputs, streams.Value(), rays, groups);
//       ... // passes.resolve를 넣는다
//   }
namespace rocks::render::radia_trace {

// 한 추적의 광선마다의 히트 기록, 자리, 빛이다.
struct HitStreams {
    GraphBuffer hits;
    GraphBuffer places;
    GraphBuffer lights;
};

// trace가 읽는 버퍼에 Record 단계가 쓰는 두 버퍼를 더한 이름이다.
graphics::PipelineBindingNames RecordNames(const graphics::PipelineBindingNames& trace) noexcept;

// 단계 셋을 연다. 셰이더 집합에 없거나 장치가 받지 않는 단계는 닫힌 채 두고 성공이다. 오류: 자원
// map 오류.
template <typename Parameters>
Result<void> OpenRayTracePasses(Allocator& allocator, ShaderSet& shaders,
                                const SharedConstantSlotTable& slots,
                                const shader::ShaderTypeName& type, const RayStageNames& names,
                                RadiaRayTracePasses& out) noexcept {
    struct Stage {
        uint32 permutation;
        const graphics::PipelineBindingNames& names;
        RadiaProbeShaderPass& target;
    };

    RadiaRayTracePasses opened;
    const Stage stages[] = {{RadiaRayStageTrace, names.trace, opened.trace},
                            {RadiaRayStageRecord, names.record, opened.record},
                            {RadiaRayStageResolve, names.resolve, opened.resolve}};
    for (const Stage& stage : stages) {
        auto made = OpenRayPass<Parameters>(allocator, shaders, slots, type, stage.permutation,
                                            stage.names, stage.target);
        if (!made) {
            return made;
        }
    }

    out = Move(opened);
    return Result<void>::Success();
}

// 히트를 그 자리에서 비추는가다. 거짓이면 surface cache의 빛을 읽는다. wanted는 그 기능의
// 설정이고, rays는 목록이 담을 수 있는 광선 수다. 버퍼에 담지 못하면 한 번 알리고 거짓이다.
bool ShadesHits(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                const RadiaRayTracePasses& passes, bool wanted, uint64 rays) noexcept;

Result<HitStreams> CreateHitStreams(RenderGraph& graph, uint64 rays) noexcept;

// 두 단계가 쓰고 읽는 자원을 채운다. 오류는 views.Status()가 낸다.
template <typename Parameters>
void FillHitStreams(const HitStreams& streams, radia_lighting::GraphViews& views,
                    Parameters& out) noexcept {
    out.rayHits.view = views.Read(streams.hits);
    out.rayHitPlaces.view = views.Read(streams.places);
    out.rayHitLights.view = views.Read(streams.lights);
    out.rayHitsOutput.view = views.Write(streams.hits);
    out.rayHitPlacesOutput.view = views.Write(streams.places);
}

// 적힌 히트의 표면을 구하고 비춘다. groups는 광선을 쏜 CS의 간접 인자다. paths가 여러 번 튕기라고
// 하면 매끈한 히트에서 광선을 더 쏘아 그 빛까지 streams.lights에 더한다. 오류:
// 할당·파이프라인·그래프 실패.
Result<void> AddHitLighting(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                            const HitStreams& streams, uint64 rays, const RayHitGroups& groups,
                            const HitPathSettings& paths) noexcept;

// 화면의 표면에서 떠나는 확산 광선의 목록이다(9.3.2절).
struct DiffusePathRequest {
    // 광선마다의 첫 경로(RayTracing/RayPath.rsh)다. 튕길 때마다 덮어쓴다.
    GraphBuffer paths;
    uint64 rays = 0;
    // 비추는 히트의 수다. 0이면 하늘만 본다.
    uint32 bounces = 0;
    // 첫 광선이 맞기 시작하는 거리(cm)다.
    float begin = 0.0f;
};

// 그만한 광선의 히트 기록이 장치의 버퍼에 담기는가다.
bool FitsHitStreams(const SceneGpuFrame& frame, uint64 rays) noexcept;

// 광선을 쏘아 첫 히트를 streams의 hits와 places에 적고, 튕기며 모은 빛을 lights에 더한다. lights와
// paths는 이미 채워져 있어야 한다. inputs.hitLighting이 있고 열려 있어야 한다. 오류:
// 할당·파이프라인·그래프 실패.
Result<void> AddDiffusePaths(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                             const HitStreams& streams, const DiffusePathRequest& request) noexcept;

} // namespace rocks::render::radia_trace
