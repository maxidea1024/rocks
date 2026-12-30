#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

namespace rocks::render {

struct VirtualShadowMap;

// 맵 하나를 셰이더가 읽는 자료(Docs/Design/VirtualShadows 2.4절 — 배치는
// Shared/VirtualShadowPageLayout.h의 VirtualShadowMap*)로 바꾼다. 원점은 camera에서 잰 값이라
// 화면마다 따로 만든다. out은 VirtualShadowMapWords칸이다.
//
// 사용 예:
//   uint32 words[virtual_shadow_layout::VirtualShadowMapWords];
//   EncodeVirtualShadowMap(maps.Maps()[number], view.cameraLocation, words);
ROCKS_RENDERER_API void EncodeVirtualShadowMap(const VirtualShadowMap& map, const Vec3d& camera,
                                               Span<uint32> out) noexcept;

} // namespace rocks::render
