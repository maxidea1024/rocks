#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderOverlapLight.h>
#include <RenderGraph/RenderGraph.h>

// 보기 모드 Stationary Light Overlap의 그래프 pass다(Docs/Design/Ignis 14.19.4절). depth prepass
// 뒤에 엔진 셰이더 FullscreenTriangleVertex·StationaryLightOverlapPixel로 장면 색을 만든다.
//
// 사용 예(엔진 집합을 열 때 한 번, 그 보기 모드의 view마다 pass 하나):
//   StationaryLightOverlapShaders overlap;
//   OpenStationaryLightOverlap(allocator, engineSet, slots, overlap);
//   AddStationaryLightOverlapPass(graph, cache, engineSet, overlap, inputs);
namespace rocks::render {

// 열린 셰이더다.
struct StationaryLightOverlapShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;

    bool IsOpen() const noexcept {
        return resourceMap != nullptr;
    }
};

struct StationaryLightOverlapInputs {
    // 장면 색(이 pass가 검정으로 지우고 쓴다)과 depth prepass의 깊이다. 둘 다 1표본이다.
    GraphTexture sceneColor;
    GraphTexture depth;
    // View 블록을 담은 공유 상수다.
    const SharedConstantBindings* bindings = nullptr;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    Vec3d cameraLocation;
    // 셀 광원이다. hasLights가 거짓이면 목록이 없는 장면이라 지우기만 한다.
    bool hasLights = false;
    Span<const RenderOverlapLight> lights;
};

// 엔진 집합에서 셰이더를 연다. 실패: 셰이더가 집합에 없음(개발 전용이라 Shipping에는 없다)
// NotFound — 로그 없음, 공유 상수·자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenStationaryLightOverlap(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots,
                           StationaryLightOverlapShaders& out) noexcept;

// view 하나의 pass를 넣는다. lights는 부른 동안만 읽는다. 실패: 열지 않은 셰이더·공유 상수 없음
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddStationaryLightOverlapPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const StationaryLightOverlapShaders& opened,
                              const StationaryLightOverlapInputs& inputs) noexcept;

} // namespace rocks::render
