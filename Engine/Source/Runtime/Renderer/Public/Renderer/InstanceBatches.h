#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderIds.h>
#include <Renderer/DrawItemKey.h>

// InstanceIndices 묶음이다(Docs/Design/Renderer 22.7절, 23.4절 개정 32). view·pass마다 가시 행의 그
// pass 그리기 항목을 키(메시, 컬 방향, 머티리얼, section)로 묶고 묶음마다 GPU 행 번호
// 목록(R32Uint)을 이어 붙인다. 묶음 순서는 (메시 index·generation, 컬 방향, 머티리얼
// index·generation, section), 묶음 안 순서는 장면 행 순이다. GPU 행이 없는(대기 중) 행은 그리지
// 않는다. 목록 합계가 상한을 넘으면 넘는 묶음을 그리지 않고 건너뛴 수를 돌려준다(렌더러가
// 프레임마다 Log Error).
//
// 사용 예(view마다, pass마다):
//   auto skipped = render::AppendInstanceBatches(scene, gpuScene, visibleRows,
//   MeshPass::PositionDepth,
//                                                limit, scratch, indices, batches);
namespace rocks::render {

class GpuScene;
class RenderScene;

// 묶음 하나다(메시 section 하나를 그린다 — instanceListOffset = offset).
struct InstanceBatch {
    MeshPass pass = MeshPass::PositionDepth;
    RenderMeshId mesh;
    graphics::CullMode cull = graphics::CullMode::Back;
    // 머티리얼 pass(MaterialDepth·BasePass)의 section 머티리얼이다(위치 전용 pass는 null).
    RenderMaterialId material;
    uint32 section = 0;
    // indices 안 시작과 인스턴스 수다.
    uint32 offset = 0;
    uint32 count = 0;
};

// visibleRows(오름차순 장면 행)를 pass의 그리기 항목 키로 묶어 indices·batches 끝에 붙인다.
// maxIndices는 indices 전체 상한(texelBufferElements)이다. 성공 값은 상한 때문에 건너뛴 묶음 수다.
// scratch는 정렬용 임시 목록을 할당한다. movingOnly면 IsInstanceMoving인 행만 넣는다(velocity pass
// — 22.9절). 오류: 할당 실패.
ROCKS_RENDERER_API Result<uint32>
AppendInstanceBatches(const RenderScene& scene, const GpuScene& gpuScene,
                      Span<const uint32> visibleRows, MeshPass pass, usize maxIndices,
                      Allocator& scratch, Array<uint32>& indices, Array<InstanceBatch>& batches,
                      bool movingOnly = false) noexcept;

// velocity를 그릴 만큼 움직였는가다(현재·이전 local→world 행렬 성분 차의 최댓값 > 1e-4 — UE
// VelocityRendering.cpp:899–915, Renderer 22.9절). movingOnly 묶음이 이 행만 넣는다.
ROCKS_RENDERER_API bool IsInstanceMoving(const RenderScene& scene, uint32 row) noexcept;

// IsInstanceMoving의 허용 오차다.
inline constexpr double VelocityMoveTolerance = 1e-4;

} // namespace rocks::render
