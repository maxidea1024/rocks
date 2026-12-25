#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Renderer/PostSmaa.h>

// SMAA 가중 pass의 CPU 참조다(Docs/Design/Renderer 53.8절 FU8). 셰이더는 어긋난 bilinear 표본으로
// 두 texel씩 찾지만 참조는 가장자리 texel을 하나씩 세므로 유도가 다르다.
namespace sandbox {

// 가장자리 텍스처(RG8 — r은 왼쪽, g는 위 가장자리)다. 밖은 끝 texel로 자른다.
struct SmaaEdgeMap {
    rocks::int32 width = 0;
    rocks::int32 height = 0;
    const rocks::uint8* bytes = nullptr;

    bool Left(rocks::int32 x, rocks::int32 y) const noexcept;
    bool Top(rocks::int32 x, rocks::int32 y) const noexcept;
};

// 화소 하나의 가중(위 이웃·아래 화소, 왼쪽 이웃·오른쪽 화소 몫 넷)이다. area는
// BuildSmaaAreaTexels의 결과다.
void SmaaReferenceWeights(const SmaaEdgeMap& edges, const rocks::render::SmaaPreset& preset,
                          rocks::Span<const rocks::uint8> area, rocks::int32 x, rocks::int32 y,
                          double (&weights)[4]) noexcept;

} // namespace sandbox
