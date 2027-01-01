#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowPageRun.h>

// 화면의 표면이 아닌 곳(안개, 반투명, 구름)이 읽을 페이지를 정한다(Docs/Design/VirtualShadows 3.4절
// "거친 페이지"). 어느 페이지를 읽을지 미리 알 수 없으므로 성긴 페이지를 늘 둔다.
namespace rocks::render {

class VirtualShadowMapList;
struct RenderView;
struct VirtualShadowMap;

// 방향광에서 거친 페이지를 두는 첫 단계다. 가운데 네 페이지의 폭이 80 m다. clipmap의 마지막 단계가
// 이보다 또렷하면 마지막 단계에만 둔다.
inline constexpr int32 VirtualShadowFirstCoarseLevel = 15;
// 풀이 이 페이지 수보다 작으면 단계마다 4 × 4 대신 2 × 2만 둔다.
inline constexpr uint32 VirtualShadowWideCoarsePoolPages = 1024;

// 거친 페이지를 두는 맵인가다. 지역 광원은 늘 마지막 mip에 둔다. 셰이더의
// VirtualShadowHasCoarsePages와 같다.
ROCKS_RENDERER_API bool HasVirtualShadowCoarsePages(const VirtualShadowMap& map) noexcept;

// 받는 곳 mask로 물체를 거르는 맵인가다(10.10절). 거친 페이지가 있는 맵은 화면의 표면이 아닌 곳도
// 읽으므로 거르지 않는다. 셰이더의 VirtualShadowCullsByMask와 같다.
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
//   if (auto added = AppendVirtualShadowCoarseMarks(maps, number, view, poolPages, marks); !added)
//   {
//       ...
//   }
//   auto finished = pages.FinishView(frame, marks.View());
ROCKS_RENDERER_API Result<void>
AppendVirtualShadowCoarseMarks(const VirtualShadowMapList& maps, uint32 number,
                               const RenderView& view, uint32 poolPages,
                               Array<VirtualShadowPageMark>& marks) noexcept;

} // namespace rocks::render
