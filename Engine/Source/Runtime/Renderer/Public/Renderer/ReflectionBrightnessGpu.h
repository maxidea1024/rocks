#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGrid.h>

// 반사 capture slot마다의 평균 밝기 버퍼다(Docs/Design/Renderer 30.6.8절 RS7e3). 원소는 slot마다
// float 하나의 bit(R32Uint)이고 장면의 capture cube array와 수명이 같다. 내용이 없는 slot은
// ReflectionCaptureEmptyBrightness다. 값은 AddReflectionCaptureBrightnessPass(SkyLightGpu.h)가
// capture를 찍을 때 쓰고, 구운 조명이 있는 view는 이 버퍼를 광원 데이터의 평균 밝기 행에 통째로
// 복사해 읽는다.
//
// 사용 예:
//   auto next = render::CreateReflectionBrightnessBuffer(graph, cubes);
//   render::AddReflectionBrightnessCopyPass(graph, previous, next.Value(), previousCubes);
//   ... capture마다 render::AddReflectionCaptureBrightnessPass(...) ...
//   render::AddReflectionBrightnessUploadPass(graph, next.Value(), view.lightGrid, lightData);
namespace rocks::render {

// slot 수가 slots인 버퍼의 원소 수다. 광원 데이터의 한 행(slot 넷)씩 옮기도록 4의 배수로 올린다.
ROCKS_RENDERER_API uint32 ReflectionBrightnessElements(uint32 slots) noexcept;

// 모든 slot이 빈 새 버퍼를 만든다. 실패: slots 0 InvalidArgument, 그래프 오류.
ROCKS_RENDERER_API Result<GraphBuffer> CreateReflectionBrightnessBuffer(RenderGraph& graph,
                                                                        uint32 slots) noexcept;

// source의 앞 slots개를 target의 같은 자리에 복사한다(배열을 키울 때).
ROCKS_RENDERER_API Result<void> AddReflectionBrightnessCopyPass(RenderGraph& graph,
                                                                GraphBuffer source,
                                                                GraphBuffer target,
                                                                uint32 slots) noexcept;

// slot 하나를 빈 slot으로 되돌린다(그 slot의 cube를 투명하게 지울 때 함께 부른다).
ROCKS_RENDERER_API Result<void>
AddReflectionBrightnessClearPass(RenderGraph& graph, GraphBuffer brightness, uint32 slot) noexcept;

// 버퍼를 grid의 평균 밝기 행에 복사한다. lightData는 그 grid를 올린 버퍼다. 행이 없는 grid(구운
// 조명이나 capture가 없는 view)는 아무것도 하지 않는다. brightness의 slot 수는 grid를 만들 때의
// LightGridSettings::reflectionCaptureSlots 이상이어야 한다.
ROCKS_RENDERER_API Result<void> AddReflectionBrightnessUploadPass(RenderGraph& graph,
                                                                  GraphBuffer brightness,
                                                                  const ViewLightGrid& grid,
                                                                  GraphBuffer lightData) noexcept;

} // namespace rocks::render
