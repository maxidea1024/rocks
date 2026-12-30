#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::render {

// VirtualTextureLevelColor가 되풀이하는 색의 수다.
inline constexpr uint32 VirtualTextureLevelColorCount = 6;

// 보기 모드 Virtual Texture Residency의 색이다(선형 — Docs/Design/VirtualTexture 9.1.5절).
// difference는 요청한 level과 읽은 level의 차이다. 3 이상과 읽을 페이지가 없는 것은 같은 색이다.
// 범례와 장면 시험이 쓴다. 셰이더와 같은 값이다.
//
// 사용 예:
//   const Vec3 ready = VirtualTextureResidencyColor(0);
ROCKS_RENDERER_API Vec3 VirtualTextureResidencyColor(uint32 difference) noexcept;

// 보기 모드 Virtual Texture Pages에서 level의 색이다. 페이지의 경계선은 이보다 어둡다.
ROCKS_RENDERER_API Vec3 VirtualTextureLevelColor(uint32 level) noexcept;

// 두 보기 모드에서 가상 텍스처를 읽지 않는 면의 색이다.
ROCKS_RENDERER_API Vec3 VirtualTextureUnreadColor() noexcept;

} // namespace rocks::render
