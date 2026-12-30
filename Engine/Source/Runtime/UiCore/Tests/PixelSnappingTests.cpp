#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

// 꼭짓점 픽셀 맞춤 시험이다(Docs/Design/UiToolkit 52장 PS1 — UE ESlateVertexRounding·
// EWidgetPixelSnapping).
//   - 맞춤이 켜진 상자는 렌더 변환 뒤 꼭짓점 x·y를 Floor(v + 0.5)로 맞춘다. 폭이 소수면 위치에
//     따라 화소 폭이 다르다(UE와 같다 — 크기를 따로 맞추지 않는다).
//   - Disabled 범위·요소 아래는 소수 위치 그대로다. 거리장 글리프·삼각형·흐림·AA 선·대시 선은
//     맞추지 않고 SnapToPixel 범위도 다시 켜지 못한다. 비AA 실선은 맞춘다.
//   - 벡터 래스터 상자는 축 정렬이면 왼쪽 위만 맞추고 크기가 래스터 화소 크기다(회전이면 꼭짓점
//     마다).
//   - 맞춤은 위치만 바꾼다(uv·머티리얼 칸 그대로). 정점만 갱신하는 Update 결과가 Build와 같다.
//   - Element 상속: 뿌리는 맞춤, 가까운 조상 값이 이기고, 지연 그리기·지역 cache도 같은 값을
//     받는다. 바꾸면 cache가 다시 기록한다.

namespace rocks::ui {

namespace pixel_snapping_tests_file {

constexpr LinearColor SnapWhite{1, 1, 1, 1};
// 갤러리 그래프 배율이다(Strata 요청 — 11 UI 아이콘이 8 px).
constexpr float GraphScale = 0.73f;
constexpr Vec2 IconSize{11, 11};
constexpr uint32 IconPixels = 8;
constexpr usize QuadVertices = 4;

Geometry SnapAt(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

// 목록을 batch로 만들어 첫 기록의 정점을 돌려준다.
struct SnapBuilt {
    explicit SnapBuilt(Allocator& allocator) noexcept : batch(allocator) {
    }

    bool From(const PaintList& list) noexcept {
        return static_cast<bool>(batch.Build(list));
    }

    Span<const DrawVertex> Vertices() const noexcept {
        return batch.Vertices();
    }

    DrawBatch batch;
};

bool SnapIsWhole(float value) noexcept {
    return math::Floor(value) == value;
}

bool SnapAllWhole(Span<const DrawVertex> vertices) noexcept {
    for (const DrawVertex& vertex : vertices) {
        if (!SnapIsWhole(vertex.position.x) || !SnapIsWhole(vertex.position.y)) {
            return false;
        }
    }

    return true;
}

// 정점들의 가로 폭(최대 x − 최소 x)이다.
float SnapWidthOf(Span<const DrawVertex> vertices) noexcept {
    float low = vertices[0].position.x;
    float high = low;
    for (const DrawVertex& vertex : vertices) {
        low = math::Min(low, vertex.position.x);
        high = math::Max(high, vertex.position.x);
    }

    return high - low;
}

// 정점들의 세로 폭(최대 y − 최소 y)이다.
float SnapHeightOf(Span<const DrawVertex> vertices) noexcept {
    float low = vertices[0].position.y;
    float high = low;
    for (const DrawVertex& vertex : vertices) {
        low = math::Min(low, vertex.position.y);
        high = math::Max(high, vertex.position.y);
    }

    return high - low;
}

// 배율 scale의 root geometry다.
Geometry SnapScaledAt(Vec2 origin, float scale) noexcept {
    return Geometry::Root({100, 100}, {scale, 0, 0, scale, origin.x, origin.y});
}

// 요청 크기를 적고 고정 자리를 돌려주는 resolver다.
class SnapVectorResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32 width,
                                        uint32 height) noexcept override {
        lastWidth = width;
        lastHeight = height;
        return Result<ResolvedVectorImage>::Success({SlotHandle{5, 1}, {{0, 0}, {0.5f, 0.5f}}});
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    uint32 lastWidth = 0;
    uint32 lastHeight = 0;
};

// 자기 geometry 상자 하나를 그리는 요소다. 위치 소수부를 바꿀 수 있다(정점만 갱신하는 판).
class SnapProbe : public Element {
    ROCKS_UI_ELEMENT(SnapProbe, Element)

public:
    explicit SnapProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        const Geometry& geometry = GetGeometry();
        return list.TryAddBox(
            {geometry.MakeChild(geometry.size, {1, 0, 0, 1, shift_, shift_}, {}, {}), SnapWhite,
             layer});
    }

    void Shift(float shift) noexcept {
        shift_ = shift;
        InvalidatePaint();
    }

private:
    float shift_ = 0;
};

// 자기 상자를 그리는 지연 요소다.
class SnapDeferredProbe final : public SnapProbe {
    ROCKS_UI_ELEMENT(SnapDeferredProbe, SnapProbe)

public:
    explicit SnapDeferredProbe(Allocator& allocator) noexcept : SnapProbe(allocator) {
        SetPaintDeferral(PaintDeferral::Content);
    }
};

template <typename T>
SharedPtr<T> SnapAddTo(Allocator& allocator, Element& parent, const Geometry& geometry) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    if (!made || !parent.TryAddChild(made.Value())) {
        return {};
    }

    made.Value()->SetGeometry(geometry);
    return made.Value();
}

// 목록에서 geometry 크기가 size인 상자다(없으면 nullptr).
const PaintBox* SnapBoxOfSize(const PaintList& list, Vec2 size) noexcept {
    for (const PaintBox& box : list.Boxes()) {
        if (box.geometry.size == size) {
            return &box;
        }
    }

    return nullptr;
}

} // namespace pixel_snapping_tests_file

using namespace pixel_snapping_tests_file;

// 위치 10.4·10.6은 10·11이 되고 폭 2 상자는 어디서나 2 px이다. 폭 1.46(2 × 0.73)은 위치에 따라
// 1 px·2 px다(UE도 크기를 따로 맞추지 않는다).
TEST(UiCore_PixelSnapRoundsVerticesToTheNearestPixel) {
    SystemAllocator allocator;
    PaintList list(allocator);
    CHECK(list.IsPixelSnapping());
    REQUIRE(list.TryAddBox({SnapAt({10.4f, 10.6f}, {2, 2}), SnapWhite, 0}));
    CHECK(list.Boxes()[0].pixelSnap);
    SnapBuilt built(allocator);
    REQUIRE(built.From(list));
    REQUIRE(built.Vertices().Size() == QuadVertices);
    CHECK(built.Vertices()[0].position == Vec2(10, 11));
    CHECK(built.Vertices()[2].position == Vec2(12, 13));
    // .5는 올린다(UE RoundToFloat).
    list.Clear();
    REQUIRE(list.TryAddBox({SnapAt({10.5f, 0}, {2, 1}), SnapWhite, 0}));
    REQUIRE(built.From(list));
    CHECK(built.Vertices()[0].position.x == 11 && SnapWidthOf(built.Vertices()) == 2);
    // 폭 1.46: x 0이면 0..1(1 px), x 0.3이면 0..2(2 px).
    constexpr float NarrowWidth = 2 * GraphScale;
    list.Clear();
    REQUIRE(list.TryAddBox({SnapAt({0, 0}, {NarrowWidth, 1}), SnapWhite, 0}));
    REQUIRE(built.From(list));
    CHECK(SnapWidthOf(built.Vertices()) == 1);
    list.Clear();
    REQUIRE(list.TryAddBox({SnapAt({0.3f, 0}, {NarrowWidth, 1}), SnapWhite, 0}));
    REQUIRE(built.From(list));
    CHECK(SnapWidthOf(built.Vertices()) == 2);
}

// Disabled 범위 안의 기록은 소수 위치 그대로이고, 범위가 끝나면 되돌아온다. Inherit 범위는 바꾸지
// 않는다. Clear는 맞춤으로 되돌린다.
TEST(UiCore_PixelSnappingScopeTurnsSnappingOffForItsRecords) {
    SystemAllocator allocator;
    PaintList list(allocator);
    {
        PaintList::PixelSnappingScope smooth{list, PixelSnapping::Disabled};
        CHECK(!list.IsPixelSnapping());
        {
            PaintList::PixelSnappingScope same{list, PixelSnapping::Inherit};
            CHECK(!list.IsPixelSnapping());
        }

        REQUIRE(list.TryAddBox({SnapAt({10.4f, 10.6f}, {2, 2}), SnapWhite, 0}));
    }

    CHECK(list.IsPixelSnapping());
    CHECK(!list.Boxes()[0].pixelSnap);
    SnapBuilt built(allocator);
    REQUIRE(built.From(list));
    CHECK(built.Vertices()[0].position == Vec2(10.4f, 10.6f));

    {
        PaintList::PixelSnappingScope smooth{list, PixelSnapping::Disabled};
        list.Clear();
        CHECK(list.IsPixelSnapping());
    }
}

// 거리장 글리프·삼각형·흐림·AA 선·대시 선은 맞추지 않고(UE NoPixelSnapping처럼 요소 단위라
// SnapToPixel 범위도 다시 켜지 못한다), 비AA 실선은 맞춘다.
TEST(UiCore_PixelSnapSkipsDistanceFieldsMeshesBlurAndSmoothLines) {
    SystemAllocator allocator;
    PaintList list(allocator);
    PaintList::PixelSnappingScope snapped{list, PixelSnapping::SnapToPixel};
    SnapBuilt built(allocator);

    PaintBox field{SnapAt({10.4f, 10.6f}, {6, 8}), SnapWhite, 0};
    field.resource = SlotHandle{3, 1};
    field.distanceField.mode = PaintDistanceFieldMode::Sdf;
    field.distanceField.pixelSpread = 4;
    field.distanceField.emSpread = 0.125f;
    field.distanceField.bias = 0.5f;
    field.distanceField.emSize = 32;
    REQUIRE(list.TryAddBox(field));
    REQUIRE(built.From(list));
    CHECK(built.Vertices()[0].position == Vec2(10.4f, 10.6f));

    list.Clear();
    const Vec2 triangle[] = {{0.25f, 0.25f}, {10.5f, 0.25f}, {0.25f, 10.75f}};
    REQUIRE(list.TryAddTriangles(SnapAt({0, 0}, {20, 20}), triangle, SnapWhite, 0));
    REQUIRE(built.From(list));
    REQUIRE(built.Vertices().Size() == 3);
    CHECK(built.Vertices()[0].position == Vec2(0.25f, 0.25f));

    list.Clear();
    PaintBox blur{SnapAt({10.4f, 10.6f}, {20, 20}), SnapWhite, 0};
    blur.operation = PaintOperation::BlurToBuffer;
    blur.blurStrength = 2;
    REQUIRE(list.TryAddBox(blur));
    REQUIRE(built.From(list));
    CHECK(built.Vertices()[0].position == Vec2(10.4f, 10.6f));

    list.Clear();
    const Vec2 line[] = {{0.3f, 0.3f}, {10.7f, 0.3f}};
    REQUIRE(
        list.TryAddLines(SnapAt({0, 0}, {20, 20}), line, {.thickness = 2, .antialias = false}, 0));
    CHECK(list.Boxes()[0].pixelSnap);
    REQUIRE(built.From(list));
    REQUIRE(!built.Vertices().IsEmpty());
    CHECK(SnapAllWhole(built.Vertices()));

    // AA 선(LineStyle 기본)은 맞추지 않는다(UE MakeLines bAntialias).
    list.Clear();
    REQUIRE(list.TryAddLines(SnapAt({0, 0}, {20, 20}), line, {.thickness = 2}, 0));
    CHECK(!list.Boxes()[0].pixelSnap);
    REQUIRE(built.From(list));
    REQUIRE(!built.Vertices().IsEmpty());
    CHECK(!SnapAllWhole(built.Vertices()));

    // 대시 선은 AA를 꺼도 맞추지 않는다(UE MakeDashedLines).
    list.Clear();
    REQUIRE(list.TryAddLines(SnapAt({0, 0}, {20, 20}), line,
                             {.thickness = 2, .antialias = false, .dashLength = 2}, 0));
    CHECK(!list.Boxes()[0].pixelSnap);
    REQUIRE(built.From(list));
    REQUIRE(!built.Vertices().IsEmpty());
    CHECK(!SnapAllWhole(built.Vertices()));
}

// 맞춘 비AA 실선의 폭은 두께 × 배율을 반올림한 정수 픽셀(최소 1)이고 가장자리는 정수다. 두께 1은
// 배율 0.73·1·1.25 모두 1 px이다(배율이 1보다 작아도 사라지지 않고 1.25에서 2 px이 되지 않는다).
// 1 px 선의 중심은 픽셀 가운데(k + 0.5)라 차트의 PixelCenter 오프셋 선이 제자리에 남는다.
TEST(UiCore_PixelSnappedLinesKeepWholePixelWidths) {
    SystemAllocator allocator;
    PaintList list(allocator);
    SnapBuilt built(allocator);
    constexpr float Scales[] = {GraphScale, 1.0f, 1.25f};
    const Vec2 horizontal[] = {{1.3f, 4.2f}, {30.7f, 4.2f}};
    const Vec2 vertical[] = {{4.2f, 1.3f}, {4.2f, 30.7f}};
    for (const float scale : Scales) {
        list.Clear();
        REQUIRE(list.TryAddLines(SnapScaledAt({0.4f, 0.4f}, scale), horizontal,
                                 {.thickness = 1, .antialias = false}, 0));
        REQUIRE(built.From(list));
        REQUIRE(!built.Vertices().IsEmpty());
        CHECK(SnapHeightOf(built.Vertices()) == 1);
        CHECK(SnapAllWhole(built.Vertices()));
        list.Clear();
        REQUIRE(list.TryAddLines(SnapScaledAt({0.4f, 0.4f}, scale), vertical,
                                 {.thickness = 1, .antialias = false}, 0));
        REQUIRE(built.From(list));
        REQUIRE(!built.Vertices().IsEmpty());
        CHECK(SnapWidthOf(built.Vertices()) == 1);
        CHECK(SnapAllWhole(built.Vertices()));
    }

    // 두께 2: 배율 0.73이면 1.46 → 1 px, 1.25면 2.5 → 3 px(반올림 — 짝수 폭은 경계 중심).
    list.Clear();
    REQUIRE(list.TryAddLines(SnapScaledAt({0, 0}, GraphScale), horizontal,
                             {.thickness = 2, .antialias = false}, 0));
    REQUIRE(built.From(list));
    CHECK(SnapHeightOf(built.Vertices()) == 1);
    list.Clear();
    REQUIRE(list.TryAddLines(SnapScaledAt({0, 0}, 1.25f), horizontal,
                             {.thickness = 2, .antialias = false}, 0));
    REQUIRE(built.From(list));
    CHECK(SnapHeightOf(built.Vertices()) == 3);
    CHECK(SnapAllWhole(built.Vertices()));

    // 1 px 선의 중심이 이미 픽셀 가운데(0.5 오프셋)면 그 자리에 남는다.
    const Vec2 centered[] = {{0, 7.5f}, {20, 7.5f}};
    list.Clear();
    REQUIRE(list.TryAddLines(SnapAt({0, 0}, {20, 20}), centered,
                             {.thickness = 1, .antialias = false}, 0));
    REQUIRE(built.From(list));
    for (const DrawVertex& vertex : built.Vertices()) {
        CHECK(vertex.position.y == 7 || vertex.position.y == 8);
    }
}

// 계단선(가로·세로로 꺾이는 1 px 선)은 정사각 이음으로 모서리 픽셀을 한 번만 덮는다: 선분 사각형이
// 모두 정수 경계이고 서로 겹치지 않으며 넓이 합이 덮을 픽셀 수와 같다(래스터 규칙에 기대지 않음).
// 거꾸로 그린 같은 선도 같다.
TEST(UiCore_PixelSnappedStaircaseCoversCornersOnce) {
    SystemAllocator allocator;
    PaintList list(allocator);
    SnapBuilt built(allocator);
    constexpr usize QuadVertices = 4;
    // 가로 2..11(9 px) → 세로 4..10(6 px) → 가로 11..18(7 px).
    constexpr float CoveredPixels = 22;
    const Vec2 forward[] = {{2, 3}, {10, 3}, {10, 9}, {18, 9}};
    const Vec2 backward[] = {{18, 9}, {10, 9}, {10, 3}, {2, 3}};
    // 맞춘 뒤 같은 자리가 되는 점이 낀 경우(촘촘한 데이터·중복 점 — 개정 6): 길이 0 선분을 지운
    // 뒤 같은 세 사각형이다.
    const Vec2 duplicated[] = {{2, 3}, {10, 3}, {10.2f, 3.1f}, {10, 9}, {10, 9}, {18, 9}};
    const Vec2 duplicatedBackward[] = {{18, 9}, {10, 9}, {10.1f, 9.3f}, {10, 3}, {2, 3}};
    // 끝 선분이 맞춘 뒤 길이 0으로 접히는 경우(리뷰): 끝점 규칙은 지운 뒤 남은 끝 선분으로 정한다.
    const Vec2 shortEnd[] = {{2, 3}, {2.2f, 3.1f}, {10, 3}, {10, 9}, {18, 9}};
    const Vec2 shortEndBackward[] = {{18, 9}, {10, 9}, {10, 3}, {2.2f, 3.1f}, {2, 3}};
    const Span<const Vec2> lines[] = {forward,  backward,        duplicated, duplicatedBackward,
                                      shortEnd, shortEndBackward};
    for (const Span<const Vec2> points : lines) {
        list.Clear();
        REQUIRE(list.TryAddLines(SnapAt({0, 0}, {30, 30}), points,
                                 {.thickness = 1, .antialias = false}, 0));
        REQUIRE(built.From(list));
        const Span<const DrawVertex> vertices = built.Vertices();
        REQUIRE(vertices.Size() == 3 * QuadVertices);
        CHECK(SnapAllWhole(vertices));
        Box2<float> quads[3];
        float area = 0;
        for (usize quad = 0; quad < 3; ++quad) {
            Box2<float> box{vertices[quad * QuadVertices].position,
                            vertices[quad * QuadVertices].position};
            for (usize corner = 1; corner < QuadVertices; ++corner) {
                const Vec2 p = vertices[quad * QuadVertices + corner].position;
                box.min = {math::Min(box.min.x, p.x), math::Min(box.min.y, p.y)};
                box.max = {math::Max(box.max.x, p.x), math::Max(box.max.y, p.y)};
            }

            quads[quad] = box;
            area += (box.max.x - box.min.x) * (box.max.y - box.min.y);
        }

        CHECK(area == CoveredPixels);
        for (usize a = 0; a < 3; ++a) {
            for (usize b = a + 1; b < 3; ++b) {
                const float overlapX = math::Min(quads[a].max.x, quads[b].max.x) -
                                       math::Max(quads[a].min.x, quads[b].min.x);
                const float overlapY = math::Min(quads[a].max.y, quads[b].max.y) -
                                       math::Max(quads[a].min.y, quads[b].min.y);
                CHECK((overlapX <= 0 || overlapY <= 0));
            }
        }
    }
}

// 꺾은선 끝에서 접힌 점 묶음은 마지막 원래 점을 남긴다(51장 개정 20): 끝 10.4 뒤의 10.6은 같은
// 가운데 픽셀이지만 끝 경계는 10.6을 따라 11이다 — 10.6까지 곧게 그린 선과 같은 꼭짓점이다.
TEST(UiCore_PixelSnappedCollapsedEndKeepsLastPoint) {
    SystemAllocator allocator;
    PaintList list(allocator);
    SnapBuilt collapsed(allocator);
    SnapBuilt straight(allocator);
    const Vec2 folded[] = {{2, 3}, {10.4f, 3}, {10.6f, 3.1f}};
    const Vec2 direct[] = {{2, 3}, {10.6f, 3}};
    REQUIRE(list.TryAddLines(SnapAt({0, 0}, {30, 30}), folded, {.thickness = 1, .antialias = false},
                             0));
    REQUIRE(collapsed.From(list));
    list.Clear();
    REQUIRE(list.TryAddLines(SnapAt({0, 0}, {30, 30}), direct, {.thickness = 1, .antialias = false},
                             0));
    REQUIRE(straight.From(list));
    const Span<const DrawVertex> a = collapsed.Vertices();
    const Span<const DrawVertex> b = straight.Vertices();
    REQUIRE(a.Size() == b.Size());
    float maxX = 0;
    for (usize i = 0; i < a.Size(); ++i) {
        CHECK(a[i].position == b[i].position);
        maxX = math::Max(maxX, a[i].position.x);
    }

    CHECK(maxX == 11.0f);
}

// 벡터 래스터 상자: 배율 0.73에서 11 UI 아이콘은 8 px로 래스터하고, 축 정렬이면 왼쪽 위만 맞춰
// 위치 x.5에서도 정확히 8 px다(꼭짓점마다 맞추면 7·9 px가 될 수 있다). 회전이면 꼭짓점마다
// 맞춘다. 조각(region) 기록은 래스터 크기를 싣지 않는다.
TEST(UiCore_PixelSnapPlacesVectorRastersOneToOne) {
    SystemAllocator allocator;
    SnapVectorResolver resolver;
    PaintList list(allocator);
    list.SetVectorImageResolver(&resolver);
    const Brush icon = Brush::Vector(VectorImageKey::FromPath("Common/Pin"), IconSize);
    SnapBuilt built(allocator);
    const float origins[] = {10.0f, 10.5f, 10.25f, 10.75f};
    for (const float x : origins) {
        list.Clear();
        const Geometry geometry =
            Geometry::Root(IconSize, {GraphScale, 0, 0, GraphScale, x, 20.5f});
        REQUIRE(list.TryAddBrush(geometry, icon, SnapWhite, 0));
        CHECK(resolver.lastWidth == IconPixels && resolver.lastHeight == IconPixels);
        REQUIRE(list.Boxes().Size() == 1);
        CHECK(list.Boxes()[0].snapSize == Vec2(IconPixels, IconPixels));
        REQUIRE(built.From(list));
        CHECK(SnapAllWhole(built.Vertices()));
        CHECK(SnapWidthOf(built.Vertices()) == IconPixels);
        CHECK(built.Vertices()[0].position == Vec2(math::Floor(x + 0.5f), 21));
        CHECK(built.Vertices()[2].position ==
              Vec2(math::Floor(x + 0.5f) + IconPixels, 21 + IconPixels));
    }

    // 90도 회전은 꼭짓점마다 맞춘다(정수가 되지만 래스터 크기로 고치지 않는다).
    list.Clear();
    REQUIRE(list.TryAddBrush(Geometry::Root(IconSize, {0, -GraphScale, GraphScale, 0, 10.5f, 30}),
                             icon, SnapWhite, 0));
    REQUIRE(built.From(list));
    CHECK(SnapAllWhole(built.Vertices()));

    list.Clear();
    REQUIRE(list.TryAddBrushRegion(Geometry::Root(IconSize, {}), icon, SnapWhite, 0,
                                   {{0, 0}, {5, 11}}));
    REQUIRE(!list.Boxes().IsEmpty());
    CHECK(list.Boxes()[0].snapSize == Vec2());
}

// 맞춤은 위치만 바꾼다: uv·색·머티리얼 칸(지역 uv·픽셀 크기)은 끈 기록과 같다.
TEST(UiCore_PixelSnapKeepsUvAndMaterialChannels) {
    SystemAllocator allocator;
    PaintList list(allocator);
    PaintBox box{SnapAt({10.4f, 10.6f}, {20.3f, 7.7f}), {0.5f, 0.25f, 1, 1}, 0};
    box.uvStart = {0.1f, 0.2f};
    box.uvEnd = {0.7f, 0.9f};
    REQUIRE(list.TryAddBox(box));
    {
        PaintList::PixelSnappingScope smooth{list, PixelSnapping::Disabled};
        REQUIRE(list.TryAddBox(box));
    }

    SnapBuilt built(allocator);
    REQUIRE(built.From(list));
    REQUIRE(built.Vertices().Size() == 2 * QuadVertices);
    for (usize i = 0; i < QuadVertices; ++i) {
        const DrawVertex& snapped = built.Vertices()[i];
        const DrawVertex& smooth = built.Vertices()[QuadVertices + i];
        CHECK(snapped.uv == smooth.uv);
        CHECK(snapped.color == smooth.color);
        CHECK(snapped.material == smooth.material);
        CHECK(snapped.position != smooth.position);
    }
}

// 정점만 갱신하는 판(Update)도 Build와 같은 맞춤을 낸다.
TEST(UiCore_PixelSnapUpdateMatchesBuild) {
    SystemAllocator allocator;
    auto made = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Element> root = made.Value();
    root->SetGeometry(Geometry::Root({100, 100}, {}));
    auto probe = SnapAddTo<SnapProbe>(allocator, *root, SnapAt({10, 10}, {20, 20}));
    REQUIRE(probe);
    CacheRoot cache(allocator);
    REQUIRE(cache.Update(*root, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(cache));
    probe->Shift(0.6f);
    REQUIRE(cache.Update(*root, 0));
    REQUIRE(batch.Update(cache));
    CHECK(!batch.ChangedVertices().IsEmpty());
    SnapBuilt fresh(allocator);
    REQUIRE(fresh.From(cache.List()));
    REQUIRE(batch.Vertices().Size() == fresh.Vertices().Size());
    for (usize i = 0; i < fresh.Vertices().Size(); ++i) {
        CHECK(batch.Vertices()[i].position == fresh.Vertices()[i].position);
    }

    CHECK(batch.Vertices()[0].position == Vec2(11, 11));
}

// 뿌리는 맞춤이고, Disabled 조상 아래 Inherit 자손은 끄며, 가까운 조상(SnapToPixel)이 이긴다.
// 지연 요소는 풀 때 조상 사슬의 값을 받는다.
TEST(UiCore_ElementPixelSnappingIsInheritedByDescendants) {
    SystemAllocator allocator;
    auto made = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Element> root = made.Value();
    root->SetGeometry(Geometry::Root({200, 200}, {}));
    auto plain = SnapAddTo<SnapProbe>(allocator, *root, SnapAt({0, 0}, {10, 10}));
    auto smooth = SnapAddTo<Element>(allocator, *root, SnapAt({0, 0}, {200, 200}));
    REQUIRE(plain && smooth);
    smooth->SetPixelSnapping(PixelSnapping::Disabled);
    CHECK(smooth->GetPixelSnapping() == PixelSnapping::Disabled);
    auto inherits = SnapAddTo<SnapProbe>(allocator, *smooth, SnapAt({0, 0}, {11, 11}));
    auto snapped = SnapAddTo<SnapProbe>(allocator, *smooth, SnapAt({0, 0}, {12, 12}));
    auto deferred = SnapAddTo<SnapDeferredProbe>(allocator, *smooth, SnapAt({0, 0}, {13, 13}));
    REQUIRE(inherits && snapped && deferred);
    snapped->SetPixelSnapping(PixelSnapping::SnapToPixel);

    PaintList list(allocator);
    REQUIRE(root->Paint(list, 0));
    const PaintBox* plainBox = SnapBoxOfSize(list, {10, 10});
    const PaintBox* inheritsBox = SnapBoxOfSize(list, {11, 11});
    const PaintBox* snappedBox = SnapBoxOfSize(list, {12, 12});
    const PaintBox* deferredBox = SnapBoxOfSize(list, {13, 13});
    REQUIRE(plainBox && inheritsBox && snappedBox && deferredBox);
    CHECK(plainBox->pixelSnap);
    CHECK(!inheritsBox->pixelSnap);
    CHECK(snappedBox->pixelSnap);
    CHECK(!deferredBox->pixelSnap);
    // 그리기가 끝나면 목록 값은 뿌리 값으로 돌아온다.
    CHECK(list.IsPixelSnapping());
}

// 바꾸면 cache가 다시 기록해 새 값을 준다. 지역 cache를 가진 조상 아래에서도 물려받는다.
TEST(UiCore_ElementPixelSnappingRebuildsTheCache) {
    SystemAllocator allocator;
    auto made = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Element> root = made.Value();
    root->SetGeometry(Geometry::Root({100, 100}, {}));
    auto probe = SnapAddTo<SnapProbe>(allocator, *root, SnapAt({0, 0}, {10, 10}));
    REQUIRE(probe);
    CacheRoot cache(allocator);
    REQUIRE(cache.Update(*root, 0));
    REQUIRE(cache.List().Boxes().Size() == 1);
    CHECK(cache.List().Boxes()[0].pixelSnap);

    root->SetPixelSnapping(PixelSnapping::Disabled);
    REQUIRE(cache.Update(*root, 0));
    CHECK(cache.LastUpdate().rebuilt);
    CHECK(!cache.List().Boxes()[0].pixelSnap);
    // 같은 값이면 다시 만들지 않는다.
    root->SetPixelSnapping(PixelSnapping::Disabled);
    REQUIRE(cache.Update(*root, 0));
    CHECK(!cache.LastUpdate().rebuilt);

    // cache 뿌리가 물려받는 값이 바뀌어도 다시 만든다.
    root->SetPixelSnapping(PixelSnapping::Inherit);
    REQUIRE(cache.Update(*root, 0));
    CHECK(cache.List().Boxes()[0].pixelSnap);
    REQUIRE(cache.Update(*root, 0, SnapWhite, false, false));
    CHECK(cache.LastUpdate().rebuilt);
    CHECK(!cache.List().Boxes()[0].pixelSnap);
}

} // namespace rocks::ui
