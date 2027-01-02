#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowPageRun.h>

// 화면의 표면이 아닌 곳(안개, 반투명, 구름)이 읽을 페이지를 정한다(Docs/Design/VirtualShadows 3.4절
// "거친 페이지"). 어느 페이지를 읽을지 미리 알 수 없으므로 성긴 페이지를 늘 둔다.
namespace rocks::render {

class VirtualShadowMapList;
struct RenderView;
struct VirtualShadowMap;
struct VirtualShadowProjection;

// 방향광에서 거친 페이지를 두는 단계의 범위다(UE r.Shadow.Virtual.Clipmap.FirstCoarseLevel과
// LastCoarseLevel). clipmap의 마지막 단계에는 범위 밖이어도 늘 둔다.
inline constexpr int32 VirtualShadowFirstCoarseLevel = 15;
inline constexpr int32 VirtualShadowLastCoarseLevel = 18;

// 거친 페이지를 두는 맵인가다. 지역 광원은 늘 마지막 mip에 둔다.
ROCKS_RENDERER_API bool HasVirtualShadowCoarsePages(const VirtualShadowMap& map) noexcept;

// 방향광의 맵에서 camera에 가장 가까운 페이지 넷(2 × 2) 가운데 왼쪽 위의 것이다. 거친 페이지의
// 자리다. camera가 맵의 가장자리에 있으면 맵 밖일 수 있다.
ROCKS_RENDERER_API IntVec2 VirtualShadowPagesAround(const VirtualShadowProjection& projection,
                                                    const Vec3d& camera) noexcept;

// 받는 곳 mask로 물체를 거르는 맵인가다(10.10절). 방향광의 마지막 단계는 아무리 먼 점도 읽으므로
// 거르지 않는다. 셰이더의 VirtualShadowCullsByMask와 같다.
ROCKS_RENDERER_API bool CullsByVirtualShadowMask(const VirtualShadowMap& map) noexcept;

// 지역 광원의 맵 하나가 비추는 곳을 화면이 볼 수 있는가다. 보이는 것을 놓치지 않는다. 보이지 않는데
// 참일 수는 있다. map은 지역 광원의 것이어야 한다.
ROCKS_RENDERER_API bool ViewSeesVirtualShadowMap(const RenderView& view,
                                                 const VirtualShadowMap& map) noexcept;

// 화면 number의 거친 페이지를 marks의 끝에 더한다. maps는 Finish한 목록이다. 오류: 할당 실패면
// OutOfMemory다.
//
// 사용 예:
//   marks.Clear();
//   if (auto added = AppendVirtualShadowCoarseMarks(maps, number, view, marks); !added) { ... }
//   auto finished = pages.FinishView(frame, marks.View());
ROCKS_RENDERER_API Result<void>
AppendVirtualShadowCoarseMarks(const VirtualShadowMapList& maps, uint32 number,
                               const RenderView& view,
                               Array<VirtualShadowPageMark>& marks) noexcept;

} // namespace rocks::render
