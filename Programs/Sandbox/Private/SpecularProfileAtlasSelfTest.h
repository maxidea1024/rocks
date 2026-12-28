#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// specular profile atlas GPU 시험이다(Docs/Design/LayeredSurface 12.3·12.5절 LS5c). 확인:
// - 곡선 profile의 직접광 표가 텍셀 가운데의 두 곡선 곱이고, 텍스처 profile은 고른 밉의 texel이다.
// - 환경광 표가 CPU에서 같은 표본으로 평균한 값이다. 거칠기가 작으면 거울 방향의 색이다.
// - 찾는 방식 행이 profile의 방식이고, 살아 있는 profile이 없으면 흰 slice를 그대로 올린다.
// 실패 수를 돌려준다(진단은 stdout).
rocks::uint32 RunSpecularProfileAtlasChecks(const char* name, rocks::graphics::Device& device,
                                            rocks::Allocator& allocator) noexcept;

} // namespace sandbox
