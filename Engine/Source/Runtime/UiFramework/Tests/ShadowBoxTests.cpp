#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/Frame.h>

// ShadowBox 시험이다(Docs/Design/UiToolkit 45.3절 6항). 크기는 자식과 같고, 그림자를 자식보다
// 먼저 그리며, Content는 자식 알파 마스크를 흐려 그린다(45.6절).

namespace rocks::ui {

namespace {

constexpr Vec2 ShadowCardSize{60, 30};

} // namespace

TEST(UiFramework_ShadowBoxPaintsShadowBehindItsContent) {
    SystemAllocator allocator;
    ElementBuildScope scope(allocator);
    auto root =
        Build<ShadowBox>({.content = Make<Frame>({.brush = Brush::RoundedBox({1, 1, 1, 1}, 6),
                                                  .desiredSize = ShadowCardSize}),
                          .shadow = ShadowElevationMedium,
                          .cornerRadius = {6, 6, 6, 6}});
    REQUIRE(root);
    ShadowBox& box = *root.Value();
    REQUIRE(box.Prepass(1));
    // 그림자는 배치에 영향이 없다(CSS와 같다).
    CHECK((box.GetDesiredSize() == ShadowCardSize));
    REQUIRE(box.Arrange(Geometry::Root(ShadowCardSize, {})));
    PaintList list(allocator);
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    const PaintBox& shadow = list.Boxes()[0];
    CHECK(shadow.shadowSigma == ShadowElevationMedium.blur / BoxShadowBlurPerSigma);
    CHECK((shadow.shadowOffset == ShadowElevationMedium.offset));
    CHECK((shadow.shadowSourceRadius == Vec4{6, 6, 6, 6}));
    CHECK((shadow.color == ShadowElevationMedium.color.value));
    // 그림자 사각형은 자기 경계 밖으로 나간다.
    CHECK(shadow.geometry.size.x > ShadowCardSize.x && shadow.geometry.size.y > ShadowCardSize.y);
    CHECK(list.Boxes()[1].shadowSigma == 0);

    // 투명 그림자는 그리지 않는다.
    REQUIRE(box.SetShadow({}));
    list.Clear();
    REQUIRE(box.Paint(list, 0));
    CHECK(list.Boxes().Size() == 1);
}

// 그림자 값만 바꿔도 다시 그리고 그리기 캐시가 새 상수로 명령을 낸다(정점만 갱신하는 길로 옛
// 상수가 남지 않는다). 같은 값을 다시 넣으면 다시 그리지 않는다.
TEST(UiFramework_ShadowBoxRepaintsOnlyWhenItsValuesChange) {
    SystemAllocator allocator;
    auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto box = SharedPtr<ShadowBox>::TryMake(allocator, allocator);
    REQUIRE(content && box);
    REQUIRE(content.Value()->Construct(
        {.brush = Brush::RoundedBox({1, 1, 1, 1}, 6), .desiredSize = ShadowCardSize}));
    REQUIRE(box.Value()->Construct(
        {.content = content.Value(), .shadow = ShadowElevationLow, .cornerRadius = {6, 6, 6, 6}}));
    Application application(allocator);
    application.SetRoot(box.Value());
    const Geometry viewport = Geometry::Root(ShadowCardSize, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK((batch.Commands()[0].shadowOffset == ShadowElevationLow.offset));

    // 같은 값은 그리기를 무효로 하지 않는다.
    REQUIRE(box.Value()->SetShadow(ShadowElevationLow));
    REQUIRE(box.Value()->SetCornerRadius({6, 6, 6, 6}));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(frame.Value()->LastUpdate().paintCalls == 0);

    // offset만 다른 그림자(정점 수·자원 같음)는 명령 상수까지 새 값이다.
    BoxShadow moved = ShadowElevationLow;
    moved.offset = {3, 5};
    REQUIRE(box.Value()->SetShadow(moved));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(frame.Value()->LastUpdate().paintCalls > 0);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK((batch.Commands()[0].shadowOffset == Vec2{3, 5}));

    // 반경만 바꿔도 다시 그리고 원래 반경 상수가 새 값이다.
    REQUIRE(box.Value()->SetCornerRadius({2, 2, 2, 2}));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(frame.Value()->LastUpdate().paintCalls > 0);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK((batch.Commands()[0].shadowSourceRadius == Vec4{2, 2, 2, 2}));
}

// 값 검증이다. Content에는 spread가 없다(45.6절 1항 — 조용히 무시하지 않는다).
TEST(UiFramework_ShadowBoxRejectsBadValuesAndContentSpread) {
    SystemAllocator allocator;
    ShadowBox box(allocator);
    CHECK(box.SetShadow({.blur = -1}).Error() == ErrorCode::InvalidArgument);
    CHECK(box.SetCornerRadius({-1, 0, 0, 0}).Error() == ErrorCode::InvalidArgument);
    BoxShadow spread = ShadowElevationLow;
    spread.spread = 2;
    REQUIRE(box.SetShadow(spread));
    CHECK(box.SetShape(ShadowShape::Content).Error() == ErrorCode::InvalidArgument);
    CHECK(box.GetShape() == ShadowShape::Box);
    REQUIRE(box.SetShadow(ShadowElevationLow));
    REQUIRE(box.SetShape(ShadowShape::Content));
    CHECK(box.SetShadow(spread).Error() == ErrorCode::InvalidArgument);
    CHECK(box.GetShadow() == ShadowElevationLow);

    ElementBuildScope scope(allocator);
    auto content = Build<ShadowBox>({.shadow = spread, .shape = ShadowShape::Content});
    CHECK(!content && content.Error() == ErrorCode::InvalidArgument);
}

namespace {

constexpr Vec2 MaskContentSize{40, 20};
// blur 8 = σ 4, pad = ceil(3σ) = 12다.
constexpr float MaskPad = 12;
const BoxShadow MaskShadow{
    .offset = {2, 3}, .blur = 8, .color = ColorRef::Specified({0, 0, 0, 0.5f})};

struct MaskBench {
    MaskBench() noexcept : renderer(allocator), recorder(allocator, renderer), buffer(allocator) {
    }

    bool Build() noexcept {
        auto made = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto shadow = SharedPtr<ShadowBox>::TryMake(allocator, allocator);
        if (!made || !shadow) {
            return false;
        }

        content = made.Value();
        box = shadow.Value();
        return content->Construct(
                   {.brush = Brush::RoundedBox({1, 1, 1, 1}, 6), .desiredSize = MaskContentSize}) &&
               box->Construct(
                   {.content = content, .shadow = MaskShadow, .shape = ShadowShape::Content}) &&
               box->Prepass(1);
    }

    bool Arrange(const AffineTransform2D& transform) noexcept {
        return static_cast<bool>(box->Arrange(Geometry::Root(MaskContentSize, transform)));
    }

    Result<bool> Record(uint64 frame) noexcept {
        buffer.Clear();
        SharedPtr<Element> tree = box;
        return recorder.Record(tree, frame, 200, 200, buffer);
    }

    SystemAllocator allocator;
    NullUiRenderer renderer;
    SurfaceRecorder recorder;
    UiDrawBuffer buffer;
    SharedPtr<Frame> content;
    SharedPtr<ShadowBox> box;
};

} // namespace

// Content(45.6절): 자식 알파를 (−pad, −pad)부터 넓힌 마스크에 기록하고 흐린 결과를 자식 뒤에
// 그림자 색으로 그린다. 이동만 한 프레임은 다시 캡처하지 않고, 자식 기록이 바뀌면 다시 캡처한다.
// 배치 배율 2에서는 마스크와 σ가 두 배다.
TEST(UiFramework_ShadowBoxContentBlursAMaskOfItsChild) {
    MaskBench bench;
    REQUIRE(bench.Build());
    ShadowBox& box = *bench.box;
    REQUIRE(bench.Arrange({1, 0, 0, 1, 10, 5}));
    CHECK(box.ReplacesContent() == false);
    CHECK(box.SurfaceSampling() == UiTextureSampling::AlphaMask);
    // 표면이 오기 전에는 그림자 없이 자식만 그린다.
    PaintList list(bench.allocator);
    REQUIRE(box.Paint(list, 0));
    CHECK(list.Boxes().Size() == 1);

    // 마스크 기록은 표면 좌표다(요소 원점 = (pad, pad)).
    PaintList recorded(bench.allocator);
    REQUIRE(box.RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 1);
    const AffineTransform2D& local = recorded.Boxes()[0].geometry.render;
    CHECK(local.m00 == 1 && local.m11 == 1);
    CHECK(local.tx == MaskPad && local.ty == MaskPad);
    CHECK(!box.NeedsCapture(1));

    auto first = bench.Record(1);
    REQUIRE(first);
    CHECK(first.Value());
    REQUIRE(bench.buffer.Passes().Size() == 2);
    const UiSurfacePass& retained = bench.buffer.Passes()[0];
    const UiSurfacePass& blur = bench.buffer.Passes()[1];
    CHECK(retained.kind == UiSurfacePassKind::Retained);
    CHECK(retained.width == 64 && retained.height == 44);
    CHECK(blur.kind == UiSurfacePassKind::Blur);
    CHECK(blur.source == retained.target && blur.sigma == 4);
    CHECK(box.ManagedSurface() == blur.target);
    CHECK(bench.renderer.DescribeTexture(blur.target).Value().sampling ==
          UiTextureSampling::AlphaMask);

    list.Clear();
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    const PaintBox& shadow = list.Boxes()[0];
    CHECK(shadow.resource == blur.target);
    CHECK((shadow.color == MaskShadow.color.value));
    CHECK((shadow.geometry.size == Vec2{64, 44}));
    CHECK(shadow.geometry.render.tx == 10 - MaskPad + 2);
    CHECK(shadow.geometry.render.ty == 5 - MaskPad + 3);
    CHECK(list.Boxes()[1].resource != blur.target);

    // 이동만 하면 다시 캡처하지 않는다. 축 정렬이면 그림자 원점이 창 화소에 맞는다.
    REQUIRE(bench.Arrange({1, 0, 0, 1, 30.5f, 7.25f}));
    auto moved = bench.Record(2);
    REQUIRE(moved);
    CHECK(!moved.Value());
    CHECK(bench.buffer.Passes().Size() == 0);
    list.Clear();
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    const AffineTransform2D& snapped = list.Boxes()[0].geometry.render;
    CHECK(snapped.tx == math::Round(snapped.tx) && snapped.ty == math::Round(snapped.ty));

    // 자식 기록이 바뀌면 같은 두 타깃에 다시 캡처한다.
    REQUIRE(bench.content->SetBrush(Brush::RoundedBox({1, 1, 1, 1}, 2)));
    REQUIRE(box.Prepass(1));
    REQUIRE(bench.Arrange({1, 0, 0, 1, 30.5f, 7.25f}));
    REQUIRE(bench.Record(3));
    REQUIRE(bench.buffer.Passes().Size() == 2);
    CHECK(bench.buffer.Passes()[1].target == box.ManagedSurface());

    // 배치 배율 2(고 DPI)는 마스크·σ가 두 배다.
    REQUIRE(bench.Arrange({2, 0, 0, 2, 0, 0}));
    REQUIRE(bench.Record(4));
    REQUIRE(bench.buffer.Passes().Size() == 2);
    CHECK(bench.buffer.Passes()[0].width == 128 && bench.buffer.Passes()[0].height == 88);
    CHECK(bench.buffer.Passes()[1].sigma == 8);
    CHECK(bench.recorder.RenderTargetCount() == 2);
}

// 다시 캡처 판정(45.6절 4항): 소수 위치·배율 1.25에서 옮겨도(역변환 실수 오차) 다시 캡처하지
// 않고, 같은 프레임에 여러 번 물어도 같으며, 그림자 색·offset은 창 그리기 값이라 다시 캡처하지
// 않는다. 물려받은 비활성이 바뀌면 다시 캡처한다(마스크 알파가 창 자식과 같게). 마스크 UV는 찬
// 부분만 쓴다.
TEST(UiFramework_ShadowBoxContentRecapturesOnlyWhenTheMaskChanges) {
    MaskBench bench;
    REQUIRE(bench.Build());
    ShadowBox& box = *bench.box;
    REQUIRE(bench.Arrange({1.25f, 0, 0, 1.25f, 100.3f, 50.7f}));
    REQUIRE(bench.Record(1));
    REQUIRE(bench.buffer.Passes().Size() == 2);
    PaintList list(bench.allocator);
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    // (40 + 24) × 1.25 = 80, (20 + 24) × 1.25 = 55 화소라 UV는 끝까지 찬다.
    CHECK((list.Boxes()[0].uvEnd == Vec2{1, 1}));

    REQUIRE(bench.Arrange({1.25f, 0, 0, 1.25f, 200.3f, 75.1f}));
    auto moved = bench.Record(2);
    REQUIRE(moved);
    CHECK(!moved.Value());
    CHECK(bench.buffer.Passes().Size() == 0);
    CHECK(!box.NeedsCapture(2));
    CHECK(!box.NeedsCapture(2));

    BoxShadow recolored = MaskShadow;
    recolored.offset = {5, 1};
    recolored.color = ColorRef::Specified({0.2f, 0, 0, 0.8f});
    REQUIRE(box.SetShadow(recolored));
    REQUIRE(bench.Record(3));
    CHECK(bench.buffer.Passes().Size() == 0);
    list.Clear();
    REQUIRE(box.Paint(list, 0));
    CHECK((list.Boxes()[0].color == recolored.color.value));

    // 비활성은 OnPaint가 본 값을 다음 캡처가 쓴다. 마스크가 비활성으로 기록되므로 그림자 상자에는
    // 비활성 효과를 다시 곱하지 않는다(자식은 창에서 한 번 옅다 — 45.7절 SH-F1 4항).
    box.SetEnabled(false);
    list.Clear();
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    CHECK(list.Boxes()[0].color.a == recolored.color.value.a);
    CHECK(math::Abs(list.Boxes()[1].color.a - DisabledEffectOpacity) < 1e-6f);
    REQUIRE(bench.Record(4));
    CHECK(bench.buffer.Passes().Size() == 2);

    // 배율 1에서 0.3 폭이 남는 크기는 UV를 찬 부분까지만 쓴다.
    REQUIRE(box.Arrange(Geometry::Root({40.3f, 20}, {})));
    list.Clear();
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() >= 1);
    CHECK(math::Abs(list.Boxes()[0].uvEnd.x - 64.3f / 65.0f) < 1e-5f);
    CHECK(list.Boxes()[0].uvEnd.y == 1);
}

namespace {

// 글리프 하나를 그리는 글자 자식이다(소수 위치 글리프 — 화소 맞춤 대상).
class MaskGlyphProbe final : public Element {
    ROCKS_UI_ELEMENT(MaskGlyphProbe, Element)

public:
    explicit MaskGlyphProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        const PaintGlyph glyph{{0.25f, 0.5f}, {6, 10}, SlotHandle{3, 1}, {{0, 0}, {1, 1}}};
        return list.TryAddGlyphRun(GetGeometry(), {&glyph, 1}, {1, 1, 1, 1}, layer);
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return MaskContentSize;
    }
};

} // namespace

// 글자 자식은 마스크 표면 화소에 맞춰 기록한다(45.7절 SH-F2 3항). 요소가 소수 위치로 옮겨도
// 마스크 기록이 같아 다시 캡처하지 않는다(창 화소에 맞추던 SH-F1까지는 맞춘 자리가 달라져 다시
// 캡처했다).
TEST(UiFramework_ShadowBoxContentKeepsGlyphMasksWhenMovedByFractions) {
    MaskBench bench;
    auto glyphs = SharedPtr<MaskGlyphProbe>::TryMake(bench.allocator, bench.allocator);
    auto made = SharedPtr<ShadowBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(glyphs && made);
    bench.box = made.Value();
    REQUIRE(bench.box->Construct(
        {.content = glyphs.Value(), .shadow = MaskShadow, .shape = ShadowShape::Content}));
    REQUIRE(bench.box->Prepass(1));
    REQUIRE(bench.Arrange({1, 0, 0, 1, 10, 5}));
    REQUIRE(bench.Record(1));
    REQUIRE(bench.buffer.Passes().Size() == 2);
    PaintList recorded(bench.allocator);
    REQUIRE(bench.box->RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 1);
    const AffineTransform2D& glyph = recorded.Boxes()[0].geometry.render;
    CHECK(glyph.tx == MaskPad && glyph.ty == MaskPad + 1);

    REQUIRE(bench.Arrange({1, 0, 0, 1, 10.4f, 5.3f}));
    auto moved = bench.Record(2);
    REQUIRE(moved);
    CHECK(!moved.Value());
    CHECK(bench.buffer.Passes().Size() == 0);
}

// 회전한 Content 그림자 안의 자르는 자식은 마스크 표면 공간에서 축 정렬이라 기록된다(45.7절
// SH-F2 3항 — SH-F1까지는 그림자를 생략했다). 창 쪽 자식 그리기는 회전 clip이라 stencil zone
// 하나로 기록된다(SH-F4).
TEST(UiFramework_ShadowBoxContentRecordsClippingChildrenWhenRotated) {
    MaskBench bench;
    REQUIRE(bench.Build());
    bench.content->SetClipToBounds(true);
    constexpr float Cosine = 0.8660254f;
    constexpr float Sine = 0.5f;
    constexpr float ClipTolerance = 1e-3f;
    REQUIRE(bench.Arrange({Cosine, Sine, -Sine, Cosine, 60, 10}));
    PaintList recorded(bench.allocator);
    REQUIRE(bench.box->RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 1);
    const PaintBox& mask = recorded.Boxes()[0];
    CHECK(mask.geometry.render.m01 == 0 && mask.geometry.render.m10 == 0);
    CHECK(mask.hasClip && !mask.emptyClip);
    CHECK(math::Abs(mask.clip.min.x - MaskPad) < ClipTolerance);
    CHECK(math::Abs(mask.clip.min.y - MaskPad) < ClipTolerance);
    CHECK(math::Abs(mask.clip.max.x - (MaskPad + MaskContentSize.x)) < ClipTolerance);
    CHECK(math::Abs(mask.clip.max.y - (MaskPad + MaskContentSize.y)) < ClipTolerance);

    PaintList window(bench.allocator);
    REQUIRE(bench.box->Paint(window, 0));
    usize zoned = 0;
    for (const PaintBox& box : window.Boxes()) {
        if (box.clipZoneCount == 1) {
            ++zoned;
        }
    }

    CHECK(zoned == 1);
    CHECK(window.ClipZones().Size() == 1);
}

// 보관 표면 안의 Content 그림자는 그림자 원점을 그 표면 화소에 맞춘다(45.7절 SH-F2 리뷰 — 창
// 화소로 맞추면 소수 위치·배율 2 레이어 표면에서 반 화소 어긋난다). 바깥 레이어 공간은 그림자
// 상자에 한 번만 곱한다.
TEST(UiFramework_ShadowBoxSnapsItsOriginToTheRecordSurface) {
    MaskBench bench;
    REQUIRE(bench.Build());
    auto made = SharedPtr<OffscreenLayer>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made);
    SharedPtr<OffscreenLayer> layer = made.Value();
    REQUIRE(layer->TryAddChild(bench.box));
    REQUIRE(layer->Prepass(1));
    REQUIRE(layer->Arrange(Geometry::Root(MaskContentSize, {2, 0, 0, 2, 100.3f, 50.7f})));
    constexpr SlotHandle ShadowSurface{9, 1};
    bench.box->SetManagedSurface(ShadowSurface);
    PaintList recorded(bench.allocator);
    REQUIRE(layer->RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 2);
    const PaintBox& shadow = recorded.Boxes()[0];
    CHECK(shadow.resource == ShadowSurface);
    const AffineTransform2D& at = shadow.geometry.render;
    CHECK(at.m00 == 2 && at.m11 == 2);
    // 표면 원점은 레이어 로컬 0이다: 그림자 원점은 (offset − pad) × 2 = (−20, −18) 표면 화소다(창
    // 화소로 맞추면 레이어 위치 소수부 0.3·0.7만큼 어긋난다).
    constexpr float PixelTolerance = 1e-3f;
    CHECK(math::Abs(at.tx - (MaskShadow.offset.x - MaskPad) * 2) < PixelTolerance);
    CHECK(math::Abs(at.ty - (MaskShadow.offset.y - MaskPad) * 2) < PixelTolerance);
}

// 마스크 화소 σ 상한(8)과 blur 0(흐림 pass 없는 단단한 그림자)이다.
TEST(UiFramework_ShadowBoxContentCapsMaskSigmaAndSkipsBlurAtZero) {
    MaskBench bench;
    REQUIRE(bench.Build());
    ShadowBox& box = *bench.box;
    BoxShadow wide = MaskShadow;
    wide.blur = 40;
    REQUIRE(box.SetShadow(wide));
    REQUIRE(bench.Arrange({1, 0, 0, 1, 0, 0}));
    // σ 20 × 배율 1 > 8이라 배율이 0.4가 된다.
    CHECK(box.SurfaceScale() == ShadowMaskSigmaPixels / 20);
    CHECK(box.SurfaceBlurSigma() == ShadowMaskSigmaPixels);
    REQUIRE(bench.Record(1));
    REQUIRE(bench.buffer.Passes().Size() == 2);
    CHECK(bench.buffer.Passes()[1].sigma == ShadowMaskSigmaPixels);

    BoxShadow hard = MaskShadow;
    hard.blur = 0;
    REQUIRE(box.SetShadow(hard));
    CHECK(box.SurfaceBlurSigma() == 0);
    REQUIRE(bench.Record(2));
    REQUIRE(bench.buffer.Passes().Size() == 1);
    CHECK(bench.buffer.Passes()[0].kind == UiSurfacePassKind::Retained);
    CHECK(box.ManagedSurface() == bench.buffer.Passes()[0].target);
    CHECK(bench.recorder.RenderTargetCount() == 1);
}

// 모양 바꾸기(45.6절 8항): Box는 표면 항목이 아니고, Content로 바꾸면 다음 Record가 표면을 만들며,
// Box로 되돌리면 handle을 놓고 타깃을 돌려준다. 자식을 빼면 표면도 필요 없다.
TEST(UiFramework_ShadowBoxShapeChangesAddAndReleaseSurfaces) {
    MaskBench bench;
    REQUIRE(bench.Build());
    ShadowBox& box = *bench.box;
    REQUIRE(box.SetShape(ShadowShape::Box));
    REQUIRE(bench.Arrange({}));
    const usize before = bench.renderer.LiveTextures();
    REQUIRE(bench.Record(1));
    CHECK(bench.buffer.Passes().Size() == 0);
    CHECK(box.GetWidgetSurface() == nullptr);

    REQUIRE(box.SetShape(ShadowShape::Content));
    REQUIRE(bench.Record(2));
    CHECK(bench.buffer.Passes().Size() == 2);
    CHECK(!box.ManagedSurface().IsNull());

    REQUIRE(box.SetShape(ShadowShape::Box));
    CHECK(box.ManagedSurface().IsNull());
    REQUIRE(bench.Record(3));
    CHECK(bench.renderer.LiveTextures() == before);

    REQUIRE(box.SetShape(ShadowShape::Content));
    REQUIRE(bench.Record(4));
    CHECK(!box.ManagedSurface().IsNull());
    REQUIRE(box.RemoveChild(*bench.content));
    CHECK(!box.WantsManagedSurface());
    REQUIRE(bench.Record(5));
    CHECK(box.ManagedSurface().IsNull());
    CHECK(bench.renderer.LiveTextures() == before);
}

} // namespace rocks::ui
