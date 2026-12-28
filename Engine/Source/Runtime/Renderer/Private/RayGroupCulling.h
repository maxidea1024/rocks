#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshDesc.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

struct RayCullingView;
class RenderInstanceGroup;

// 인스턴스 묶음에서 광선 추적 장면에 넣는 자리를 골라 그 GPU Scene 행을 rows 뒤에
// 더한다(Docs/Design/RayScene 4.9절). 자리 64개(chunk)씩 먼저 가리고, 남은 자리는 다른 인스턴스와
// 같은 규칙(IsRayInstanceCulled)으로 가린다. gpuRows는 GpuScene::GroupRowsOf이고, 아직 행이 없는
// 자리는 넣지 않는다. culled에 거리와 크기로 뺀 인스턴스 수를 더한다. 오류: 할당 실패(rows의 뒤쪽은
// 뜻이 없다).
//
// 사용 예:
//   auto picked = PickRayGroupRows(*scene.InstanceGroup(row), mesh.bounds, scene.LocalToWorld(row),
//                                  view, gpuScene.GroupRowsOf(row), rows, culled);
Result<void> PickRayGroupRows(const RenderInstanceGroup& group, const RenderLocalBounds& mesh,
                              const Mat4d& primitiveToWorld, const RayCullingView& view,
                              const ElementRange& gpuRows, Array<uint32>& rows,
                              uint32& culled) noexcept;

} // namespace rocks::render
