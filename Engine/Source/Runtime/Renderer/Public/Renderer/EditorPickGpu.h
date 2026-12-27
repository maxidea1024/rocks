#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/EditorPickPlan.h>
#include <Renderer/FullscreenPixelShader.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 편집 picking 모음 pass와 선택 외곽선 합성 pass다(Docs/Design/Renderer 49.4·49.5절 SP-RN2).
// RendererGpu가 hit proxy pass·선택 깊이 pass(메시 pass) 뒤에 부른다.
//
// 사용 예(RendererGpu — view의 Ok 요청 하나):
//   EditorPickPassInputs inputs;
//   inputs.plan = &plan;
//   inputs.hitProxyIds = ids;
//   inputs.hitProxySections = sections;
//   inputs.hitProxyDepth = depth;
//   inputs.instanceIds = idsView;
//   inputs.gpuRows = gpuScene.InstanceCount();
//   inputs.depthTransform = ComputeInvDeviceZToWorldZTransform(view.viewToClipNoJitter);
//   auto result = AddEditorPickPasses(graph, cache, shaders, editorPick_, inputs);
//   auto handle = graph.ExportTexture(result.Value());   // readback은 lane 처리기가 게시한다
namespace rocks::render {

// 모음 CS의 단계마다 열린 항목과 자원 표다(EditorPickStep 순).
struct EditorPickShaders {
    uint32 entries[EditorPickStepCount] = {};
    UniquePtr<ShaderResourceMap> resources[EditorPickStepCount];

    bool IsOpen() const noexcept {
        return resources[EditorPickStepCount - 1] != nullptr;
    }
};

struct EditorPickPassInputs {
    const EditorPickPlan* plan = nullptr;
    // Ok 요청만: hit proxy 색·섹션 색(RGBA8Unorm)·깊이(출력 크기), GPU Scene 행 → (장면 행,
    // generation) 버퍼의 R32Uint 읽기 view, GPU Scene 행 수, hit proxy 깊이 → view 거리 변환, 그
    // view에 그린 편집 요소 id 최대(49.8절 SP-RN2c — 0이면 요소 없음)다.
    GraphTexture hitProxyIds;
    GraphTexture hitProxySections;
    GraphTexture hitProxyDepth;
    GraphBufferView instanceIds;
    uint32 gpuRows = 0;
    Vec4 depthTransform;
    uint32 elementIds = 0;
    // 판정 packet의 프레임 번호(결과 머리 — 거부 결과도 쓴다)다.
    uint64 frame = 0;
};

// 결과를 만들지 못한 요청(장면 기록·그래프 실행·readback 게시 실패, lane이 아직 열리지 않음)에
// CPU로 만든 거부 결과(머리만 — request·view·kind·frame, 상태 Rejected)를 readback으로 게시한다
// (49.4절 요청마다 결과 하나 — RenderLane::PostReadbackResult, tag EditorPickReadbackTag). frame은
// 요청을 실은 lane 프레임 번호다(GPU 결과와 같다). 실패: 인코딩·할당 실패(호스트는 그 요청의 결과를
// 받지 못한다 — 호출자가 Error 로그).
ROCKS_RENDERER_API Result<uint64> PostRejectedEditorPick(RenderLane& lane, Allocator& allocator,
                                                         const EditorPickRequest& request,
                                                         uint64 frame) noexcept;

// 모음 CS 일곱 단계를 연다. 실패: 엔진 집합에 없음(옛 쿠킹 — NotFound 그대로), 자원 표 실패.
ROCKS_RENDERER_API Result<void> OpenEditorPick(Allocator& allocator, ShaderSet& shaders,
                                               EditorPickShaders& out) noexcept;

// 결과 텍스처(RGBA8Unorm RenderTarget·Storage, 폭 EditorPickResultWidth, 높이
// EditorPickResultHeight(용량))를 만들고 요청의 모음 pass(점 하나, 사각형 다섯, 거부 하나)를
// 붙인다. 실패: 입력 계약 위반 InvalidArgument, 그래프 할당·파이프라인 실패.
ROCKS_RENDERER_API Result<GraphTexture>
AddEditorPickPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                    const EditorPickShaders& opened, const EditorPickPassInputs& inputs) noexcept;

struct SelectionOutlineShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader pixel;
};

struct SelectionOutlineInputs {
    // 후처리 사슬 출력(표시 형식 — 표시 대상과 같은 좌표)과 장면 깊이(render 크기)다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    // 선택 깊이와 선택 코드(R8Unorm — 출력 크기)다.
    GraphTexture selectionDepth;
    GraphTexture selectionCode;
    // 표시 대상(스왑체인 또는 텍스처 하나)과 지우는가·지울 색이다(후처리 사슬이 쓸 값 그대로).
    graphics::SwapChainHandle swapChain;
    GraphTexture outputTexture;
    graphics::PixelFormat outputFormat = RendererDisplayFormat;
    bool clearOutput = false;
    graphics::ClearColor clear;
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 선택색(선형 rgb, w = 안쪽 강조 세기)과 하위 선택색이다.
    shader::ShaderFloat4 selectionColor;
    shader::ShaderFloat4 subduedColor;
};

// 외곽선 PS를 연다. 실패: 엔진 집합에 없음(옛 쿠킹), 자원 표 실패.
ROCKS_RENDERER_API Result<void> OpenSelectionOutline(Allocator& allocator, ShaderSet& shaders,
                                                     const SharedConstantSlotTable& slots,
                                                     SelectionOutlineShaders& out) noexcept;

// 외곽선 합성 pass를 붙인다(표시 대상의 출력 사각형). 실패: 입력 계약 위반 InvalidArgument,
// 파이프라인·그래프 실패.
ROCKS_RENDERER_API Result<void>
AddSelectionOutlinePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const SelectionOutlineShaders& opened,
                        const SelectionOutlineInputs& inputs) noexcept;

} // namespace rocks::render
