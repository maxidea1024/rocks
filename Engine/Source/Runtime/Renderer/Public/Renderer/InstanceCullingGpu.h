#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/SlottedCompute.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <ShaderCore/ShaderParameterTypes.h>

// GPU 인스턴스 occlusion culling·간추리기·간접 인자 pass다(Docs/Design/Renderer 27.4·27.6절 RS4b).
// view마다 후보(V1 가시 행) 표지를 판정 CS가 쓰고(1차 직전 HZB, 2차 현재 HZB), 간추리기가 CPU
// InstanceIndices 묶음의 항목을 표지로 걸러 같은 offset의 목록과 그리기(묶음 section)마다 간접
// 인자를 만든다. 원자 연산이 없어 목록 순서는 CPU 순서다(배타 prefix scan — light grid scan CS).
//
// 사용 예(view 하나, 1차):
//   render::AddInstanceCullPass(graph, pipelines, inputs, 1, rows, hzb, constants);
//   auto p1 = render::AddInstanceListPasses(graph, pipelines, lightGrid, inputs, 1u,
//                                           render::InstanceCandidateDepthGroup, "P1");
//   auto args = render::AddIndirectArgsPass(graph, pipelines, inputs, p1.Value(), templates);
namespace rocks::render {

class PipelineCache;
class ShaderSet;

struct InstanceCullingPipelines {
    bool ready = false;
    SlottedComputePipeline cull;
    SlottedComputePipeline select;
    SlottedComputePipeline write;
    SlottedComputePipeline args;
    // 판정 CS의 HZB 텍스처 slot이다(바인딩 layout).
    uint32 hzbSlot = 0;
};

// 엔진 셰이더 집합에서 파이프라인 넷을 만든다(한 번 — ready). 오류: 타입 없음 NotFound, 생성 실패.
ROCKS_RENDERER_API Result<void>
PrepareInstanceCullingPipelines(ShaderSet& shaders, PipelineCache& cache,
                                InstanceCullingPipelines& out) noexcept;

// view 하나의 간추리기 입력이다.
struct InstanceCullingInputs {
    // GPU Scene(RGBA32Float typed SRV)과 CPU InstanceIndices·후보 목록(R32Uint typed SRV)이다.
    GraphBufferView sceneData;
    // 인스턴스 묶음 값(RGBA32Float — 55.4절)이다. 묶음이 없는 장면도 1원소다.
    GraphBufferView instanceGroups;
    GraphBufferView indices;
    GraphBufferView entryCandidates;
    // view 항목 범위(InstanceIndices 안 절대 위치)와 항목마다 그 묶음 시작(R32Uint, 범위 크기)이다.
    uint32 entryBegin = 0;
    uint32 entryCount = 0;
    GraphBufferView batchStarts;
    // 판정 후보(GPU Scene 행 | 늘 보임 비트, R32Uint)와 수다.
    GraphBufferView cullCandidates;
    uint32 candidateCount = 0;
    // 후보마다 표지(비트 0 1차 보임, 비트 1 2차 보임)다.
    UintBuffer flags;
    // CPU InstanceIndices 전체 길이(간추린 목록 버퍼 크기)다.
    uint32 totalIndices = 0;
};

// 판정 CS 하나를 더한다(phase 1·2). viewRows는 단계 view 값(translated world → clip 네 행, 카메라
// 위치 상위·하위 — 1차는 직전 값, 지금 카메라 위치 상위·하위)이고 hzb는 그 단계 HZB furthest(전체
// mip view)다. constants의 counts.x·y는 이 함수가 채운다. 오류: 그래프 생성 실패.
ROCKS_RENDERER_API Result<void>
AddInstanceCullPass(RenderGraph& graph, const InstanceCullingPipelines& pipelines,
                    const InstanceCullingInputs& inputs, uint32 phase,
                    Span<const shader::ShaderFloat4> viewRows, GraphTextureView hzb,
                    InstanceCullConstants constants) noexcept;

// 간추린 목록 하나다(선택·배타 scan은 같은 목록의 간접 인자 pass가 다시 읽는다).
struct InstanceList {
    // 간추린 목록(R32Uint — CPU InstanceIndices와 같은 offset)과 읽기 view다. view 항목이 없으면
    // 목록은 null이고 읽기 view는 CPU 목록이다.
    GraphBuffer list;
    GraphBufferView listRead;
    // view 항목마다 선택(0·1)과 그 배타 scan이다(항목이 없으면 비었다).
    GraphBufferView selection;
    GraphBufferView prefix;
    bool empty = true;
};

// 간추리기(선택 → 배타 scan → 쓰기)를 더한다. mask는 표지 마스크(1 P1·2 P2·3 F), group은 묶음
// 비트(InstanceCandidateDepthGroup·FinalGroup)다. 오류: 그래프 생성 실패, scan 단계 상한.
ROCKS_RENDERER_API Result<InstanceList>
AddInstanceListPasses(RenderGraph& graph, const InstanceCullingPipelines& pipelines,
                      const LightGridPipelines& scan, const InstanceCullingInputs& inputs,
                      uint32 mask, uint32 group, const char* name) noexcept;

// 그리기(묶음 section)마다 간접 인자를 쓰는 pass를 더하고 인자 버퍼(DrawIndexedIndirectArguments ×
// 그리기 수, 용도 Indirect)를 돌려준다. 그리기가 없으면 null 버퍼다(pass 접근을 선언하지 않는다).
// templates는 그리기마다 uint 넷(indexCount, firstIndex, 묶음 시작, 묶음 수 — InstanceIndices 안
// 절대 위치)이다. 오류: 그래프 생성 실패.
ROCKS_RENDERER_API Result<GraphBuffer>
AddIndirectArgsPass(RenderGraph& graph, const InstanceCullingPipelines& pipelines,
                    const InstanceCullingInputs& inputs, const InstanceList& list,
                    Span<const uint32> templates) noexcept;

// uint32 값을 올린 읽기 전용 R32Uint 그래프 버퍼의 view다(비어 있으면 0 하나). 오류: 그래프 생성
// 실패.
ROCKS_RENDERER_API Result<GraphBufferView>
UploadUintBuffer(RenderGraph& graph, Span<const uint32> values, const char* name) noexcept;

// uint4 값을 올린 읽기 전용 RGBA32Uint 그래프 버퍼의 view다(값이 하나 이상이어야 한다). 오류:
// 그래프 생성 실패.
ROCKS_RENDERER_API Result<GraphBufferView> UploadUint4Buffer(RenderGraph& graph,
                                                             Span<const shader::ShaderUint4> values,
                                                             const char* name) noexcept;

// float4 값을 올린 읽기 전용 RGBA32Float 그래프 버퍼의 view다(값이 하나 이상이어야 한다). 오류:
// 그래프 생성 실패.
ROCKS_RENDERER_API Result<GraphBufferView>
UploadFloat4Buffer(RenderGraph& graph, Span<const shader::ShaderFloat4> values,
                   const char* name) noexcept;

} // namespace rocks::render
