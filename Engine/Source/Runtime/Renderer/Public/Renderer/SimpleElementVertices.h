#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderSimpleElements.h>

// 단순 요소 → view별 clip 정점이다(Docs/Design/Renderer 39.5a절 RS13a — UE FBatchedElements가
// 두꺼운 선·sprite를 CPU 사각형으로 만드는 것과 같다). 1픽셀 선은 LineList 정점 둘, 두꺼운 선·점은
// 화면 공간에서 펼친 삼각형 둘이다. clip 좌표는 장면 안 경로가 view의 translatedWorldToClip(jitter
// 포함 — TAA가 함께 거른다), PostChain 뒤 합성 경로가 translatedWorldToClipNoJitter다(39.5b절 — UE
// CreateCompositePrimitiveView의 HackRemoveTemporalAAProjectionJitter).
//
// 사용 예(렌더러 — view마다):
//   SimpleElementViewVertices vertices(allocator);
//   const uint32 dropped = BuildSimpleElementVertices(view, packet.simpleElements, view.renderSize,
//                                                     normalMask,
//                                                     SimpleElementProjection::Jittered,
//                                                     maxVertices, vertices);
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

struct RenderView;

// 정점 하나다(clip 좌표 float4, texcoord float4 — u·v·masked 기준·색 배율(선·점은 모두 0, 읽지
// 않음), 색 sRGB RGBA8 — 장치 속성 Float4·Float4·UByte4Unorm, 39.5c절 RS13c·39.5c3절).
struct SimpleElementVertex {
    float clip[4] = {};
    float texcoord[4] = {};
    uint32 color = 0;
};

static_assert(sizeof(SimpleElementVertex) == 36, "SimpleElement vertex stride");
// 정점 안 texcoord·색 byte offset이다.
inline constexpr uint32 SimpleElementTexcoordOffset = 16;
inline constexpr uint32 SimpleElementColorOffset = 32;

// 정점 구간이다.
struct SimpleElementRange {
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
};

// 같은 텍스처가 이어진 sprite 정점 구간이다(넣은 순서 그대로 — 39.5c절 RS13c).
struct SimpleSpriteRun {
    RenderTextureRef texture;
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
};
inline constexpr uint32 SimpleElementVertexStride = sizeof(SimpleElementVertex);
// 두꺼운 선을 자르는 근평면 w 하한(clip — 그보다 작으면 화면 펼침이 뜻이 없다)이다.
inline constexpr double SimpleElementMinClipW = 1.0e-4;
// view당 정점 수 기본 상한이다(RendererDesc::maxSimpleElementVertices).
inline constexpr uint32 DefaultMaxSimpleElementVertices = 1u << 20;

// (수집, 깊이 그룹) 하나의 정점 목록이다(선은 LineList, 삼각형은 TriangleList).
struct SimpleElementBatch {
    explicit SimpleElementBatch(Allocator& allocator) noexcept
        : lines(allocator), triangles(allocator), sprites(allocator), spriteRuns(allocator),
          occluders(allocator) {
    }

    Array<SimpleElementVertex> lines;
    Array<SimpleElementVertex> triangles;
    // sprite 사각형 정점(TriangleList)과 텍스처 run이다.
    Array<SimpleElementVertex> sprites;
    Array<SimpleSpriteRun> spriteRuns;
    // triangles 가운데 같은 그룹의 요소를 가리는 구간이다(RenderSimpleElementSet::occludesGroup
    // 집합마다 하나 — 39.5f절). hit proxy 정점에는 없다.
    Array<SimpleElementRange> occluders;
};

// hit proxy 그림에서 메시 위에 덮는 요소(RenderSimpleElementSet::hitProxyOnTop)의 묶음 번호와, 깊이
// 그룹까지 더한 묶음 수다(49.8절 2). 화면 정점에는 이 묶음이 비어 있다.
inline constexpr uint32 SimpleElementHitProxyTopLayer = RenderDepthGroupCount;
inline constexpr uint32 SimpleElementLayerCount = RenderDepthGroupCount + 1;

// view 하나의 정점이다([수집][깊이 그룹 또는 SimpleElementHitProxyTopLayer]).
struct ROCKS_RENDERER_API SimpleElementViewVertices {
    explicit SimpleElementViewVertices(Allocator& allocator) noexcept
        : batches{{SimpleElementBatch(allocator), SimpleElementBatch(allocator),
                   SimpleElementBatch(allocator)},
                  {SimpleElementBatch(allocator), SimpleElementBatch(allocator),
                   SimpleElementBatch(allocator)},
                  {SimpleElementBatch(allocator), SimpleElementBatch(allocator),
                   SimpleElementBatch(allocator)}} {
    }

    SimpleElementBatch& At(RenderSimpleElementCollection collection,
                           RenderDepthGroup group) noexcept {
        return batches[static_cast<uint32>(collection)][static_cast<uint32>(group)];
    }

    const SimpleElementBatch& At(RenderSimpleElementCollection collection,
                                 RenderDepthGroup group) const noexcept {
        return batches[static_cast<uint32>(collection)][static_cast<uint32>(group)];
    }

    // 그 수집에서 hit proxy 그림이 메시 위에 덮는 묶음이다.
    SimpleElementBatch& HitProxyTop(RenderSimpleElementCollection collection) noexcept {
        return batches[static_cast<uint32>(collection)][SimpleElementHitProxyTopLayer];
    }

    const SimpleElementBatch& HitProxyTop(RenderSimpleElementCollection collection) const noexcept {
        return batches[static_cast<uint32>(collection)][SimpleElementHitProxyTopLayer];
    }

    void Clear() noexcept;
    bool IsEmpty() const noexcept;
    // 수집 하나에 그릴 것이 있는가다.
    bool HasVertices(RenderSimpleElementCollection collection) const noexcept;
    uint32 VertexCount() const noexcept;

    SimpleElementBatch batches[RenderSimpleElementCollectionCount][SimpleElementLayerCount];
};

// 집합이 그릴 수 있는 값인가다(유한한 좌표·두께·크기, 두께 ≥ 0, 크기 ≥ 1, sprite 텍스처 있음·
// 기준값 [0, 1], 삼각형 꼭짓점 유한, occludesGroup은 Debug·Editor Foreground만, hitProxyOnTop은
// Foreground만). 모르는 view는 호출자가 본다.
ROCKS_RENDERER_API bool IsValidSimpleElementSet(const RenderSimpleElementSet& set) noexcept;

// 정점을 만드는 투영이다. Jittered는 TAA jitter가 든 view 행렬(장면 안에 그려 TAA를 거치는 수집),
// NoJitter는 jitter를 뺀 행렬(PostChain 뒤 합성 수집 — 화면에 그대로 남아 jitter가 있으면
// 프레임마다 흔들린다)이다.
enum class SimpleElementProjection : uint8 {
    Jittered,
    NoJitter,
};

// 수집 bit(collectionMask에 쓴다)다.
constexpr uint32 SimpleElementCollectionBit(RenderSimpleElementCollection collection) noexcept {
    return 1u << static_cast<uint32>(collection);
}

// view에 그릴 집합(view가 null이거나 그 view, 수집이 collectionMask 안)의 정점을 out 뒤에
// 붙인다(호출자가 먼저 Clear한다). pixelSize는 두께·점 크기의 픽셀 기준(일반 경로 render 크기, 합성
// 출력 크기 — 39.5b절)이다. projection은 쓸 view 행렬이다(일반 경로 Jittered, 합성 NoJitter).
// 유효하지 않은 집합은 건너뛴다(호출자가 IsValidSimpleElementSet으로 알린다). out 정점 수가
// maxVertices를 넘으면 그 요소부터 빼고 뺀 요소 수를 돌려준다(호출자가 Warning — 조용히 자르지
// 않는다). 할당 실패도 그 요소부터 뺀 것으로 센다.
ROCKS_RENDERER_API uint32 BuildSimpleElementVertices(const RenderView& view,
                                                     Span<const RenderSimpleElementSet> sets,
                                                     IntVec2 pixelSize, uint32 collectionMask,
                                                     SimpleElementProjection projection,
                                                     uint32 maxVertices,
                                                     SimpleElementViewVertices& out) noexcept;

// 편집 hit proxy 정점 생성 결과다(49.8절 SP-RN2c): 정점 상한·할당 실패로 뺀 요소 수, id가 범위
// 밖([1, EditorPickMaxElementProxies] 밖)이라 뺀 요소 수(호출자가 Warning), 그린 요소의 최대
// id(모음 CS 가상 행 수 — 없으면 0)다.
struct SimpleElementHitProxyBuild {
    uint32 dropped = 0;
    uint32 outOfRange = 0;
    uint32 maxElementId = 0;
};

// hitProxy가 0이 아닌 요소만 편집 hit proxy 정점으로 out 뒤에 붙인다(49.8절 SP-RN2c — UE
// FBatchedElements::Draw(bHitTesting)). 색 칸은 id | EditorPickElementMarker(R = 하위 byte)이고
// 투영은 jitter 없는 행렬, pixelSize는 hit proxy 대상 크기다. hitProxyOnTop
// 집합은 Foreground 대신 HitProxyTop 묶음에 붙인다. 나머지 규칙(수집·view·상한)은
// BuildSimpleElementVertices와 같다.
//
// 사용 예(렌더러 — picking 요청이 있는 편집 view):
//   const SimpleElementHitProxyBuild built = BuildSimpleElementHitProxyVertices(
//       view, packet.simpleElements, EditorPickOutputSize(view), allCollections, maxVertices,
//       result.hitProxyElements);
ROCKS_RENDERER_API SimpleElementHitProxyBuild BuildSimpleElementHitProxyVertices(
    const RenderView& view, Span<const RenderSimpleElementSet> sets, IntVec2 pixelSize,
    uint32 collectionMask, uint32 maxVertices, SimpleElementViewVertices& out) noexcept;

} // namespace rocks::render
