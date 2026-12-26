#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>

// 추적한 히트를 머티리얼 묶음마다 모은다(Docs/Design/RayScene 8.3.2절). 묶음의 번호는 구획 기록에
// 있고 RayHitBins가 준다. 렌더 lane에서만 부른다.
//
// 사용 예:
//   auto gathered = AddRayHitGatherPasses(graph, cache, shaders, opened, inputs);
//   // 묶음마다: DispatchIndirect(gathered.arguments, bin * RayHitArgumentBytes)로 표면을 쓴다
namespace rocks::render {

// 열린 CS 셋이다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct RayHitGatherShaders {
    PostShaderPass count;
    PostShaderPass place;
    PostShaderPass list;

    bool IsOpen() const noexcept {
        return list.map != nullptr;
    }
};

// 광선을 쏜 CS를 부른 간접 인자다(buffer[offset]의 DispatchIndirectArguments, 묶음 하나가 광선
// RayHitGroupSize개). 비어 있으면 rayCount만큼 부른다.
struct RayHitGroups {
    GraphBuffer buffer;
    uint64 offset = 0;
};

// 표면과 함께 구하는 것이다.
enum class RaySurfaceContent : uint8 {
    // 표면만이다(RayTracing/RaySurface.rsh).
    Surface,
    // 모든 표면의 뒤에 뒤의 빛을 통과시키는 몫을 적는다(RayTracing/RaySurfaceTransparency.rsh,
    // 시작은 rayCount × RaySurfaceBytes). 불투명한 표면도 적는다.
    Transparency
};

struct RayHitGatherInputs {
    // 광선 번호의 자리에 있는 히트 기록의 raw 읽기 view와, 구획 테이블(RaySceneBinding)이다.
    GraphBufferView hits;
    GraphBufferView geometries;
    uint32 rayCount = 0;
    // 이 인자로 부르지 않는 번호의 표면은 정해지지 않는다. rayCount는 그 번호의 상한이다.
    RayHitGroups groups;
    // 0이어도 된다. 그러면 모든 표면이 "없음"이다.
    uint32 binCount = 0;
    RaySurfaceContent content = RaySurfaceContent::Surface;
};

// 모은 결과다. lists는 묶음마다의 (수, 시작)과 광선 번호의 목록이고, arguments는 묶음마다의 간접
// 인자다(binCount가 0이면 비어 있다). surfaces는 모두 "없음"으로 채운 표면이다.
struct RayHitGatherResult {
    GraphBufferView lists;
    GraphBuffer arguments;
    GraphBufferView surfaces;
    GraphBufferView surfacesOutput;
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound, 장치가 받지 않으면 Unsupported다(out은 그대로다).
ROCKS_RENDERER_API Result<void> OpenRayHitGather(Allocator& allocator, ShaderSet& shaders,
                                                 RayHitGatherShaders& out) noexcept;

// 오류: 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는 할당·파이프라인·그래프
// 오류다.
ROCKS_RENDERER_API Result<RayHitGatherResult>
AddRayHitGatherPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                      const RayHitGatherShaders& opened, const RayHitGatherInputs& inputs) noexcept;

} // namespace rocks::render
