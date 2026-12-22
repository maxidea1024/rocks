#pragma once

#include <Base/Types.h>

namespace rocks::bake_texture {

// 굽기 표본의 filter다(Docs/Design/Ignis 14.9.4절 "샘플러"). 이방성 filter는 mip filter가 같은 등방
// filter로 바꿔 온다(결정 IGD47).
enum class BakeTextureFilter : uint8 {
    // 가장 가까운 texel, 가장 가까운 mip이다.
    Point = 0,
    // mip 안은 선형이고 mip은 가장 가까운 것이다.
    Bilinear = 1,
    // mip 안과 mip 사이 모두 선형이다.
    Trilinear = 2
};

} // namespace rocks::bake_texture
