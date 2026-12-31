#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks::render {

struct VirtualShadowMap;
struct VirtualShadowScreen;

// 맵 하나를 셰이더가 읽는 자료(Docs/Design/VirtualShadows 2.4절 — 배치는
// Shared/VirtualShadowPageLayout.h의 VirtualShadowMap*)로 바꾼다. 원점은 카메라에서 잰 값이고
// 화면의 값도 들어 있어 화면마다 따로 만든다. out은 VirtualShadowMapWords칸이다.
//
// 사용 예:
//   uint32 words[virtual_shadow_layout::VirtualShadowMapWords];
//   EncodeVirtualShadowMap(maps.Maps()[number], VirtualShadowScreenOf(view, normalBias), words);
ROCKS_RENDERER_API void EncodeVirtualShadowMap(const VirtualShadowMap& map,
                                               const VirtualShadowScreen& screen,
                                               Span<uint32> out) noexcept;

} // namespace rocks::render
