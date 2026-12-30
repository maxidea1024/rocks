#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 글리프 geometry와 거리장 요청 형식이다(Docs/Design/Font 6.5·6.8절 FT2e — UE
// FPreprocessedFontGeometry·FSlateSdfGenerator). geometry는 face 없이 거리장을 만들 수 있게 윤곽을
// 담는다. 실행 중에만 쓰고 저장하지 않는다(14.8절).
//
// 사용 예:
//   text::GlyphGeometry geometry(allocator);
//   face->ExtractGeometry(glyph, geometry);
//   text::ResolveGlyphGeometry(geometry);  // TextLayout/GlyphGeometryResolve.h
//   backend.GenerateDistanceField(geometry, request, bitmap);
namespace rocks::text {

// 글자 래스터 방식이다(UE EFontRasterizationMode — 6.5절 표).
enum class FontRasterMode : uint8 {
    Bitmap,
    Msdf,
    Sdf,
    SdfApproximation,
};

// edge 종류다. 값 + 1이 제어점 수다(msdfgen EDGE_TYPE과 같다).
enum class GeometryEdgeKind : uint8 {
    Line = 1,
    Quadratic = 2,
    Cubic = 3,
};

// 글꼴 단위의 점이다. face에서 뽑은 점은 정수이고, 교차를 푼 윤곽의 교점은 정수가 아니다.
struct GeometryPoint {
    float x = 0.0f;
    float y = 0.0f;

    friend constexpr bool operator==(const GeometryPoint&, const GeometryPoint&) noexcept = default;
};

// 글리프 하나의 윤곽이다. edge마다 제어점(종류 + 1개)을 points에 차례로 둔다.
struct GlyphGeometry {
    explicit GlyphGeometry(Allocator& allocator) noexcept
        : contourEdgeEnds(allocator), edgeKinds(allocator), points(allocator) {
    }

    void Clear() noexcept {
        unitsPerEm = 0;
        contourEdgeEnds.Clear();
        edgeKinds.Clear();
        points.Clear();
    }

    bool Empty() const noexcept {
        return edgeKinds.Size() == 0;
    }

    uint16 unitsPerEm = 0;
    // 윤곽마다 마지막 edge 다음 번호다(오름차순).
    Array<uint32> contourEdgeEnds;
    Array<GeometryEdgeKind> edgeKinds;
    Array<GeometryPoint> points;
};

// 거리장 생성 요청이다(UE FSlateSdfGenerator::FRequestDescriptor).
struct DistanceFieldRequest {
    // 참이면 MTSDF 4채널(Msdf), 거짓이면 단일 채널(Sdf)이다.
    bool multichannel = true;
    // 참이면 빠른 근사(자리표시·SdfApproximation — UE MakePlaceholder)다.
    bool approximate = false;
    // 거리장 해상도(em당 화소)다.
    uint32 ppem = 0;
    // em 단위 바깥·안쪽 spread다.
    float emOuterSpread = 0.0f;
    float emInnerSpread = 0.0f;
};

} // namespace rocks::text
