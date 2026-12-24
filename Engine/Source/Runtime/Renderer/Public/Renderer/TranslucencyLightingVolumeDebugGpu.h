#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DebugPrintGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>

// 반투명 조명 볼륨 debug 출력 pass다(Docs/Design/Renderer 52.12절 TLV7b2 — UE
// FFrustumCullVoxelsCS·FDebugTranslucencyLightingVolumeCS). 두 볼륨 상자·크기·보이는 voxel
// 수·표지된 voxel을 셰이더 print로 쓴다. 렌더 lane에서만 부른다.
//
// 사용 예(볼륨 필터 뒤):
//   DebugPrintRequest request;
//   RequestTranslucencyLightingVolumeDebugPrint(settings.dim, request); // print 버퍼를 만들기 전
//   ...
//   TranslucencyLightingVolumeDebugInputs inputs; // 상수·설정·표지 목록·print 버퍼
//   auto counts = AddTranslucencyLightingVolumeDebugPasses(graph, cache, shaders, opened, inputs);
namespace rocks::render {

// 열린 CS 둘이다. 엔진 집합에 없으면(Deferred를 쿠킹하지 않았거나 옛 쿠킹) IsOpen이 거짓이다.
struct TranslucencyLightingVolumeDebugShaders {
    uint32 cullEntry = NoShaderSetEntry;
    uint32 debugEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> cullMap;
    UniquePtr<ShaderResourceMap> debugMap;

    bool IsOpen() const noexcept {
        return debugMap != nullptr;
    }
};

struct TranslucencyLightingVolumeDebugInputs {
    // frustum 평면을 만드는 view다.
    const RenderView* view = nullptr;
    TranslucencyLightingVolumeConstants space{};
    // dim·markVoxels를 읽는다.
    TranslucencyLightingVolumeSettings settings;
    // 이 view의 표지 소비 입력이다(null이면 표지 상자가 없고 수는 markVoxels면 0, 아니면 Dim³ — UE
    // dummy).
    const TranslucencyVolumeMarkVoxelLists* marks = nullptr;
    const DebugPrintBuffers* print = nullptr;
};

// 이 debug 출력의 print 요청(선 12 × ⌊Dim³ × 0.1⌋, 문자 128 — UE)을 더한다.
ROCKS_RENDERER_API void
RequestTranslucencyLightingVolumeDebugPrint(int32 dim, DebugPrintRequest& request) noexcept;

// 엔진 집합에서 CS 둘을 연다. 실패: 셰이더 없음 NotFound(호출자가 알린다), 자원 지도를 만들 수
// 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenTranslucencyLightingVolumeDebug(Allocator& allocator, ShaderSet& shaders,
                                    TranslucencyLightingVolumeDebugShaders& out) noexcept;

// 수 clear → 보이는 voxel 수 CS → debug CS pass를 넣는다. 반환은 보이는 voxel 수 버퍼(uint 둘 —
// inner·outer, 시험 readback용)다. 오류: 열리지 않음·입력 없음·Dim 범위 밖 InvalidArgument,
// 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphBuffer> AddTranslucencyLightingVolumeDebugPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeDebugShaders& opened,
    const TranslucencyLightingVolumeDebugInputs& inputs) noexcept;

} // namespace rocks::render
