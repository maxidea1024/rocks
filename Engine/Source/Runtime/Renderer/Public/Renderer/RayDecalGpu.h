#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>

// 광선이 맞은 자리에 데칼을 쌓을 준비를 한다(Docs/Design/RayScene 10.15.3절). 경로 추적만 쓴다.
// 렌더 lane에서만 부른다.
//
// 사용 예:
//   auto arguments = AddRayDecalPreparePasses(graph, cache, shaders, opened, inputs);
//   // 데칼마다: DispatchIndirect(arguments, decal * RayHitArgumentBytes)로 기록에 쌓는다
namespace rocks::render {

// 열린 CS다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct RayDecalShaders {
    PostShaderPass prepare;

    bool IsOpen() const noexcept {
        return prepare.map != nullptr;
    }
};

struct RayDecalPrepareInputs {
    // 광선마다의 히트, 자리, 경로의 raw 읽기 view와 구획 테이블(RaySceneBinding)이다.
    GraphBufferView hits;
    GraphBufferView places;
    GraphBufferView paths;
    GraphBufferView geometries;
    uint32 rayCount = 0;
    // 데칼 기록을 담는 버퍼의 raw 쓰기 view와 기록의 첫 byte다(RayHitGatherResult).
    GraphBufferView records;
    uint32 firstByte = 0;
    // 데칼마다 카메라에 상대적인 world를 데칼의 상자(−1..1)로 바꾸는 행렬이다. 비어 있으면 안
    // 된다.
    Span<const Mat4d> worldToDecal;
    // 경로의 거칠기가 이것 이상이면 데칼을 보지 않는다.
    float roughnessCutoff = 0.0f;
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound, 장치가 받지 않으면 Unsupported다(out은 그대로다).
ROCKS_RENDERER_API Result<void> OpenRayDecals(Allocator& allocator, ShaderSet& shaders,
                                              RayDecalShaders& out) noexcept;

// 광선마다의 기록을 비우고 데칼마다의 간접 인자를 구한다. 상자 안에 든 자리가 하나도 없는 데칼은
// 묶음이 0개다. 오류: 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<GraphBuffer>
AddRayDecalPreparePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const RayDecalShaders& opened,
                         const RayDecalPrepareInputs& inputs) noexcept;

} // namespace rocks::render
