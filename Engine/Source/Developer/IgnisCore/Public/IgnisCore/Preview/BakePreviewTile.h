#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <IgnisCore/Backend/BakeTexelRect.h>

namespace rocks::ignis {

// 미리보기 계수 하나의 채널 수다(RGBA16F).
inline constexpr usize BakePreviewChannels = 4;

// 굽는 중에 보이는 라이트맵 tile 하나다(Docs/Design/Ignis 14.20.4절). 값은 LightmapPreviewTexel이고
// 줄 순서다.
struct BakePreviewTile {
    explicit BakePreviewTile(Allocator& allocator) noexcept
        : color(allocator), direction(allocator), skyOcclusion(allocator) {
    }

    // BakeScene::allocations 번호다.
    uint32 allocation = 0;
    BakeTexelRect rect;
    // texel마다 지금까지 쌓은 표본 수다.
    uint32 sampleCount = 0;
    // texel마다 BakePreviewChannels개다.
    Array<Float16> color;
    Array<Float16> direction;
    // texel마다 하나다. 하늘 가림을 두지 않는 장면이면 비어 있다.
    Array<Color> skyOcclusion;
};

} // namespace rocks::ignis
