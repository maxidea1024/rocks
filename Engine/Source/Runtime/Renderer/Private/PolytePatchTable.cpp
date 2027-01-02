#include <Renderer/PolytePatchTable.h>
#include <Shared/PolytePatchTableLayout.h>
#include <Shared/PolyteTessellationLayout.h>

#include "PolytePatchTableData.h"

namespace rocks::render {
namespace {

using namespace polyte_layout;
using polyte_tessellation::PatchFactors;
using polyte_tessellation::PatchPoint;
using polyte_tessellation::PatchTriangle;

uint32 PatternNumber(uint32 x, uint32 y, uint32 z) noexcept {
    return (x - 1) | (y - 1) << PolytePatternFactorBits | (z - 1) << (PolytePatternFactorBits * 2);
}

struct PatternShape {
    uint32 vertices = 0;
    uint32 triangles = 0;
};

// 표 하나의 조합마다 자리를 적는다. shapeOf(n)은 n번째 조합의 크기다.
template <typename ShapeOf>
void WritePatterns(Span<uint32> patterns, uint32 limit, uint32 start,
                   const ShapeOf& shapeOf) noexcept {
    usize set = 0;
    for (uint32 z = 1; z <= limit; ++z) {
        for (uint32 y = z; y <= limit; ++y) {
            for (uint32 x = y; x <= limit; ++x) {
                const PatternShape shape = shapeOf(set++);
                patterns[PatternNumber(x, y, z)] = start |
                                                   shape.vertices << PolytePatternVertexShift |
                                                   shape.triangles << PolytePatternTriangleShift;
                start += shape.vertices + shape.triangles;
            }
        }
    }
}

} // namespace

Result<void> BuildPolytePatchTable(Array<uint32>& words) noexcept {
    words.Clear();
    constexpr usize patchWords = sizeof(detail::PolytePatchWords) / sizeof(uint32);
    constexpr usize immediateWords = sizeof(detail::PolyteImmediatePatchWords) / sizeof(uint32);
    static_assert(PolytePatternDataStart + patchWords + immediateWords <= PolytePatchTableMaxWords);
    if (auto sized = words.TryResize(PolytePatternDataStart + patchWords + immediateWords);
        !sized) {
        return sized;
    }

    for (usize n = 0; n < PolytePatternDataStart; ++n) {
        words[n] = 0;
    }

    for (usize n = 0; n < patchWords; ++n) {
        words[PolytePatternDataStart + n] = detail::PolytePatchWords[n];
    }

    for (usize n = 0; n < immediateWords; ++n) {
        words[PolytePatternDataStart + patchWords + n] = detail::PolyteImmediatePatchWords[n];
    }

    const Span<uint32> patterns(words.Data(), PolyteImmediatePatternStart);
    WritePatterns(patterns, PolytePatchTableFactor, PolytePatternDataStart, [](usize set) noexcept {
        const uint32 shape = detail::PolytePatchShapes[set];
        return PatternShape{shape & 0xffu, shape >> 8};
    });
    const Span<uint32> immediate(words.Data() + PolyteImmediatePatternStart,
                                 PolyteImmediatePatternStart);
    WritePatterns(immediate, PolyteImmediatePatchFactor,
                  PolytePatternDataStart + static_cast<uint32>(patchWords), [](usize set) noexcept {
                      const uint32 count = detail::PolyteImmediatePatchShapes[set];
                      return PatternShape{count, count};
                  });
    return Result<void>::Success();
}

PolytePatchPattern FindPolytePatchPattern(Span<const uint32> words, const PatchFactors& factors,
                                          PolytePatchTableKind kind) noexcept {
    PolytePatchPattern pattern;
    uint32 x = factors.edge01;
    uint32 y = factors.edge12;
    uint32 z = factors.edge20;
    const uint32 largest = factors.Largest();
    if (x != largest) {
        // 변 1–2나 2–0이 첫 변이 되게 꼭짓점을 돌린다.
        const uint32 first = y == largest ? 1 : 2;
        const uint32 turned[3] = {x, y, z};
        x = turned[first];
        y = turned[(first + 1) % 3];
        z = turned[(first + 2) % 3];
        for (uint32 corner = 0; corner < 3; ++corner) {
            pattern.corners[corner] = (first + corner) % 3;
        }
    }

    if (y < z) {
        // 첫 변의 두 끝을 바꾸면 나머지 두 변이 서로 바뀐다.
        const uint32 first = pattern.corners[0];
        pattern.corners[0] = pattern.corners[1];
        pattern.corners[1] = first;
        const uint32 smaller = y;
        y = z;
        z = smaller;
        pattern.flipsWinding = true;
    }

    const uint32 table = kind == PolytePatchTableKind::Immediate ? PolyteImmediatePatternStart : 0;
    const uint32 word = words[usize{table} + PatternNumber(x, y, z)];
    pattern.start = word & PolytePatternStartMask;
    pattern.vertexCount = word >> PolytePatternVertexShift & PolytePatternVertexMask;
    pattern.triangleCount = word >> PolytePatternTriangleShift;
    return pattern;
}

PatchPoint PolytePatternVertex(Span<const uint32> words, const PolytePatchPattern& pattern,
                               uint32 vertex) noexcept {
    const uint32 word = words[usize{pattern.start} + vertex];
    const uint32 x = word & ((1u << PolytePatchPlaceShift) - 1);
    const uint32 y = word >> PolytePatchPlaceShift;
    uint32 weights[3] = {};
    weights[pattern.corners[0]] = x;
    weights[pattern.corners[1]] = y;
    weights[pattern.corners[2]] = PolytePatchUnit - x - y;
    return PatchPoint{weights[0], weights[1]};
}

PatchTriangle PolytePatternTriangle(Span<const uint32> words, const PolytePatchPattern& pattern,
                                    uint32 index) noexcept {
    const uint32 word = words[usize{pattern.start} + pattern.vertexCount + index];
    PatchTriangle triangle;
    for (uint32 corner = 0; corner < 3; ++corner) {
        const uint32 vertex = word >> (corner * PolytePatternIndexBits) & PolytePatternIndexMask;
        triangle.corners[corner] = PolytePatternVertex(words, pattern, vertex);
    }

    if (pattern.flipsWinding) {
        const PatchPoint second = triangle.corners[1];
        triangle.corners[1] = triangle.corners[2];
        triangle.corners[2] = second;
    }

    return triangle;
}

} // namespace rocks::render
