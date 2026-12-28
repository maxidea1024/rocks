#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/VolumeLightmapSamples.h>

// 볼륨 라이트맵 표본 구를 그리는 그래프 pass다(Docs/Design/Ignis 14.19.5절). 불투명 장면과 하늘
// 뒤, 안개와 투명 앞에 넣는다.
//
// 사용 예(엔진 집합을 열 때 한 번, 표시를 켠 view마다 pass 하나):
//   VolumeLightmapSamplesShaders samples;
//   OpenVolumeLightmapSamples(allocator, engineSet, slots, samples);
//   AddVolumeLightmapSamplesPass(graph, cache, engineSet, samples, inputs);
namespace rocks::render {

// 열린 셰이더다.
struct VolumeLightmapSamplesShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;

    bool IsOpen() const noexcept {
        return resourceMap != nullptr;
    }
};

struct VolumeLightmapSamplesInputs {
    // 장면 색과 깊이다(내용을 이어 쓴다). 표본 수가 같아야 한다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    uint32 sampleCount = 1;
    // View 블록을 담은 공유 상수다.
    const SharedConstantBindings* bindings = nullptr;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 볼륨 행(PackGpuSceneVolumeLightmapRow)과 이번 그래프의 두 텍스처(VolumeLightmapGpu)다.
    GraphBufferView volumeConstants;
    GraphTexture stack;
    GraphTexture ambient;
    // 벽돌 목록(RenderVolumeLightmapTable::SampleBricks)과 벽돌 한 변의 표본 수다.
    Span<const VolumeLightmapSampleBrick> bricks;
    uint32 brickSize = 0;
    // 장치의 typed 버퍼 원소 한도다(DeviceLimits::texelBufferElements). 목록이 넘으면 나눠 그린다.
    uint32 texelBufferElements = 0;
    VolumeLightmapSampleSettings settings;
};

// 엔진 집합에서 셰이더를 연다. 실패: 셰이더가 집합에 없음(개발 전용이라 Shipping에는 없다)
// NotFound — 로그 없음, 공유 상수·자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenVolumeLightmapSamples(Allocator& allocator, ShaderSet& shaders,
                          const SharedConstantSlotTable& slots,
                          VolumeLightmapSamplesShaders& out) noexcept;

// view 하나의 pass를 넣는다(목록이 버퍼 한도를 넘으면 여럿). bricks는 부른 동안만 읽는다. 벽돌이
// 없으면 넣지 않는다. 실패: 열지
// 않은 셰이더·공유 상수나 텍스처 없음 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddVolumeLightmapSamplesPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const VolumeLightmapSamplesShaders& opened,
                             const VolumeLightmapSamplesInputs& inputs) noexcept;

} // namespace rocks::render
