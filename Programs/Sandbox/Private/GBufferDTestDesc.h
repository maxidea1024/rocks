#pragma once

#include <Graphics/DeviceTypes.h>

namespace sandbox {

// 합성 입력을 쓰는 self-test의 GBuffer D 설명이다. 셰이더는 D를 층 배열(층 1은 구운 그림자 mask —
// Docs/Design/Renderer 30.6.7절)로 읽으므로 한 층이어도 배열이다.
inline rocks::graphics::TextureDesc GBufferDTestDesc(rocks::graphics::TextureDesc desc) noexcept {
    desc.dimension = rocks::graphics::TextureDimension::Texture2DArray;
    desc.arraySize = 1;
    return desc;
}

} // namespace sandbox
