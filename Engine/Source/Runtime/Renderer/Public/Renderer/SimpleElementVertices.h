#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderSimpleElements.h>

// 단순 요소 → view별 clip 정점이다(Docs/Design/Renderer 39.5a절 RS13a — UE FBatchedElements가
// 두꺼운 선·sprite를 CPU 사각형으로 만드는 것과 같다). 1픽셀 선은 LineList 정점 둘, 두꺼운 선·점은
// 화면 공간에서 펼친 삼각형 둘이다. clip 좌표는 view의 translatedWorldToClip(jitter 포함)이다.
//
// 사용 예(렌더러 — view마다):
//   SimpleElementViewVertices vertices(allocator);
//   const uint32 dropped = BuildSimpleElementVertices(view, packet.simpleElements, maxVertices,
//                                                     vertices);
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

struct RenderView;

// 정점 하나다(clip 좌표 float4, 색 sRGB RGBA8 — 장치 속성 Float4·UByte4Unorm).
struct SimpleElementVertex {
    float clip[4] = {};
    uint32 color = 0;
};

static_assert(sizeof(SimpleElementVertex) == 20, "SimpleElement vertex stride");
inline constexpr uint32 SimpleElementVertexStride = sizeof(SimpleElementVertex);
// 두꺼운 선을 자르는 근평면 w 하한(clip — 그보다 작으면 화면 펼침이 뜻이 없다)이다.
inline constexpr double SimpleElementMinClipW = 1.0e-4;
// view당 정점 수 기본 상한이다(RendererDesc::maxSimpleElementVertices).
inline constexpr uint32 DefaultMaxSimpleElementVertices = 1u << 20;

// (수집, 깊이 그룹) 하나의 정점 목록이다(선은 LineList, 삼각형은 TriangleList).
struct SimpleElementBatch {
    explicit SimpleElementBatch(Allocator& allocator) noexcept
        : lines(allocator), triangles(allocator) {
    }

    Array<SimpleElementVertex> lines;
    Array<SimpleElementVertex> triangles;
};

// view 하나의 정점이다([수집][깊이 그룹]).
struct SimpleElementViewVertices {
    explicit SimpleElementViewVertices(Allocator& allocator) noexcept
        : batches{{SimpleElementBatch(allocator), SimpleElementBatch(allocator)},
                  {SimpleElementBatch(allocator), SimpleElementBatch(allocator)},
                  {SimpleElementBatch(allocator), SimpleElementBatch(allocator)}} {
    }

    SimpleElementBatch& At(RenderSimpleElementCollection collection,
                           RenderDepthGroup group) noexcept {
        return batches[static_cast<uint32>(collection)][static_cast<uint32>(group)];
    }

    const SimpleElementBatch& At(RenderSimpleElementCollection collection,
                                 RenderDepthGroup group) const noexcept {
        return batches[static_cast<uint32>(collection)][static_cast<uint32>(group)];
    }

    void Clear() noexcept;
    bool IsEmpty() const noexcept;
    uint32 VertexCount() const noexcept;

    SimpleElementBatch batches[RenderSimpleElementCollectionCount][RenderDepthGroupCount];
};

// 집합이 그릴 수 있는 값인가다(유한한 좌표·두께·크기, 두께 ≥ 0, 크기 ≥ 1). 모르는 view는
// 호출자가 본다.
ROCKS_RENDERER_API bool IsValidSimpleElementSet(const RenderSimpleElementSet& set) noexcept;

// view에 그릴 집합(view가 null이거나 그 view)의 정점을 out에 다시 만든다. 유효하지 않은 집합은
// 건너뛴다(호출자가 IsValidSimpleElementSet으로 알린다). 정점 수가 maxVertices를 넘으면 그 요소부터
// 빼고 뺀 요소 수를 돌려준다(호출자가 Warning — 조용히 자르지 않는다). 할당 실패도 그 요소부터 뺀
// 것으로 센다.
ROCKS_RENDERER_API uint32 BuildSimpleElementVertices(const RenderView& view,
                                                     Span<const RenderSimpleElementSet> sets,
                                                     uint32 maxVertices,
                                                     SimpleElementViewVertices& out) noexcept;

} // namespace rocks::render
