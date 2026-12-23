#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DebugPrint.h>
#include <Renderer/DisplayOutput.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 셰이더 print pass다(Docs/Design/Renderer 52.12절 TLV7b1 — UE ShaderPrint::BeginView·DrawView).
// CS가 항목 버퍼에 쓴 글자·숫자·선·삼각형을 프레임 끝에 표시 대상 위에 그린다. 렌더 lane에서만
// 부른다.
//
// 사용 예:
//   auto print = AddDebugPrintClearPass(graph, cache, shaders, opened, settings, request, size,
//                                       device.Limits().texelBufferElements);
//   parameters->debugPrintEntries.view = print.Value().write; // 쓰는
//   CS(Debug/ShaderDebugPrint.rsh)
//   ... // 후처리 뒤
//   AddDebugPrintDrawPasses(graph, cache, shaders, opened, print.Value(), drawInputs);
namespace rocks::render {

// 열린 셰이더 일곱이다. 옛 쿠킹이면 IsOpen이 거짓이다.
struct DebugPrintShaders {
    uint32 clearEntry = NoShaderSetEntry;
    uint32 expandEntry = NoShaderSetEntry;
    uint32 argsEntry = NoShaderSetEntry;
    uint32 primitiveVertexEntry = NoShaderSetEntry;
    uint32 primitivePixelEntry = NoShaderSetEntry;
    uint32 textVertexEntry = NoShaderSetEntry;
    uint32 textPixelEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> clearMap;
    UniquePtr<ShaderResourceMap> expandMap;
    UniquePtr<ShaderResourceMap> argsMap;
    UniquePtr<ShaderResourceMap> primitiveMap;
    UniquePtr<ShaderResourceMap> textMap;

    bool IsOpen() const noexcept {
        return textMap != nullptr;
    }
};

// view 하나의 항목 버퍼다. write는 쓰는 CS가 묶는 raw 쓰기 view다.
struct DebugPrintBuffers {
    GraphBuffer entries;
    GraphBufferView write;
    GraphBufferView readRaw;
    GraphBufferView readTyped;
    DebugPrintLayout layout;
    bool drawOccludedLines = true;

    bool IsNull() const noexcept {
        return entries.IsNull();
    }
};

struct DebugPrintDrawInputs {
    // 표시 대상이다(스왑체인이 null이면 outputTexture). 내용을 유지하고 덧그린다.
    graphics::SwapChainHandle swapChain;
    GraphTexture outputTexture;
    graphics::PixelFormat outputFormat = RendererDisplayFormat;
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // 장면 깊이(1표본, reversed Z)와 그 view 사각형, 그 깊이를 그린 jitter(픽셀 — TAA가 아니면
    // 0)다.
    GraphTexture sceneDepth;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    Vec2 sceneDepthJitter;
    // translated world → clip(jitter 없음)이다.
    shader::ShaderFloat4x4 translatedWorldToClip{};
};

// 엔진 집합에서 셰이더를 연다. 실패: 셰이더 없음 NotFound(호출자가 알린다), 자원 지도를 만들 수
// 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenDebugPrint(Allocator& allocator, ShaderSet& shaders,
                                               DebugPrintShaders& out) noexcept;

// 항목 버퍼를 만들고 머리를 쓰는 pass를 넣는다(쓰는 셰이더보다 먼저). outputSize는 글자를 그릴 출력
// 크기다. maxTexelElements는 장치 typed 버퍼 원소 한도다. 오류: 열리지 않음·크기 0 이하
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<DebugPrintBuffers>
AddDebugPrintClearPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const DebugPrintShaders& opened, const DebugPrintSettings& settings,
                       const DebugPrintRequest& request, const IntVec2& outputSize,
                       uint32 maxTexelElements) noexcept;

// 숫자 펼치기·간접 인자 CS와 그리기 pass(선 → 삼각형 → 글자)를 넣는다. 오류: 열리지 않음·입력 없음
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddDebugPrintDrawPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const DebugPrintShaders& opened, const DebugPrintBuffers& buffers,
                        const DebugPrintDrawInputs& inputs) noexcept;

} // namespace rocks::render
