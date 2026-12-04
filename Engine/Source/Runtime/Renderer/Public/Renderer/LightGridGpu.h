#pragma once

#include <Graphics/DeviceTypes.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

class PipelineCache;
class ShaderSet;

// light grid CS 파이프라인 넷이다(Docs/Design/Renderer 24.4절 RS1c2 — 첫 AddScenePasses가 만든다).
struct LightGridPipelines {
    bool ready = false;
    graphics::PipelineHandle count;
    graphics::PipelineHandle scanGroup;
    graphics::PipelineHandle scanAdd;
    graphics::PipelineHandle write;
};

// 엔진 셰이더 집합에서 파이프라인 넷을 만든다. 오류: 셰이더 항목이 없음(NotFound — Log Error),
// 파이프라인 생성 오류.
ROCKS_RENDERER_API Result<void> PrepareLightGridPipelines(ShaderSet& shaders, PipelineCache& cache,
                                                          LightGridPipelines& out) noexcept;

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

} // namespace rocks::render
