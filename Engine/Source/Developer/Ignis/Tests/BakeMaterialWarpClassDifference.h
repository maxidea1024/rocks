#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// WARP 대조에서 기록만 하는 특수값 분류 차이 한 줄이다(Docs/Design/Ignis 14.9.7절 "허용 오차"):
// DXC fast-math에서 NaN·inf 분류는 계약이 아니므로, 경우 caseName의 특수값 줄 pixel(특수값 줄은 앞
// 픽셀부터 채운다)에서 CPU·GPU 분류가 다르면 실패가 아니라 기록이다. 목록에 없는 분류 차이는
// 실패다.
namespace rocks::bake_material_warp {

struct WarpClassDifference {
    StringView caseName;
    uint32 pixel = 0;
};

} // namespace rocks::bake_material_warp
