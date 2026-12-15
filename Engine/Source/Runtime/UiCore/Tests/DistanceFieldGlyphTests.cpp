#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

// 거리장 글리프 기록 시험이다(Docs/Design/UiToolkit 49.2절 UO1a). 거리장 글리프는 화소에 맞추지
// 않고 다시 래스터하지 않으며(UE ElementBatcher 3793–3806행), 외곽선은 같은 거리장에 낮춘 bias로
// 그리고(3441–3461행), MTSDF 외곽선은 모서리가 mitered가 아니면 Sdf 모드다(3530–3532행). 거리장
// 값이 다른 명령은 묶지 않는다(3504행).

namespace rocks::ui {

namespace distance_field_glyph_file {

constexpr float PixelSpread = 8;
constexpr float EmSpread = 0.25f;
// em 바깥 spread 0.15 ÷ emSpread다.
constexpr float FillBias = 0.6f;
constexpr float EmSize = 16;
constexpr float ValueTolerance = 1e-5f;

// 부르면 세기만 하는 resolver다(거리장 글리프는 부르지 않아야 한다).
class CountingGlyphs final : public GlyphResolver {
public:
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource&, float,
                                  const PaintGlyphOutline&) noexcept override {
        ++calls;
        ResolvedGlyph resolved;
        resolved.resource = SlotHandle{9, 1};
        resolved.size = {4, 4};
        return Result<ResolvedGlyph>::Success(resolved);
    }

    int32 calls = 0;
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

PaintGlyph MakeFieldGlyph(CountingGlyphs& resolver, Vec2 position,
                          const PaintDistanceField& field) noexcept {
    PaintGlyph glyph{position, {6.5f, 10.25f}, SlotHandle{3, 1}, {{0.125f, 0}, {0.5f, 0.5f}}};
    glyph.source = {.resolver = &resolver, .glyphIndex = 7, .size = 12, .penOffset = {-1, 8}};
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

// 축 정렬 배율 2(비트맵이면 다시 래스터하고 화소에 맞춘다)에서도 거리장 글리프는 그 사각형을 그대로
// 그리고 거리장 값을 상자에 싣는다.
TEST(UiCore_DistanceFieldGlyphRunNeitherSnapsNorRerasters) {
    SystemAllocator allocator;
    PaintList list(allocator);
    distance_field_glyph_file::CountingGlyphs resolver;
    const PaintDistanceField field =
        distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Msdf, true);
    const PaintGlyph glyph =
        distance_field_glyph_file::MakeFieldGlyph(resolver, {0.3f, 0.2f}, field);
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
    const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(resolver, {3, 4}, msdf);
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
        resolver, {3, 4}, distance_field_glyph_file::MakeField(PaintDistanceFieldMode::Sdf, false));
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
        const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(resolver, {1, 1}, field);
        PaintList list(allocator);
        CHECK(list.TryAddGlyphRun(label, {&glyph, 1}, {1, 1, 1, 1}, 0).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(list.TryAddGlyphOutlineRun(label, {&glyph, 1}, {1, false, false}, {0, 0, 0, 1}, 0)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(list.Boxes().IsEmpty());
    }

    // 거리장 외곽선 글리프는 텍스처가 있어야 한다.
    PaintGlyph missing = distance_field_glyph_file::MakeFieldGlyph(resolver, {1, 1}, good);
    missing.resource = {};
    PaintList list(allocator);
    CHECK(list.TryAddGlyphOutlineRun(label, {&missing, 1}, {1, false, false}, {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);

    // 바깥 spread(0.15 em = 2.4 단위)보다 두꺼운 외곽선은 bias가 0 이하라 그릴 수 없다.
    const PaintGlyph glyph = distance_field_glyph_file::MakeFieldGlyph(resolver, {1, 1}, good);
    CHECK(list.TryAddGlyphOutlineRun(label, {&glyph, 1}, {3, false, false}, {0, 0, 0, 1}, 0)
              .Error() == ErrorCode::InvalidArgument);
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
    PaintGlyph bitmap = distance_field_glyph_file::MakeFieldGlyph(resolver, {30, 1}, {});
    bitmap.source = {};
    const PaintGlyph glyphs[] = {
        distance_field_glyph_file::MakeFieldGlyph(resolver, {1, 1}, field),
        distance_field_glyph_file::MakeFieldGlyph(resolver, {8, 1}, field),
        distance_field_glyph_file::MakeFieldGlyph(resolver, {15, 1}, lowered), bitmap};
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
    const PaintGlyph sizes[] = {
        distance_field_glyph_file::MakeFieldGlyph(resolver, {1, 1}, field),
        distance_field_glyph_file::MakeFieldGlyph(resolver, {8, 1}, larger)};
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

} // namespace rocks::ui
