#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/PolyteTessellationReference.h>

// 변위 patch의 나누기 표다(Docs/Design/Polyte 13.5절). factor 셋의 조합마다 미리 나눈 격자를
// 담는다. 길쭉한 patch일수록 삼각형이 적다.
//
// 사용 예:
//   Array<uint32> words(allocator);
//   ROCKS_RETURN_IF_ERROR(BuildPolytePatchTable(words));
//   const PolytePatchPattern pattern =
//       FindPolytePatchPattern(words.View(), {5, 3, 2}, PolytePatchTableKind::Patch);
//   for (uint32 n = 0; n < pattern.triangleCount; ++n) {
//       Draw(PolytePatternTriangle(words.View(), pattern, n));
//   }
namespace rocks::render {

enum class PolytePatchTableKind : uint8 {
    // factor 1–14. 꼭짓점과 삼각형이 따로 있다.
    Patch,
    // factor 1–8. 항목마다 꼭짓점 하나와 삼각형 하나를 낸다. 처음 둘은 넓이가 0이다.
    Immediate,
};

// 표의 한 조합을 patch의 꼭짓점 차례에 맞춰 찾은 것이다.
struct PolytePatchPattern {
    // 꼭짓점이 시작하는 word다. 삼각형이 그 뒤에 온다.
    uint32 start = 0;
    uint32 vertexCount = 0;
    uint32 triangleCount = 0;
    // 표의 꼭짓점 0, 1, 2에 해당하는 patch의 꼭짓점이다.
    uint32 corners[3] = {0, 1, 2};
    // 표의 삼각형이 patch와 반대로 돈다.
    bool flipsWinding = false;
};

// GPU 버퍼에 올릴 표 전체를 words에 넣는다(있던 것은 지운다). 배치는
// Shared/PolytePatchTableLayout.h다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> BuildPolytePatchTable(Array<uint32>& words) noexcept;

// factors를 나누는 조합을 찾는다. 셰이더와 같은 규칙이다: 가장 큰 factor의 변이 표의 첫 변이 되게
// 돌리고, 나머지 둘의 차례가 거꾸로면 뒤집는다. factor는 1 이상, 그 표의 한도 이하여야 한다.
ROCKS_RENDERER_API PolytePatchPattern
FindPolytePatchPattern(Span<const uint32> words, const polyte_tessellation::PatchFactors& factors,
                       PolytePatchTableKind kind) noexcept;

// 꼭짓점 번호로 patch 안의 자리를 준다.
ROCKS_RENDERER_API polyte_tessellation::PatchPoint
PolytePatternVertex(Span<const uint32> words, const PolytePatchPattern& pattern,
                    uint32 vertex) noexcept;

// index번째 삼각형이다. patch와 같은 방향으로 돈다.
ROCKS_RENDERER_API polyte_tessellation::PatchTriangle
PolytePatternTriangle(Span<const uint32> words, const PolytePatchPattern& pattern,
                      uint32 index) noexcept;

} // namespace rocks::render
