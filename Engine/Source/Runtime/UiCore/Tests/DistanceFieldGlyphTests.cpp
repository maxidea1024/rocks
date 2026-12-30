#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

// 거리장 글리프 기록 시험이다(Docs/Design/UiToolkit 49.2절 UO1a·UO1b2). 거리장 글리프는 화소에
// 맞추지 않고(UE ElementBatcher 3793–3806행), resolver가 있으면 그리는 배율·외곽선의 거리장을
// 받는다(UE FontScale별 spread — FontCache 1339–1349행). 외곽선은 낮춘 bias로 그리고(3441–3461행),
// MTSDF 외곽선은 모서리가 mitered가 아니면 Sdf 모드다(3530–3532행). 셰이더 값이 다른 명령은 묶지
// 않는다(3504행).

namespace rocks::ui {

namespace distance_field_glyph_file {

constexpr float PixelSpread = 8;
constexpr float EmSpread = 0.25f;
// em 바깥 spread 0.15 ÷ emSpread다.
constexpr float FillBias = 0.6f;
constexpr float EmSize = 16;
constexpr float ValueTolerance = 1e-5f;

// 부른 배율·외곽선을 기억하는 resolver다. field가 거리장이면 거리장 글리프를, 아니면 비트맵
// 글리프를 준다.
class CountingGlyphs final : public GlyphResolver {
public:
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource&, float scale,
                                  const PaintGlyphOutline& outline) noexcept override {
        ++calls;
        lastScale = scale;
        lastOutline = outline;
        ResolvedGlyph resolved;
        resolved.resource = SlotHandle{9, 1};
        resolved.distanceField = field;
        // 거리장은 화소 경계가 아닌 quad 값, 비트맵은 정수 bearing·크기다(실제 cache와 같다).
        const bool distanceField = field.mode != PaintDistanceFieldMode::None;
        resolved.offset = distanceField ? Vec2{1.25f, -9.5f} : Vec2{1, -9};
        resolved.size = distanceField ? Vec2{13, 20.5f} : Vec2{13, 20};
        return Result<ResolvedGlyph>::Success(resolved);
    }

    int32 calls = 0;
    float lastScale = 0;
    PaintGlyphOutline lastOutline{};
    PaintDistanceField field{};
};

PaintDistanceField MakeField(PaintDistanceFieldMode mode, bool multichannel) noexcept {
    PaintDistanceField field;
    field.mode = mode;
    field.multichannel = multichannel;
    field.pixelSpread = PixelSpread;
    field.emSpread = EmSpread;
    field.bias = FillBias;
    field.emSize = EmSize;
    return field;
}

// resolver가 null이면 셰이핑 때 받은 거리장을 그대로 그리는 글리프다(UO1a 규칙).
PaintGlyph MakeFieldGlyph(GlyphResolver* resolver, Vec2 position,
                          const PaintDistanceField& field) noexcept {
    PaintGlyph glyph{position, {6.5f, 10.25f}, SlotHandle{3, 1}, {{0.125f, 0}, {0.5f, 0.5f}}};
    glyph.source = {.resolver = resolver, .glyphIndex = 7, .size = 12, .penOffset = {-1, 8}};
    glyph.distanceField = field;
    return glyph;
}

bool Near(float value, float expected) noexcept {
    return math::Abs(value - expected) <= ValueTolerance;
}

// 거리장 상자 하나를 그리는 Element다(색·거리장 값을 바꿔 가며 CacheRoot 갱신을 본다).
class FieldBoxProbe final : public Element {
    ROCKS_UI_ELEMENT(FieldBoxProbe, Element)

public:
    explicit FieldBoxProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        PaintBox box{GetGeometry(), color, layer};
        box.resource = SlotHandle{3, 1};
        box.distanceField = field;
        return list.TryAddBox(box);
    }

    LinearColor color{1, 1, 1, 1};
    PaintDistanceField field = MakeField(PaintDistanceFieldMode::Msdf, true);
};

} // namespace distance_field_glyph_file

// resolver 없는 거리장 글리프는 축 정렬 배율 2(비트맵이면 다시 래스터하고 화소에 맞춘다)에서도 그
// 사각형을 그대로 그리고 거리장 값을 상자에 싣는다.
TEST(UiCore_DistanceFieldGlyphRunNeitherSnapsNorRerasters) {
    SystemAllocator allocator;
    PaintList list(allocator);
    distance_field_glyph_file::CountingGlyphs resolver;
    const PaintDistanceField field =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const PaintGlyph glyph =
        distance_field_glyph_file::MakeFieldGlyph(nullptr, {0.3f, 0.2f}, field);
    const Geometry label = Geometry::Root({100, 20}, {2, 0, 0, 2, 10.25f, 4.5f});
    REQUIRE(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(list.Boxes().Size() == 1);
    const PaintBox& box = list.Boxes()[0];
    CHECK(resolver.calls == 0);
    // 창 위치 10.25 + 2 × 0.3 = 10.85, 4.5 + 2 × 0.2 = 4.9 — 맞추지 않는다.
    CHECK(distance_field_glyph_file::Near(box.geometry.render.tx, 10.85f));
    CHECK(distance_field_glyph_file::Near(box.geometry.render.ty, 4.9f));
    CHECK((box.geometry.size == glyph.size));
    CHECK((box.resource == SlotHandle{3, 1}));
    CHECK((box.uvStart == glyph.uv.min) && (box.uvEnd == glyph.uv.max));
    CHECK((box.distanceField == field));

    // 회전한 변환도 같다(거리장이 회전을 맡는다).
    PaintList rotated(allocator);
    REQUIRE(rotated.TryAddGlyphRun(Geometry::Root({100, 20}, {0, 1, -1, 0, 5, 5}), {&glyph, 1},
                                   {1, 1, 1, 1}, 0));
    REQUIRE(rotated.Boxes().Size() == 1);
    CHECK((rotated.Boxes()[0].distanceField == field));
    CHECK(resolver.calls == 0);
}

// 외곽선은 같은 사각형·같은 거리장 페이지에 bias를 외곽선 em ÷ emSpread만큼 낮춰 그린다. 축 정렬
// 등배율이면 외곽선 두께를 그 배율 화소로 반올림한다(UE RoundToFloat(OutlineSize × FontScale)).
TEST(UiCore_DistanceFieldOutlineLowersBiasAndPicksChannel) {
    SystemAllocator allocator;
    distance_field_glyph_file::CountingGlyphs resolver;
    const PaintDistanceField msdf =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(nullptr, {3, 4}, msdf);
    const LinearColor outlineColor{0, 0, 0, 1};
    const PaintGlyphOutline rounded{2, false, false};

    PaintList list(allocator);
    REQUIRE(list.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {}), {&glyph, 1}, rounded,
                                       outlineColor, 0));
    REQUIRE(list.Boxes().Size() == 1);
    const PaintBox& ring = list.Boxes()[0];
    CHECK(resolver.calls == 0);
    // 외곽선 2 ÷ em 16 = 0.125 em → bias 0.6 − 0.125 ÷ 0.25 = 0.1.
    CHECK(distance_field_glyph_file::Near(ring.distanceField.bias, 0.1f));
    // 둥근 모서리 MTSDF 외곽선은 실제 거리 채널(Sdf)이다.
    CHECK(ring.distanceField.mode == PaintDistanceFieldMode::Sdf);
    CHECK(ring.distanceField.multichannel);
    CHECK((ring.geometry.size == glyph.size));
    CHECK((ring.resource == glyph.resource) && (ring.color == outlineColor));

    // mitered 외곽선은 MTSDF 중앙값(Msdf)을 그대로 쓴다.
    PaintList mitered(allocator);
    REQUIRE(mitered.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {}), {&glyph, 1},
                                          {2, true, false}, outlineColor, 0));
    CHECK(mitered.Boxes()[0].distanceField.mode == PaintDistanceFieldMode::Msdf);

    // 배율 1.5에서 외곽선 1.5는 화소 2.25 → 2로 반올림한다: 2 ÷ (16 × 1.5) em.
    PaintList scaled(allocator);
    REQUIRE(scaled.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {1.5f, 0, 0, 1.5f, 0, 0}),
                                         {&glyph, 1}, {1.5f, false, false}, outlineColor, 0));
    const float scaledEm = 2.0f / (16.0f * 1.5f);
    CHECK(distance_field_glyph_file::Near(scaled.Boxes()[0].distanceField.bias,
                                          0.6f - scaledEm / 0.25f));

    // 등배율이 아니면 반올림하지 않는다: 1.5 ÷ 16 em.
    PaintList stretched(allocator);
    REQUIRE(stretched.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {2, 0, 0, 1, 0, 0}),
                                            {&glyph, 1}, {1.5f, false, false}, outlineColor, 0));
    CHECK(distance_field_glyph_file::Near(stretched.Boxes()[0].distanceField.bias,
                                          0.6f - (1.5f / 16.0f) / 0.25f));

    // 한 채널 거리장은 모서리와 무관하게 Sdf다.
    const PaintGlyph single = distance_field_glyph_file::MakeFieldGlyph(
        nullptr, {3, 4}, distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Sdf, false));
    PaintList singleRing(allocator);
    REQUIRE(singleRing.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {}), {&single, 1},
                                             {2, true, false}, outlineColor, 0));
    CHECK(singleRing.Boxes()[0].distanceField.mode == PaintDistanceFieldMode::Sdf);
    CHECK(!singleRing.Boxes()[0].distanceField.multichannel);
    CHECK(resolver.calls == 0);
}

// 그릴 수 없는 거리장 값은 채움·외곽선 run 모두 InvalidArgument이고 아무것도 기록하지 않는다.
TEST(UiCore_DistanceFieldGlyphRejectsBadValues) {
    SystemAllocator allocator;
    distance_field_glyph_file::CountingGlyphs resolver;
    const Geometry label = Geometry::Root({100, 20}, {});
    const PaintDistanceField good =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const float infinity = platform::PlatformMath::Infinity<float>();
    PaintDistanceField bad[11] = {good, good, good, good, good, good, good, good, good, good, good};
    bad[0].multichannel = false;
    bad[1].emSpread = 0;
    bad[2].bias = platform::PlatformMath::QuietNaN<float>();
    bad[3].mode = static_cast<PaintDistanceFieldMode>(7);
    bad[4].emSize = 0;
    bad[5].pixelSpread = 0;
    bad[6].pixelSpread = -1;
    bad[7].emSpread = infinity;
    bad[8].emSize = infinity;
    // bias가 0이면 거리장 끝까지 반투명, 1이면 글자 안쪽 끝이 가장자리다.
    bad[9].bias = 0;
    bad[10].bias = 1;
    for (const PaintDistanceField& field : bad) {
        const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(nullptr, {1, 1}, field);
        PaintList list(allocator);
        CHECK(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(list.TryAddGlyphOutlineRun(label, {&glyph, 1}, {1, false, false}, {0, 0, 0, 1}, 0)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(list.Boxes().IsEmpty());
    }

    // 거리장 외곽선 글리프는 텍스처가 있어야 한다.
    PaintGlyph missing = distance_field_glyph_file::MakeFieldGlyph(nullptr, {1, 1}, good);
    missing.resource = {};
    PaintList list(allocator);
    CHECK(list.TryAddGlyphOutlineRun(label, {&missing, 1}, {1, false, false}, {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);

    // 바깥 spread(0.15 em = 2.4 단위)보다 두꺼운 외곽선은 bias가 0 이하라 그릴 수 없다.
    const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(nullptr, {1, 1}, good);
    CHECK(list.TryAddGlyphOutlineRun(label, {&glyph, 1}, {3, false, false}, {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);
    // 투명한 외곽선은 그리지 않으므로 두께를 보지 않는다(49.2절 UO1a 리뷰 반영).
    CHECK(list.TryAddGlyphOutlineRun(label, {&glyph, 1}, {3, false, false}, {0, 0, 0, 0}, 0));
    CHECK(list.Boxes().IsEmpty());
    CHECK(resolver.calls == 0);
}

// 공개 TryAddBox로 들어온 거리장 상자도 값·텍스처·사각형 종류를 검사한다(둥근 상자·머티리얼이
// 그리기 종류에서 거리장을 조용히 이기지 않게).
TEST(UiCore_DistanceFieldBoxesAreCheckedOnTryAddBox) {
    SystemAllocator allocator;
    PaintList list(allocator);
    PaintBox box{Geometry::Root({8, 8}, {}), {1, 1, 1, 1}, 0};
    box.resource = SlotHandle{3, 1};
    box.distanceField = distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Sdf, false);
    REQUIRE(list.TryAddBox(box));

    PaintBox bad = box;
    bad.distanceField.bias = 0;
    CHECK(list.TryAddBox(bad).Error() == ErrorCode::InvalidArgument);
    PaintBox untextured = box;
    untextured.resource = {};
    CHECK(list.TryAddBox(untextured).Error() == ErrorCode::InvalidArgument);
    PaintBox rounded = box;
    rounded.roundedBox = true;
    CHECK(list.TryAddBox(rounded).Error() == ErrorCode::InvalidArgument);
    PaintBox material = box;
    material.material = SlotHandle{4, 1};
    CHECK(list.TryAddBox(material).Error() == ErrorCode::InvalidArgument);
    CHECK(list.Boxes().Size() == 1);
}

// 같은 페이지라도 거리장 값이 다르거나 비트맵 글리프면 명령을 나누고, 같은 값은 한 명령이다.
TEST(UiCore_DistanceFieldCommandsSplitOnFieldValues) {
    SystemAllocator allocator;
    distance_field_glyph_file::CountingGlyphs resolver;
    const PaintDistanceField field =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Sdf, false);
    PaintDistanceField lowered = field;
    lowered.bias = field.bias - 0.5f;
    PaintGlyph bitmap = distance_field_glyph_file::MakeFieldGlyph(nullptr, {30, 1}, {});
    bitmap.source = {};
    const PaintGlyph glyphs[] = {
        distance_field_glyph_file::MakeFieldGlyph(nullptr, {1, 1}, field),
        distance_field_glyph_file::MakeFieldGlyph(nullptr, {8, 1}, field),
        distance_field_glyph_file::MakeFieldGlyph(nullptr, {15, 1}, lowered), bitmap};
    PaintList list(allocator);
    REQUIRE(list.TryAddGlyphRun(Geometry::Root({100, 20}, {}), glyphs, {1, 1, 1, 1}, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 3);
    CHECK((batch.Commands()[0].distanceField == field));
    CHECK((batch.Commands()[1].distanceField == lowered));
    CHECK(batch.Commands()[2].distanceField.mode == PaintDistanceFieldMode::None);
    // 사각형 하나는 index 여섯이다(앞 명령에 두 글리프).
    constexpr uint32 QuadIndexCount = 6;
    CHECK(batch.Commands()[0].indexCount == 2 * QuadIndexCount);
    CHECK(batch.Commands()[1].indexCount == QuadIndexCount);

    // 셰이더가 쓰지 않는 emSize만 다르면 한 명령이다(UE 3504행은 spread·bias만 비교한다).
    PaintDistanceField larger = field;
    larger.emSize = field.emSize * 2;
    const PaintGlyph sizes[] = {distance_field_glyph_file::MakeFieldGlyph(nullptr, {1, 1}, field),
                                distance_field_glyph_file::MakeFieldGlyph(nullptr, {8, 1}, larger)};
    PaintList mixed(allocator);
    REQUIRE(mixed.TryAddGlyphRun(Geometry::Root({100, 20}, {}), sizes, {1, 1, 1, 1}, 0));
    DrawBatch merged(allocator);
    REQUIRE(merged.Build(mixed));
    REQUIRE(merged.Commands().Size() == 1);
    CHECK(merged.Commands()[0].indexCount == 2 * QuadIndexCount);
}

// CacheRoot는 색만 바뀐 거리장 상자를 정점만 갱신하고, 거리장 값이 바뀌면 그렇게 하지 않는다(명령
// 상수가 바뀌므로 다시 묶어야 한다).
TEST(UiCore_CacheRootRebatchesDistanceFieldChanges) {
    SystemAllocator allocator;
    auto made = SharedPtr<distance_field_glyph_file::FieldBoxProbe>::TryMake(allocator, allocator);
    REQUIRE(made);
    auto probe = made.Value();
    probe->SetGeometry(Geometry::Root({8, 8}, {}));
    CacheRoot cache(allocator);
    REQUIRE(cache.Update(*probe, 0));
    const uint64 recorded = cache.Revision();

    probe->color = {0.5f, 0.5f, 0.5f, 1};
    probe->InvalidatePaint();
    REQUIRE(cache.Update(*probe, 0));
    CHECK(cache.CanUpdateVertices(recorded));
    const uint64 recolored = cache.Revision();

    probe->field.bias = 0.3f;
    probe->InvalidatePaint();
    REQUIRE(cache.Update(*probe, 0));
    CHECK(!cache.CanUpdateVertices(recolored));
    CHECK(cache.List().Boxes()[0].distanceField.bias == 0.3f);
}

// resolver가 있는 거리장 글리프는 그리는 배율로 resolve해 받은 거리장을 반올림 없이 놓는다(UE
// FontScale별 spread). 배율 1·회전은 셰이핑 때 거리장 그대로다. 그릴 수 없는 값은 계약 위반이다.
TEST(UiCore_DistanceFieldGlyphRunResolvesAtTheDrawScale) {
    SystemAllocator allocator;
    distance_field_glyph_file::CountingGlyphs resolver;
    resolver.field = distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    resolver.field.emSize = 32;
    const PaintDistanceField shaped =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const PaintGlyph glyph =
        distance_field_glyph_file::MakeFieldGlyph(&resolver, {0.3f, 0.2f}, shaped);

    PaintList scaled(allocator);
    REQUIRE(scaled.TryAddGlyphRun(Geometry::Root({100, 20}, {2, 0, 0, 2, 10.25f, 4.5f}),
                                  {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(scaled.Boxes().Size() == 1);
    CHECK(resolver.calls == 1);
    CHECK(resolver.lastScale == 2);
    CHECK(resolver.lastOutline.size == 0);
    const PaintBox& box = scaled.Boxes()[0];
    // 펜 (0.3 − 1, 0.2 + 8) + offset ÷ 2 = (−0.075, 3.45) → 창 10.25 − 0.15, 4.5 + 6.9.
    CHECK(distance_field_glyph_file::Near(box.geometry.render.tx, 10.1f));
    CHECK(distance_field_glyph_file::Near(box.geometry.render.ty, 11.4f));
    CHECK(distance_field_glyph_file::Near(box.geometry.size.x, 6.5f));
    CHECK(distance_field_glyph_file::Near(box.geometry.size.y, 10.25f));
    CHECK((box.resource == SlotHandle{9, 1}));
    CHECK((box.distanceField == resolver.field));

    // 배율 1과 회전은 셰이핑 때 거리장 그대로다(resolver를 부르지 않는다).
    PaintList identity(allocator);
    REQUIRE(identity.TryAddGlyphRun(Geometry::Root({100, 20}, {}), {&glyph, 1}, {1, 1, 1, 1}, 0));
    PaintList rotated(allocator);
    REQUIRE(rotated.TryAddGlyphRun(Geometry::Root({100, 20}, {0, 1, -1, 0, 5, 5}), {&glyph, 1},
                                   {1, 1, 1, 1}, 0));
    CHECK(resolver.calls == 1);
    CHECK((identity.Boxes()[0].distanceField == shaped));
    CHECK((rotated.Boxes()[0].distanceField == shaped));

    // 만들 수 없는 거리장이라 비트맵을 받으면 비트맵처럼 화소에 맞춘다.
    resolver.field = {};
    PaintList bitmap(allocator);
    REQUIRE(bitmap.TryAddGlyphRun(Geometry::Root({100, 20}, {2, 0, 0, 2, 10.25f, 4.5f}),
                                  {&glyph, 1}, {1, 1, 1, 1}, 0));
    CHECK(bitmap.Boxes()[0].distanceField.mode == PaintDistanceFieldMode::None);
    const float snapped = bitmap.Boxes()[0].geometry.render.tx;
    CHECK(snapped == math::Round(snapped));

    // resolver가 그릴 수 없는 거리장을 주면 InvalidArgument다.
    resolver.field = distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    resolver.field.bias = 0;
    PaintList broken(allocator);
    CHECK(broken
              .TryAddGlyphRun(Geometry::Root({100, 20}, {2, 0, 0, 2, 0, 0}), {&glyph, 1},
                              {1, 1, 1, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);
}

// 외곽선은 resolver가 그 배율·외곽선으로 만든 거리장(바깥 spread에 외곽선이 든다)을 받아, 같은
// 배율로 반올림한 외곽선 em만큼 bias를 낮춘다(UE RoundToFloat(OutlineSize × FontScale) ÷
// TargetPpem).
TEST(UiCore_DistanceFieldOutlineResolvesWithTheOutline) {
    SystemAllocator allocator;
    distance_field_glyph_file::CountingGlyphs resolver;
    resolver.field = distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(
        &resolver, {3, 4},
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true));
    const PaintGlyphOutline outline{1.5f, false, false};

    PaintList scaled(allocator);
    REQUIRE(scaled.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {1.5f, 0, 0, 1.5f, 0, 0}),
                                         {&glyph, 1}, outline, {0, 0, 0, 1}, 0));
    REQUIRE(scaled.Boxes().Size() == 1);
    CHECK(resolver.lastScale == 1.5f);
    CHECK((resolver.lastOutline == outline));
    const PaintBox& ring = scaled.Boxes()[0];
    // 외곽선 1.5 × 1.5 = 2.25 → 2 화소, em 16 × 1.5 = 24 → 2 ÷ 24 em.
    CHECK(distance_field_glyph_file::Near(ring.distanceField.bias, 0.6f - (2.0f / 24.0f) / 0.25f));
    CHECK(ring.distanceField.mode == PaintDistanceFieldMode::Sdf);
    // 펜 (2, 12) + offset ÷ 1.5다(반올림하지 않는다).
    CHECK(distance_field_glyph_file::Near(ring.geometry.render.tx, 1.5f * (2 + 1.25f / 1.5f)));
    CHECK(distance_field_glyph_file::Near(ring.geometry.size.x, 13 / 1.5f));

    // 배율 1이면 배율 1로 resolve한다(셰이핑 때 거리장에는 외곽선이 없다).
    PaintList identity(allocator);
    REQUIRE(identity.TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {}), {&glyph, 1}, outline,
                                           {0, 0, 0, 1}, 0));
    CHECK(resolver.lastScale == 1);
    CHECK(distance_field_glyph_file::Near(identity.Boxes()[0].distanceField.bias,
                                          0.6f - (2.0f / 16.0f) / 0.25f));

    // 받은 거리장의 바깥 spread가 외곽선보다 좁으면 계약 위반이다.
    PaintList thick(allocator);
    CHECK(thick
              .TryAddGlyphOutlineRun(Geometry::Root({100, 20}, {}), {&glyph, 1}, {3, false, false},
                                     {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);
}

// 기울인 거리장 글리프는 기울이지 않은 거리장 상자를 펜 위치 기준선을 축으로 shear한다(UE
// ElementBatcher 3793–3801행 — x += skew × 기준선 위 높이, 49.2절 UO1b3). 외곽선 상자도 같다.
// resolver가 skew로 래스터한 비트맵을 주면 다시 기울이지 않는다.
TEST(UiCore_DistanceFieldGlyphSkewShearsAroundTheBaseline) {
    constexpr float Skew = 0.25f;
    SystemAllocator allocator;
    const PaintDistanceField msdf =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(nullptr, {3, 4}, msdf);
    glyph.source.skew = Skew;
    const Geometry label = Geometry::Root({100, 20}, {});

    // 펜 (3 − 1, 4 + 8) = (2, 12)이라 위 끝(y 4)은 기준선 위 8 → x 3 + 2 = 5, 아래 끝(y 14.25)은
    // 기준선 아래 2.25 → x 3 − 0.5625다.
    PaintList fill(allocator);
    REQUIRE(fill.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(fill.Boxes().Size() == 1);
    const AffineTransform2D& sheared = fill.Boxes()[0].geometry.render;
    const Vec2 top = sheared.Apply({0, 0});
    const Vec2 bottom = sheared.Apply({0, glyph.size.y});
    CHECK(distance_field_glyph_file::Near(top.x, 5));
    CHECK(distance_field_glyph_file::Near(top.y, 4));
    CHECK(distance_field_glyph_file::Near(bottom.x, 3 - 0.5625f));
    CHECK(distance_field_glyph_file::Near(bottom.y, 14.25f));
    // 기준선 위 점은 옮기지 않는다.
    CHECK(distance_field_glyph_file::Near(sheared.Apply({0, 8}).x, 3));

    PaintList outline(allocator);
    REQUIRE(outline.TryAddGlyphOutlineRun(label, {&glyph, 1}, {1, false, false}, {0, 0, 0, 1}, 0));
    REQUIRE(outline.Boxes().Size() == 1);
    CHECK((outline.Boxes()[0].geometry.render == sheared));

    // resolver가 배율 2의 거리장을 주면 받은 상자를 같은 기준선으로 shear한다: 위치 (2, 12) +
    // (1.25, −9.5) ÷ 2 = (2.625, 7.25), 기준선 위 4.75 → 로컬 x 2.625 + 1.1875다.
    distance_field_glyph_file::CountingGlyphs resolver;
    resolver.field = msdf;
    glyph.source.resolver = &resolver;
    const Geometry doubled = Geometry::Root({100, 20}, {2, 0, 0, 2, 0, 0});
    PaintList scaled(allocator);
    REQUIRE(scaled.TryAddGlyphRun(doubled, {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(scaled.Boxes().Size() == 1);
    const Vec2 scaledTop = scaled.Boxes()[0].geometry.render.Apply({0, 0});
    CHECK(distance_field_glyph_file::Near(scaledTop.x, 2 * (2.625f + 1.1875f)));
    CHECK(distance_field_glyph_file::Near(scaledTop.y, 2 * 7.25f));
    CHECK(distance_field_glyph_file::Near(scaled.Boxes()[0].geometry.render.m01, -2 * Skew));

    PaintList scaledOutline(allocator);
    REQUIRE(scaledOutline.TryAddGlyphOutlineRun(doubled, {&glyph, 1}, {1, false, false},
                                                {0, 0, 0, 1}, 0));
    REQUIRE(scaledOutline.Boxes().Size() == 1);
    CHECK(distance_field_glyph_file::Near(scaledOutline.Boxes()[0].geometry.render.m01, -2 * Skew));

    // 거리장을 만들 수 없어 skew로 래스터한 비트맵이 오면 shear하지 않는다.
    resolver.field = {};
    PaintList bitmap(allocator);
    REQUIRE(bitmap.TryAddGlyphRun(doubled, {&glyph, 1}, {1, 1, 1, 1}, 0));
    REQUIRE(bitmap.Boxes().Size() == 1);
    CHECK(bitmap.Boxes()[0].geometry.render.m01 == 0);

    // 유한하지 않은 skew는 두 run 모두 거절한다.
    glyph.source.skew = platform::PlatformMath::QuietNaN<float>();
    PaintList rejected(allocator);
    CHECK(rejected.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rejected.TryAddGlyphOutlineRun(label, {&glyph, 1}, {1, false, false}, {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.Boxes().IsEmpty());
}

// run 중간 글리프에서 resolver가 그릴 수 없는 거리장을 주면 앞 글리프도 되돌려 run 전체가 기록되지
// 않는다(49.2절 UO1b2 리뷰 반영). 채움·외곽선 run 모두 같다.
TEST(UiCore_DistanceFieldRunFailureRecordsNothing) {
    SystemAllocator allocator;
    distance_field_glyph_file::CountingGlyphs good;
    good.field = distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    distance_field_glyph_file::CountingGlyphs broken;
    broken.field = good.field;
    broken.field.bias = 0;
    const PaintDistanceField shaped =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const PaintGlyph glyphs[] = {
        distance_field_glyph_file::MakeFieldGlyph(&good, {3, 4}, shaped),
        distance_field_glyph_file::MakeFieldGlyph(&broken, {12, 4}, shaped)};
    const Geometry doubled = Geometry::Root({100, 20}, {2, 0, 0, 2, 0, 0});

    PaintList fill(allocator);
    CHECK(fill.TryAddGlyphRun(doubled, glyphs, {1, 1, 1, 1}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(good.calls == 1);
    CHECK(fill.Boxes().IsEmpty());

    PaintList outline(allocator);
    CHECK(outline.TryAddGlyphOutlineRun(doubled, glyphs, {1, false, false}, {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(good.calls == 2);
    CHECK(outline.Boxes().IsEmpty());
}

} // namespace rocks::ui
