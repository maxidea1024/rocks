#pragma once

#include <Graphics/DeviceTypes.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>
#include <Renderer/SlottedCompute.h>

namespace rocks::render {

class PipelineCache;
class ShaderSet;

// light grid CS 파이프라인 넷이다(Docs/Design/Renderer 24.4절 RS1c2 — 첫 AddScenePasses가 만든다).
struct LightGridPipelines {
    bool ready = false;
    SlottedComputePipeline count;
    SlottedComputePipeline scanGroup;
    SlottedComputePipeline scanAdd;
    SlottedComputePipeline write;
    // 넘침 진단(53.4절)이다.
    SlottedComputePipeline feedback;
};

// 엔진 셰이더 집합에서 파이프라인 넷을 만든다. 오류: 셰이더 항목이 없음(NotFound — Log Error),
// 파이프라인 생성 오류.
ROCKS_RENDERER_API Result<void> PrepareLightGridPipelines(ShaderSet& shaders, PipelineCache& cache,
                                                          LightGridPipelines& out) noexcept;

// uint32 원소의 typed(R32Uint) 그래프 버퍼와 읽기·쓰기 view다.
struct UintBuffer {
    GraphBuffer buffer;
    GraphBufferView read;
    GraphBufferView write;
};

// elements개(최소 1)의 UintBuffer를 만든다(용도 ShaderRead | ShaderWrite). 오류: 그래프 생성 실패.
ROCKS_RENDERER_API Result<UintBuffer> CreateUintBuffer(RenderGraph& graph, uint32 elements,
                                                       const char* name) noexcept;

// input(R32Uint, count개)의 배타 prefix scan을 그래프에 더한다(light grid scan CS 둘 — 그룹 scan →
// 그룹 합 scan → 더하기, 원자 연산 없음, 24.4절·27.4절). 결과 버퍼는 count개다. 오류: 단계
// 상한(그룹 128의 8단) CapacityExceeded, 그래프 생성 실패.
ROCKS_RENDERER_API Result<UintBuffer> AddExclusiveScanPasses(RenderGraph& graph,
                                                             const LightGridPipelines& pipelines,
                                                             GraphBufferView input, uint32 count,
                                                             const char* name) noexcept;

// view 하나의 light grid 그래프 결과다(RS1d base pass가 묶고 self-test가 export해 읽는다).
struct LightGridGraphOutput {
    // GPU 광원 데이터(RGBA32Float typed — directional 다음 local, 광원당
    // ForwardLightFloat4Count)다.
    GraphBuffer lightData;
    // grid 버퍼(R32Uint typed — 머리 2·셀 수 + 목록, 24.4절)다. local 광원이 없으면 원소 둘(0,
    // 0)이다.
    GraphBuffer grid;
    // 셰이딩이 읽는 두 버퍼의 읽기 view(base pass — 24.5절)다.
    GraphBufferView lightDataView;
    GraphBufferView gridView;
};

// view 하나의 광원 데이터 업로드와 light grid CS(개수 → 다단계 scan → 쓰기)를 그래프에 더한다.
// local 광원이 없으면 CS를 건너뛴다. 오류: 그래프 자원·pass 선언 오류.
ROCKS_RENDERER_API Result<void>
AddLightGridPasses(RenderGraph& graph, const LightGridPipelines& pipelines, const RenderView& view,
                   const ViewLightGrid& grid, LightGridGraphOutput& out) noexcept;

// view 하나의 light grid에 필요한 목록 항목 수와 용량을 판(LightGridFeedbackFormat,
// LightGridFeedbackWidth × 1)에 쓰는 pass를 더하고 그 판을 돌려준다(53.4절 FU4). 부르는 쪽이
// export해 readback으로 읽는다. local 광원도 capture도 없는 grid는 머리가 없으므로 부르지 않는다.
// 오류: 그래프 자원·pass 선언 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddLightGridFeedbackPass(RenderGraph& graph, const LightGridPipelines& pipelines,
                         const ViewLightGrid& grid, GraphBufferView gridView) noexcept;

} // namespace rocks::render
