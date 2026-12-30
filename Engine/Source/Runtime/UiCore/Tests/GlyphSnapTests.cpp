#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

// 글리프 픽셀 맞춤 시험이다. 축 정렬 변환이면 글리프 왼쪽 위를 창 픽셀에 맞추고(가운데 정렬로 생긴
// 0.5 px가 보간으로 뿌옇게 보이지 않게), 회전·기울임이 있으면 그대로 둔다.

namespace rocks::ui {

namespace {

PaintGlyph MakeGlyph(Vec2 position) noexcept {
    return {position, {6, 10}, SlotHandle{3, 1}, {{0, 0}, {0.5f, 0.5f}}};
}

// 배율마다 글리프를 "다시 래스터"하는 가짜 resolver다. 배율 s 래스터는 (6s × 10s) 화소, bearing
// (1s, −8s)이고 텍스처 id 번호가 배율의 16배다.
class ScaledGlyphs final : public GlyphResolver {
public:
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource& source, float scale,
                                  const PaintGlyphOutline& outline) noexcept override {
        lastScale = scale;
        lastOutline = outline;
        ++calls;
        if (source.glyphIndex == 0) {
            return Result<ResolvedGlyph>::Success({});
        }

        if (failing) {
            return Result<ResolvedGlyph>::Failure(ErrorCode::OutOfMemory);
        }

        ResolvedGlyph resolved;
        resolved.resource = SlotHandle{static_cast<uint32>(scale * 16), 1};
        resolved.uv = {{0.25f, 0.25f}, {0.75f, 0.75f}};
        resolved.offset = {math::Round(1 * scale), -math::Round(8 * scale)};
        resolved.size = {math::Round(6 * scale), math::Round(10 * scale)};
        return Result<ResolvedGlyph>::Success(resolved);
    }

    uint64 ResourceRevision() const noexcept override {
        return revision;
    }

    uint64 revision = 0;
    float lastScale = 0;
    PaintGlyphOutline lastOutline{};
    int32 calls = 0;
    bool failing = false;
};

// 배율 1 래스터(bearing (1, 8))로 펜 위치 pen에 놓인 글리프다.
PaintGlyph MakeSourceGlyph(ScaledGlyphs& resolver, Vec2 pen, uint32 index = 7) noexcept {
    PaintGlyph glyph = MakeGlyph(pen + Vec2{1, -8});
    glyph.source = {.resolver = &resolver, .glyphIndex = index, .size = 9, .penOffset = {-1, 8}};
    return glyph;
}

} // namespace

TEST(UiCore_GlyphRunSnapsToWholePixelsWhenAxisAligned) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 창 좌표 (10.5, 20.25)에 놓인 레이블 안 (0.25, 0.5) 글리프다.
    const Geometry label = Geometry::Root({100, 20}, {1, 0, 0, 1, 10.5f, 20.25f});
    const PaintGlyph glyphs[] = {MakeGlyph({0.25f, 0.5f}), MakeGlyph({6.5f, 0.5f})};
    REQUIRE(list.TryAddGlyphRun(label, glyphs, {1, 1, 1, 1}, 0));
    REQUIRE(list.Boxes().Size() == 2);
    for (const PaintBox& box : list.Boxes()) {
        const AffineTransform2D& at = box.geometry.render;
        CHECK(at.tx == math::Round(at.tx) && at.ty == math::Round(at.ty));
    }

    // 10.75 → 11, 20.75 → 21이다. 크기는 바뀌지 않는다.
    CHECK(list.Boxes()[0].geometry.render.tx == 11 && list.Boxes()[0].geometry.render.ty == 21);
    CHECK((list.Boxes()[0].geometry.size == Vec2{6, 10}));
}

TEST(UiCore_GlyphRunSnapsInScaledSpace) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 배율 1.5(DPI)에서는 창 픽셀 기준으로 맞춘다: 로컬 0.3 → 창 10 + 0.45 → 10.
    const Geometry label = Geometry::Root({100, 20}, {1.5f, 0, 0, 1.5f, 10, 4});
    const PaintGlyph glyph = MakeGlyph({0.3f, 0.5f});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    const AffineTransform2D& at = list.Boxes()[0].geometry.render;
    CHECK(math::Abs(at.tx - 10.0f) < 1e-4f && math::Abs(at.ty - 5.0f) < 1e-4f);
}

TEST(UiCore_GlyphRunKeepsSubpixelPositionWhenSheared) {
    SystemAllocator allocator;
    PaintList list(allocator);
    // 기울인 글자는 픽셀 격자와 맞지 않으므로 맞추지 않는다.
    const Geometry label = Geometry::Root({100, 20}, {1, 0, 0.4f, 1, 10.5f, 20.25f});
    const PaintGlyph glyph = MakeGlyph({0.25f, 0});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    CHECK(math::Abs(list.Boxes()[0].geometry.render.tx - 10.75f) < 1e-4f);
}

// 픽셀 맞춤을 끈 범위(Disabled)의 비트맵 글리프는 소수 위치에 그대로 놓인다(UE는 글리프를 따로
// 반올림하지 않고 정점 Rounding만 쓴다 — Docs/Design/UiToolkit 52.2절 3). 다시 래스터하는 배율의
// 펜 위치도 맞추지 않는다.
TEST(UiCore_GlyphRunKeepsSubpixelPositionWhenSnappingIsDisabled) {
    SystemAllocator allocator;
    PaintList list(allocator);
    PaintList::PixelSnappingScope disabled{list, PixelSnapping::Disabled};
    const Geometry label = Geometry::Root({100, 20}, {1, 0, 0, 1, 10.5f, 20.25f});
    const PaintGlyph glyph = MakeGlyph({0.25f, 0.5f});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    const AffineTransform2D& at = list.Boxes()[0].geometry.render;
    CHECK(math::Abs(at.tx - 10.75f) < 1e-4f && math::Abs(at.ty - 20.75f) < 1e-4f);

    // 배율 2 래스터: 펜 (3.3, 12) → 창 (16.6, 25), 왼쪽 위 = 펜 + bearing (2, −16) / 2.
    list.Clear();
    ScaledGlyphs resolver;
    const Geometry scaled = Geometry::Root({100, 20}, {2, 0, 0, 2, 10, 1});
    const PaintGlyph source = MakeSourceGlyph(resolver, {3.3f, 12});
    {
        PaintList::PixelSnappingScope off{list, PixelSnapping::Disabled};
        REQUIRE(list.TryAddGlyphRun(scaled, {&source, 1}, {1, 1, 1, 1}, 0));
    }

    REQUIRE(list.Boxes().Size() == 1);
    const AffineTransform2D& raster = list.Boxes()[0].geometry.render;
    CHECK(math::Abs(raster.tx - 18.6f) < 1e-4f && math::Abs(raster.ty - 9.0f) < 1e-4f);
}

TEST(UiCore_GlyphRunRerastersAtWindowScale) {
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    // Retina(배율 2) 창 루트다. 펜 (3.3, 12) → 창 (16.6, 25) → 펜 맞춤 (17, 25).
    const Geometry label = Geometry::Root({100, 20}, {2, 0, 0, 2, 10, 1});
    const PaintGlyph glyph = MakeSourceGlyph(resolver, {3.3f, 12});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    CHECK(resolver.lastScale == 2);
    REQUIRE(list.Boxes().Size() == 1);
    const PaintBox& box = list.Boxes()[0];
    // 배율 2 래스터를 늘리지 않고 그린다: 창 크기 12 × 20 화소, 왼쪽 위 = 펜 + (2, −16).
    const AffineTransform2D& at = box.geometry.render;
    CHECK(math::Abs(at.tx - 19.0f) < 1e-4f && math::Abs(at.ty - 9.0f) < 1e-4f);
    CHECK((box.geometry.size == Vec2{6, 10}));
    CHECK(math::Abs(at.m00 * box.geometry.size.x - 12.0f) < 1e-4f);
    CHECK((box.resource == SlotHandle{32, 1}));
    CHECK((box.uvStart == Vec2{0.25f, 0.25f} && box.uvEnd == Vec2{0.75f, 0.75f}));
}

// 90도 돌린 글자(사이드바 탭의 세로 이름)도 창 픽셀에 맞추고 창 배율로 다시 래스터한다.
TEST(UiCore_GlyphRunSnapsAndRerastersOnQuarterTurns) {
    SystemAllocator allocator;
    ScaledGlyphs resolver;
    constexpr float Tolerance = 1e-4f;
    // 아래에서 위로(왼쪽 줄)와 위에서 아래로(오른쪽 줄) 읽는 배율 2 변환이다.
    constexpr AffineTransform2D Turns[] = {{0, 2, -2, 0, 10.3f, 90.6f}, {0, -2, 2, 0, 50.3f, 4.6f}};
    for (const AffineTransform2D& turn : Turns) {
        PaintList list(allocator);
        const Geometry label = Geometry::Root({100, 20}, turn);
        const PaintGlyph glyph = MakeSourceGlyph(resolver, {3.3f, 12});
        REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
        CHECK(resolver.lastScale == 2);
        REQUIRE(list.Boxes().Size() == 1);
        const PaintBox& box = list.Boxes()[0];
        const AffineTransform2D& at = box.geometry.render;
        CHECK(math::Abs(at.tx - math::Round(at.tx)) < Tolerance);
        CHECK(math::Abs(at.ty - math::Round(at.ty)) < Tolerance);
        // 창에서 글자 폭 12는 세로, 높이 20은 가로다.
        CHECK(math::Abs(math::Abs(at.m10) * box.geometry.size.x - 12.0f) < Tolerance);
        CHECK(math::Abs(math::Abs(at.m01) * box.geometry.size.y - 20.0f) < Tolerance);
        // 펜의 창 자리를 반올림한 뒤 bearing (2, −16) 화소를 돌려 더한 자리다.
        const Vec2 pen = turn.Apply({3.3f, 12});
        const float sign = turn.m10 < 0 ? -1.0f : 1.0f;
        CHECK(math::Abs(at.tx - (math::Round(pen.x) + sign * 16.0f)) < Tolerance);
        CHECK(math::Abs(at.ty - (math::Round(pen.y) + sign * 2.0f)) < Tolerance);
    }
}

TEST(UiCore_GlyphRunKeepsScaleOneRaster) {
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    // 배율 1이면 다시 래스터하지 않는다(snapshot·self-test 기준이 그대로다).
    const Geometry label = Geometry::Root({100, 20}, {1, 0, 0, 1, 10.5f, 0});
    const PaintGlyph glyph = MakeSourceGlyph(resolver, {3, 12});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    CHECK(resolver.calls == 0);
    CHECK((list.Boxes()[0].resource == SlotHandle{3, 1}));
    CHECK(list.Boxes()[0].geometry.render.tx == 15);
}

TEST(UiCore_GlyphRunQuantizesScaleAndSkipsBlankRaster) {
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    // 배율 1.26은 1/16 단위 1.25로 래스터한다. 빈 래스터(공백)는 그리지 않는다.
    const Geometry label = Geometry::Root({100, 20}, {1.26f, 0, 0, 1.26f, 0, 0});
    const PaintGlyph glyphs[] = {MakeSourceGlyph(resolver, {2, 12}),
                                 MakeSourceGlyph(resolver, {8, 12}, 0)};
    REQUIRE(list.TryAddGlyphRun(label, glyphs, {1, 1, 1, 1}, 0));
    CHECK(resolver.lastScale == 1.25f);
    CHECK(list.Boxes().Size() == 1);
}

TEST(UiCore_GlyphRunStretchesWhenRerasterFails) {
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    resolver.failing = true;
    // 다시 래스터하지 못하면 배율 1 글리프를 늘려 그린다(그리기는 실패하지 않는다).
    const Geometry label = Geometry::Root({100, 20}, {2, 0, 0, 2, 0, 0});
    const PaintGlyph glyph = MakeSourceGlyph(resolver, {3, 12});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    CHECK((list.Boxes()[0].resource == SlotHandle{3, 1}));
    CHECK((list.Boxes()[0].geometry.size == Vec2{6, 10}));
}

// 외곽선 run은 배율 1에서도 외곽선으로 resolve하고(셰이핑 때 만든 외곽선 글리프가 없다), 펜
// 위치에 래스터 bearing을 더해 놓는다(Docs/Design/UiToolkit 45.2절 6항).
TEST(UiCore_GlyphOutlineRunResolvesAtEveryScale) {
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    const PaintGlyphOutline outline{2, true, false};
    const PaintGlyph glyph = MakeSourceGlyph(resolver, {3, 12});
    REQUIRE(list.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {}), {&glyph, 1}, outline,
                                       {1, 0, 0, 1}, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(resolver.lastScale == 1 && resolver.lastOutline == outline);
    CHECK((list.Boxes()[0].resource == SlotHandle{16, 1}));
    CHECK((list.Boxes()[0].geometry.layout.Apply({}) == Vec2{3 + 1, 12 - 8}));
    CHECK((list.Boxes()[0].color == LinearColor{1, 0, 0, 1}));

    // 두 배 창은 배율 2 외곽선 글리프다(창 화소 크기 → 로컬 단위).
    PaintList scaled(allocator);
    REQUIRE(scaled.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {2, 0, 0, 2, 0, 0}), {&glyph, 1},
                                         outline, {1, 0, 0, 1}, 0));
    CHECK(resolver.lastScale == 2);
    CHECK((scaled.Boxes()[0].resource == SlotHandle{32, 1}));
    CHECK((scaled.Boxes()[0].geometry.size == Vec2{6, 10}));
}

// 원본이 없거나 외곽선이 없는(빈 래스터) 글리프는 Skip이면 건너뛰고 Fill이면 채움 글리프를 그
// 색의 실루엣으로 그린다. 공백(채움 크기 0)은 어느 쪽도 그리지 않고 resolve도 하지 않는다.
TEST(UiCore_GlyphOutlineRunSkipsOrFillsMissingOutlines) {
    SystemAllocator allocator;
    ScaledGlyphs resolver;
    const Geometry label = Geometry::Root({100, 20}, {});
    PaintGlyph blank = MakeSourceGlyph(resolver, {20, 12});
    blank.size = {};
    const PaintGlyph glyphs[] = {MakeGlyph({1, 2}), MakeSourceGlyph(resolver, {8, 12}, 0), blank};
    PaintList skipped(allocator);
    REQUIRE(skipped.TryAddGlyphOutlineRun(label, glyphs, {1}, {0, 0, 0, 1}, 0));
    CHECK(skipped.Boxes().IsEmpty());
    CHECK(resolver.calls == 1);

    PaintList filled(allocator);
    const LinearColor shadow{0, 0, 1, 0.5f};
    REQUIRE(filled.TryAddGlyphOutlineRun(label, glyphs, {1}, shadow, 0, GlyphOutlineMissing::Fill));
    REQUIRE(filled.Boxes().Size() == 2);
    for (const PaintBox& box : filled.Boxes()) {
        CHECK((box.resource == SlotHandle{3, 1}) && box.color == shadow);
    }
}

// 두께 0·투명 색은 아무것도 하지 않는다. 값이 그릴 수 없으면 InvalidArgument다. resolve 실패는
// 그 글리프만 건너뛰고 프로세스 누계로 센다(그리기는 성공 — 누계 차이로 본다).
TEST(UiCore_GlyphOutlineRunCountsFailuresAndRejectsBadValues) {
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    const Geometry label = Geometry::Root({100, 20}, {});
    const PaintGlyph glyphs[] = {MakeSourceGlyph(resolver, {3, 12}),
                                 MakeSourceGlyph(resolver, {9, 12})};
    REQUIRE(list.TryAddGlyphOutlineRun(label, glyphs, {0}, {0, 0, 0, 1}, 0));
    REQUIRE(list.TryAddGlyphOutlineRun(label, glyphs, {1}, {0, 0, 0, 0}, 0));
    CHECK(resolver.calls == 0 && list.Boxes().IsEmpty());

    CHECK(list.TryAddGlyphOutlineRun(label, glyphs, {-1}, {0, 0, 0, 1}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list.TryAddGlyphOutlineRun(label, glyphs, {1}, {0, 0, 0, 1}, 0,
                                     static_cast<GlyphOutlineMissing>(7))
              .Error() == ErrorCode::InvalidArgument);

    resolver.failing = true;
    const uint64 before = PaintList::GlyphOutlineFailures();
    REQUIRE(list.TryAddGlyphOutlineRun(label, glyphs, {1}, {0, 0, 0, 1}, 0));
    CHECK(list.Boxes().IsEmpty());
    CHECK(PaintList::GlyphOutlineFailures() - before == 2);

    // 외곽선 그림자(Fill)는 실패해도 채움 실루엣으로 그려 그림자가 빠지지 않는다.
    PaintList filled(allocator);
    REQUIRE(filled.TryAddGlyphOutlineRun(label, glyphs, {1}, {0, 0, 0, 1}, 0,
                                         GlyphOutlineMissing::Fill));
    REQUIRE(filled.Boxes().Size() == 2);
    CHECK((filled.Boxes()[0].resource == SlotHandle{3, 1}));
    CHECK(PaintList::GlyphOutlineFailures() - before == 4);
}

// 1/16 단위로 맞춘 배율이 1인 변환(0.98·1.03 — 버튼 눌림 확대처럼)은 채움과 외곽선 모두 배율 1
// 래스터를 늘려 그린다. 두 run의 규칙이 같아야 외곽선 고리가 채움과 맞는다(45.2절 6항).
TEST(UiCore_GlyphOutlineRunMatchesFillNearUnitScale) {
    SystemAllocator allocator;
    ScaledGlyphs resolver;
    const PaintGlyph glyph = MakeSourceGlyph(resolver, {3, 12});
    const PaintGlyphOutline outline{2, false, false};
    constexpr float NearUnitScales[] = {0.98f, 1.03f};
    for (const float scale : NearUnitScales) {
        const Geometry label = Geometry::Root({100, 20}, {scale, 0, 0, scale, 0.3f, 0.6f});
        PaintList fill(allocator);
        REQUIRE(fill.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
        PaintList ring(allocator);
        REQUIRE(ring.TryAddGlyphOutlineRun(label, {&glyph, 1}, outline, {0, 0, 0, 1}, 0));
        REQUIRE(fill.Boxes().Size() == 1 && ring.Boxes().Size() == 1);
        CHECK(resolver.lastScale == 1);
        // 가짜 외곽선 래스터는 채움과 같은 크기·bearing이라 두 상자가 같은 자리·크기다.
        CHECK((ring.Boxes()[0].geometry.size == fill.Boxes()[0].geometry.size));
        CHECK((ring.Boxes()[0].geometry.render.tx == fill.Boxes()[0].geometry.render.tx));
        CHECK((ring.Boxes()[0].geometry.render.ty == fill.Boxes()[0].geometry.render.ty));
    }
}

// 글리프 텍스처를 비운 뒤(ResourceRevision이 오른 뒤) 기록하면 배율 1이어도 resolver에게 다시 받아
// 셰이핑이 놓은 자리에 그대로 그린다. 받지 못하면 놓은 텍스처를 쓰지 않고 그 글리프를 건너뛴다
// (Docs/Design/Font 13.3절).
TEST(UiCore_GlyphRunResolvesAgainAfterTheTexturesAreReleased) {
    constexpr SlotHandle UnitScaleResource{16, 1};
    SystemAllocator allocator;
    PaintList list(allocator);
    ScaledGlyphs resolver;
    const Geometry label = Geometry::Root({100, 20}, {1, 0, 0, 1, 10.5f, 20.25f});
    const PaintGlyph glyph = MakeSourceGlyph(resolver, {3.25f, 12});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(list.Boxes().Size() == 1);
    const PaintBox before = list.Boxes()[0];
    CHECK(resolver.calls == 0 && before.resource == glyph.resource);

    resolver.revision = 1;
    list.Clear();
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(list.Boxes().Size() == 1);
    const PaintBox& after = list.Boxes()[0];
    CHECK(resolver.calls == 1 && resolver.lastScale == 1);
    CHECK((after.resource == UnitScaleResource));
    CHECK((after.uvStart == Vec2{0.25f, 0.25f}));
    CHECK((after.geometry.size == before.geometry.size));
    CHECK(after.geometry.render.tx == before.geometry.render.tx);
    CHECK(after.geometry.render.ty == before.geometry.render.ty);

    resolver.failing = true;
    list.Clear();
    const uint64 failures = PaintList::GlyphResolveFailures();
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    CHECK(list.Boxes().IsEmpty());
    CHECK(PaintList::GlyphResolveFailures() == failures + 1);

    // 비운 뒤 만든 글리프는 배율 1에서 다시 찾지 않는다.
    resolver.calls = 0;
    PaintGlyph fresh = glyph;
    fresh.source.resourceRevision = 1;
    list.Clear();
    REQUIRE(list.TryAddGlyphRun(label, {&fresh, 1}, {1, 1, 1, 1}, 0));
    CHECK(resolver.calls == 0 && list.Boxes().Size() == 1);
}

} // namespace rocks::ui
