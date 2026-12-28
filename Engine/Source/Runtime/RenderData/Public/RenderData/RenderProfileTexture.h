#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

// profile 에셋(toon, specular)이 atlas를 만들 때 읽는 텍스처 하나다. 크기와 밉 수는 atlas가 줄여
// 읽을 밉을 고르는 데 쓴다. 텍스처가 null이거나 아직 준비되지 않았으면 profile마다 정한 대신 값을
// 쓴다.
struct RenderProfileTexture {
    RenderTextureRef texture;
    uint32 width = 0;
    uint32 height = 0;
    uint32 mips = 0;

    bool operator==(const RenderProfileTexture&) const noexcept = default;
};

} // namespace rocks::render
