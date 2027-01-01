#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowMaskGpu.h>

namespace rocks::render {

class RenderLightTable;
struct ViewLightGrid;
struct ViewLights;

// 화면 하나에서 가상 그림자의 화면 마스크를 쓰는 광원을 찾는다(Docs/Design/VirtualShadows 6.1절).
// 그림자까지 채운 광원 데이터(ViewLightGrid)를 읽는다. 조명 셰이더도 같은 값으로 세므로, 층의
// 차례는 광원 데이터의 차례다.
//
// 사용 예:
//   Array<VirtualShadowMaskLight> directional(allocator);
//   auto hasLocal = SelectVirtualShadowMaskLights(view.lights, scene.Lights(), view.lightGrid,
//                                                 directional);
//
// directional은 비운 뒤 채운다. 돌려주는 값은 마스크를 쓰는 지역 광원이 있는가다. 오류: 할당 실패.
Result<bool> SelectVirtualShadowMaskLights(const ViewLights& lights, const RenderLightTable& table,
                                           const ViewLightGrid& grid,
                                           Array<VirtualShadowMaskLight>& directional) noexcept;

} // namespace rocks::render
