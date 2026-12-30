#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

// 기록 공간 시험이다(Docs/Design/UiToolkit 45.7절 SH-F2). PaintList의 모든 기록 진입점이 받은
// geometry에 기록 공간을 한 번만 곱하고, clip 축 판정·글리프 화소 맞춤·벡터 래스터 크기가 그
// 공간의 화소로 계산되며, 캐시는 공간이 바뀔 때만 다시 기록한다.

namespace rocks::ui {

namespace {

// 배율 2 + 이동 공간이다(2의 거듭제곱이라 미리 곱한 geometry와 실수 결과가 정확히 같다).
constexpr AffineTransform2D ScaledSpace{2, 0, 0, 2, 5, 3};
constexpr SlotHandle GlyphPage{3, 1};
constexpr SlotHandle VectorPage{7, 1};

Geometry PreSpaced(const Geometry& geometry) noexcept {
    return {geometry.size, ScaledSpace.Compose(geometry.layout),
            ScaledSpace.Compose(geometry.render)};
}

// 배율마다 글리프·외곽선을 "다시 래스터"하는 가짜 resolver다(배율 s 래스터는 6s × 10s 화소).
class SpaceGlyphs final : public GlyphResolver {
public:
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource&, float scale,
                                  const PaintGlyphOutline& outline) noexcept override {
        lastScale = scale;
        ResolvedGlyph resolved;
        resolved.resource = GlyphPage;
        resolved.offset = {math::Round(1 * scale) - outline.size, -math::Round(8 * scale)};
        resolved.size = {math::Round(6 * scale) + 2 * outline.size, math::Round(10 * scale)};
        return Result<ResolvedGlyph>::Success(resolved);
    }

    float lastScale = 0;
};

// 받은 래스터 크기를 적는 벡터 resolver다.
class SpaceVectors final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32 width,
                                        uint32 height) noexcept override {
        lastWidth = width;
        lastHeight = height;
        return Result<ResolvedVectorImage>::Success({VectorPage, {{0, 0}, {1, 1}}});
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    uint32 lastWidth = 0;
    uint32 lastHeight = 0;
};

PaintGlyph MakeSpaceGlyph(SpaceGlyphs& resolver, Vec2 position) noexcept {
    PaintGlyph glyph{position, {6, 10}, GlyphPage, {{0, 0}, {0.5f, 0.5f}}};
    glyph.source = {.resolver = &resolver, .glyphIndex = 7, .size = 9, .penOffset = {-1, 8}};
    return glyph;
}

// 진입점마다 한 번씩 기록한다. spaced이면 원래 geometry를, 아니면 미리 곱한 geometry를 준다.
bool RecordEveryEntry(PaintList& list, bool spaced, SpaceGlyphs& glyphs) noexcept {
    const auto at = [spaced](const Geometry& geometry) noexcept {
        return spaced ? geometry : PreSpaced(geometry);
    };
    const Geometry area = Geometry::Root({40, 20}, {1, 0, 0, 1, 10.25f, 4.5f});
    const PaintGlyph glyph = MakeSpaceGlyph(glyphs, {0.3f, 0.6f});
    const GradientStop stops[] = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
    const Vec2 points[] = {{0, 0}, {10, 5}, {20, 0}};
    Brush shadowed = Brush::RoundedBox({1, 1, 1, 1}, 4);
    shadowed.shadow = {.offset = {0, 2}, .blur = 4, .color = {0, 0, 0, 0.5f}};
    const Brush vector = Brush::Vector(VectorImageKey::FromPath("Common/Check"), {16, 16});
    GlassPaint alone;
    GlassPaint member;
    member.group = 1;
    member.shape.rect = {{4, 2}, {24, 12}};
    member.space = at(area);
    // 원본 없는 글리프는 외곽선 run이 채움 실루엣으로 대신 그린다(Fill — 내부 글리프 run 경로).
    const PaintGlyph plain{{2.3f, 0.6f}, {6, 10}, GlyphPage, {{0, 0}, {0.5f, 0.5f}}};
    return list.PushClip(at(area)) && list.TryAddBox({at(area), {1, 1, 1, 1}, 0}) &&
           list.TryAddGlyphRun(at(area), {&glyph, 1}, {1, 1, 1, 1}, 0) &&
           list.TryAddGlyphOutlineRun(at(area), {&glyph, 1}, {.size = 1}, {0, 0, 0, 1}, 0) &&
           list.TryAddGlyphOutlineRun(at(area), {&plain, 1}, {.size = 1}, {0, 0, 0, 1}, 0,
                                      GlyphOutlineMissing::Fill) &&
           list.TryAddGradient(at(area), stops, GradientAxis::Horizontal, {}, 0) &&
           list.TryAddBrush(at(area), shadowed, {1, 1, 1, 1}, 0) &&
           list.TryAddBrushRegion(at(area), vector, {1, 1, 1, 1}, 0, {{2, 2}, {30, 18}}) &&
           list.TryAddBoxShadow(at(area), {}, {.blur = 2, .color = {0, 0, 0, 1}}, 0) &&
           list.TryAddLines(at(area), points, {}, 0) &&
           list.TryAddTriangles(at(area), points, {1, 1, 1, 1}, 0) &&
           list.TryAddGlass(at(area), alone, 0) && list.TryAddGlass(at(area), member, 0);
}

// 지역 캐시를 쓰는 요소다(UiFramework CachePanel과 같은 경로).
class LocalCacheProbe final : public Element {
    ROCKS_UI_ELEMENT(LocalCacheProbe, Element)

public:
    explicit LocalCacheProbe(Allocator& allocator) noexcept : Element(allocator), cache(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), {1, 1, 1, 1}, layer});
    }

    CacheRoot* LocalPaintCache() const noexcept override {
        return &cache;
    }

    mutable CacheRoot cache;
};

// 한 상자를 그리는 요소다.
class SpaceBoxProbe final : public Element {
    ROCKS_UI_ELEMENT(SpaceBoxProbe, Element)

public:
    explicit SpaceBoxProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), {1, 1, 1, 1}, layer});
    }
};

} // namespace

// 모든 진입점은 기록 공간을 한 번만 곱한다: 공간 기록과 미리 곱한 geometry의 항등 기록이
// 같다(두 번 곱하면 배율 4가 된다). 글리프·벡터 래스터는 공간 배율(2)로 고른다.
TEST(UiCore_RecordSpaceAppliesOncePerEntry) {
    SystemAllocator allocator;
    SpaceGlyphs glyphs;
    SpaceVectors vectors;
    PaintList expected(allocator);
    expected.SetVectorImageResolver(&vectors);
    REQUIRE(RecordEveryEntry(expected, false, glyphs));
    const uint32 expectedWidth = vectors.lastWidth;
    // 벡터 brush 래스터는 전체 크기 40 × 배율 2다(조각 영역과 무관하다).
    CHECK(expectedWidth == 80);

    PaintList spaced(allocator);
    spaced.SetVectorImageResolver(&vectors);
    spaced.SetRecordSpace(ScaledSpace);
    CHECK(spaced.RecordSpace() == ScaledSpace);
    REQUIRE(RecordEveryEntry(spaced, true, glyphs));
    CHECK(glyphs.lastScale == 2);
    CHECK(vectors.lastWidth == expectedWidth);
    REQUIRE(spaced.Boxes().Size() == expected.Boxes().Size());
    for (usize i = 0; i < spaced.Boxes().Size(); ++i) {
        CHECK(spaced.Boxes()[i] == expected.Boxes()[i]);
    }

    REQUIRE(spaced.Glass().Size() == 2);
    CHECK(spaced.Glass()[0] == expected.Glass()[0]);
    CHECK(spaced.Glass()[1] == expected.Glass()[1]);
    CHECK(spaced.Points().Size() == expected.Points().Size());

    // Clear는 공간을 유지한다.
    spaced.Clear();
    CHECK(spaced.RecordSpace() == ScaledSpace);
}

// 회전한 요소의 역을 공간으로 주면 그 요소의 clip은 공간에서 축 정렬 사각형이다(창 좌표로는
// stencil zone — 45.7절 SH-F4). 상쇄한 회전의 실수 오차는 0으로 맞춘다.
TEST(UiCore_RecordSpaceCancelsRotatedClips) {
    SystemAllocator allocator;
    constexpr float Cosine = 0.8660254f;
    constexpr float Sine = 0.5f;
    constexpr float BoundsTolerance = 1e-4f;
    const Geometry rotated = Geometry::Root({30, 12}, {Cosine, Sine, -Sine, Cosine, 40, 8});
    PaintList window(allocator);
    REQUIRE(window.PushClip(rotated));
    REQUIRE(window.TryAddBox({rotated, {1, 1, 1, 1}, 0}));
    CHECK(window.Boxes()[0].clipZoneCount == 1);

    AffineTransform2D inverse;
    REQUIRE(rotated.render.TryInverse(inverse));
    PaintList surface(allocator);
    surface.SetRecordSpace(inverse);
    REQUIRE(surface.PushClip(rotated));
    REQUIRE(surface.TryAddBox({rotated, {1, 1, 1, 1}, 0}));
    const PaintBox& box = surface.Boxes()[0];
    CHECK(box.geometry.render.m01 == 0 && box.geometry.render.m10 == 0);
    CHECK(box.hasClip && !box.emptyClip && box.clipZoneCount == 0);
    CHECK(math::Abs(box.clip.min.x) < BoundsTolerance &&
          math::Abs(box.clip.min.y) < BoundsTolerance);
    CHECK(math::Abs(box.clip.max.x - 30) < BoundsTolerance);
    CHECK(math::Abs(box.clip.max.y - 12) < BoundsTolerance);
}

// 글리프는 공간 화소에 맞춘다: 요소가 소수 위치로 옮겨도 공간이 그 이동을 상쇄하면 기록이 같다.
TEST(UiCore_RecordSpaceSnapsGlyphsInSpacePixels) {
    SystemAllocator allocator;
    const PaintGlyph glyph{{0.25f, 0.5f}, {6, 10}, GlyphPage, {{0, 0}, {0.5f, 0.5f}}};
    const auto record = [&](PaintList& list, Vec2 origin) noexcept {
        const Geometry label = Geometry::Root({40, 20}, {1, 0, 0, 1, origin.x, origin.y});
        AffineTransform2D inverse;
        (void)label.render.TryInverse(inverse);
        list.SetRecordSpace(inverse);
        return static_cast<bool>(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    };
    PaintList first(allocator);
    PaintList second(allocator);
    REQUIRE(record(first, {10.3f, 4.6f}));
    REQUIRE(record(second, {20.7f, 9.1f}));
    const AffineTransform2D& at = first.Boxes()[0].geometry.render;
    CHECK(at.tx == 0 && at.ty == 1);
    CHECK(first.Boxes()[0] == second.Boxes()[0]);
}

// 작은 성분 정리는 상쇄한 회전 오차만 지운다: 진짜로 조금 회전한 자식(0.01 rad)은 배율 1.25
// 공간에서도 회전이 남아 clip이 stencil zone이고(45.7절 SH-F4), 아주 납작한 배율의 작은 대각
// 성분은 0이 되지 않는다. SpacedTransform은 기록과 같은 값이다.
TEST(UiCore_RecordSpaceKeepsRealRotationAndFlatScale) {
    SystemAllocator allocator;
    constexpr AffineTransform2D Scale125{1.25f, 0, 0, 1.25f, 0, 0};
    const float angle = 0.01f;
    const Geometry tilted = Geometry::Root(
        {30, 12}, {math::Cos(angle), math::Sin(angle), -math::Sin(angle), math::Cos(angle), 7, 3});
    PaintList list(allocator);
    list.SetRecordSpace(Scale125);
    REQUIRE(list.PushClip(tilted));
    REQUIRE(list.TryAddBox({tilted, {1, 1, 1, 1}, 0}));
    CHECK(list.Boxes()[0].clipZoneCount == 1);
    list.PopClip();
    const AffineTransform2D& kept = list.Boxes()[0].geometry.render;
    CHECK(kept.m01 != 0 && kept.m10 != 0);
    CHECK(kept == list.SpacedTransform(tilted.render));

    const Geometry flat = Geometry::Root({30, 12}, {1, 0, 0, 1e-7f, 0, 0});
    REQUIRE(list.TryAddBox({flat, {1, 1, 1, 1}, 0}));
    CHECK(list.Boxes()[1].geometry.render.m11 > 0);
}

// 공개 TryAddBox에 직접 준 clip(창 좌표)도 공간으로 옮긴다. 공간이 회전이면 zone 하나다(45.7절
// SH-F4).
TEST(UiCore_RecordSpaceMovesDirectBoxClips) {
    SystemAllocator allocator;
    PaintBox box{Geometry::Root({8, 8}, {1, 0, 0, 1, 3, 4}), {1, 1, 1, 1}, 0};
    box.hasClip = true;
    box.clip = {{1, 2}, {11, 12}};
    PaintList list(allocator);
    list.SetRecordSpace(ScaledSpace);
    REQUIRE(list.TryAddBox(box));
    const Box2<float>& clip = list.Boxes()[0].clip;
    CHECK((clip.min == Vec2{7, 7}) && (clip.max == Vec2{27, 27}));

    list.SetRecordSpace({0.8660254f, 0.5f, -0.5f, 0.8660254f, 0, 0});
    REQUIRE(list.TryAddBox(box));
    CHECK(list.Boxes()[1].hasClip && list.Boxes()[1].clipZoneCount == 1);
}

// TryAppendRecorded는 공간을 곱하지 않는다(같은 공간 기록이라는 계약).
TEST(UiCore_RecordSpaceLeavesAppendedRecords) {
    SystemAllocator allocator;
    PaintList source(allocator);
    REQUIRE(source.TryAddBox({Geometry::Root({8, 8}, {1, 0, 0, 1, 3, 4}), {1, 1, 1, 1}, 0}));
    PaintList target(allocator);
    target.SetRecordSpace(ScaledSpace);
    REQUIRE(target.TryAppendRecorded(source.Boxes(), source.Pools()));
    REQUIRE(target.Boxes().Size() == 1);
    CHECK(target.Boxes()[0] == source.Boxes()[0]);
}

// CacheRoot: 공간이 바뀌면 다시 기록하고, 같은 값이면 다시 기록하지 않는다.
TEST(UiCore_CacheRootRebuildsOnlyWhenRecordSpaceChanges) {
    SystemAllocator allocator;
    SpaceBoxProbe probe(allocator);
    REQUIRE(probe.Prepass(1));
    REQUIRE(probe.Arrange(Geometry::Root({20, 10}, {1, 0, 0, 1, 6, 2})));
    CacheRoot cache(allocator);
    REQUIRE(cache.Update(probe, 0));
    const uint64 recorded = cache.Revision();

    cache.SetRecordSpace({});
    REQUIRE(cache.Update(probe, 0));
    CHECK(cache.Revision() == recorded);
    CHECK(cache.LastUpdate().paintCalls == 0);

    cache.SetRecordSpace(ScaledSpace);
    REQUIRE(cache.Update(probe, 0));
    CHECK(cache.Revision() != recorded);
    CHECK(cache.LastUpdate().paintCalls == 1);
    REQUIRE(cache.List().Boxes().Size() == 1);
    CHECK(cache.List().Boxes()[0].geometry.render ==
          ScaledSpace.Compose(probe.GetGeometry().render));

    const uint64 spaced = cache.Revision();
    cache.SetRecordSpace(ScaledSpace);
    REQUIRE(cache.Update(probe, 0));
    CHECK(cache.Revision() == spaced);
    CHECK(cache.LastUpdate().paintCalls == 0);
}

// 지역 캐시는 항등 공간 목록에서만 쓴다: 공간 목록에서는 직접 기록하고, 창 기록의 지역 캐시는
// 다시 만들어지지 않는다.
TEST(UiCore_LocalPaintCacheSkipsSpacedLists) {
    SystemAllocator allocator;
    LocalCacheProbe probe(allocator);
    REQUIRE(probe.Prepass(1));
    REQUIRE(probe.Arrange(Geometry::Root({20, 10}, {1, 0, 0, 1, 6, 2})));
    PaintList window(allocator);
    REQUIRE(probe.Paint(window, 0));
    REQUIRE(window.Boxes().Size() == 1);
    const uint64 cached = probe.cache.Revision();

    PaintList surface(allocator);
    surface.SetRecordSpace(ScaledSpace);
    REQUIRE(probe.Paint(surface, 0));
    REQUIRE(surface.Boxes().Size() == 1);
    CHECK(surface.Boxes()[0].geometry.render == ScaledSpace.Compose(probe.GetGeometry().render));
    CHECK(probe.cache.Revision() == cached);

    window.Clear();
    REQUIRE(probe.Paint(window, 0));
    CHECK(probe.cache.Revision() == cached);
    CHECK(probe.cache.LastUpdate().paintCalls == 0);
    CHECK(window.Boxes()[0].geometry.render == probe.GetGeometry().render);
}

} // namespace rocks::ui
