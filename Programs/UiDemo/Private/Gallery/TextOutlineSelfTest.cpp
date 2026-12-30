#include "TextOutlineSelfTest.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogTextOutlineSelfTest{"UiDemo.SelfTest"};

// 획이 굵은 글자 둘을 굵은 24 포인트로 셰이핑한다(외곽선 지원 scalable 글꼴 — Roboto).
constexpr StringView OutlineProbeText = "HO";
constexpr FontStyle OutlineProbeFont{Typeface::Bold, 24};
constexpr float OutlineProbeSize = 2;
constexpr Vec2 OutlineProbeArea{400, 100};
// 확인하는 창 배율이다(1은 셰이핑 글리프, 2는 다시 래스터한 글리프와 견준다).
constexpr float OutlineProbeScales[] = {1, 2};

// scale 창에 그린 기록이 [외곽선 글리프들][채움 글리프들] 순이고, 외곽선 글리프가 채움보다
// 사방으로 두께만큼 큰지 본다(반올림·atlas 여백 여유로 두께 하나 이상을 요구한다).
bool CheckOutlineAtScale(GalleryContext& context, TextLabel& label, float scale) noexcept {
    usize drawn = 0;
    for (const LabelGlyph& glyph : label.ShapedGlyphs()) {
        if (glyph.glyph.size.x > 0 && glyph.glyph.size.y > 0) {
            ++drawn;
        }
    }

    PaintList paint(context.allocator);
    const Geometry root = Geometry::Root(OutlineProbeArea, {scale, 0, 0, scale, 0, 0});
    if (drawn == 0 || !label.Arrange(root) || !label.OnPaint(paint, 0)) {
        Log::Error(LogTextOutlineSelfTest,
                   "Text outline probe could not be painted at scale {Scale} ({Glyphs} glyphs)",
                   scale, drawn);
        return false;
    }

    const auto boxes = paint.Boxes();
    if (boxes.Size() != 2 * drawn) {
        Log::Error(
            LogTextOutlineSelfTest,
            "Text outline probe at scale {Scale} recorded {Boxes} boxes, expected {Expected}",
            scale, boxes.Size(), 2 * drawn);
        return false;
    }

    for (usize i = 0; i < drawn; ++i) {
        const PaintBox& outline = boxes[i];
        const PaintBox& fill = boxes[drawn + i];
        const Vec2 outlineAt = outline.geometry.layout.Apply({});
        const Vec2 fillAt = fill.geometry.layout.Apply({});
        const bool sameRaster = outline.resource == fill.resource &&
                                outline.uvStart == fill.uvStart && outline.uvEnd == fill.uvEnd;
        const bool grown = outline.geometry.size.x >= fill.geometry.size.x + OutlineProbeSize &&
                           outline.geometry.size.y >= fill.geometry.size.y + OutlineProbeSize &&
                           outlineAt.x <= fillAt.x - OutlineProbeSize / 2 &&
                           outlineAt.y <= fillAt.y - OutlineProbeSize / 2;
        if (sameRaster || !grown) {
            Log::Error(LogTextOutlineSelfTest,
                       "Text outline glyph {Index} at scale {Scale} is not an outline raster: "
                       "outline {OutlineW}x{OutlineH} at ({OutlineX}, {OutlineY}), fill "
                       "{FillW}x{FillH} at ({FillX}, {FillY}), same raster {Same}",
                       i, scale, outline.geometry.size.x, outline.geometry.size.y, outlineAt.x,
                       outlineAt.y, fill.geometry.size.x, fill.geometry.size.y, fillAt.x, fillAt.y,
                       sameRaster);
            return false;
        }
    }

    return true;
}

// 리치 텍스트 run마다 다른 외곽선은 아직 없다 — 보이는 외곽선이 든 run·기본 글꼴은 조용히
// 버리지 않고 Unsupported다(45.2절 12항). 레이블 글자는 그대로다.
bool CheckRunOutlinesRejected(GalleryContext& context, TextLabel& label) noexcept {
    FontStyle outlined = OutlineProbeFont;
    outlined.outline.size = OutlineProbeSize;
    const TextShapeRun runs[] = {{.byteEnd = OutlineProbeText.ByteCount(), .font = outlined}};
    auto inRun = context.text.ShapeRuns(label, OutlineProbeText, runs, {});
    const TextShapeRun plainRuns[] = {{.byteEnd = OutlineProbeText.ByteCount()}};
    auto inDefault =
        context.text.ShapeRuns(label, OutlineProbeText, plainRuns, {.defaultFont = outlined});
    const bool rejected = !inRun && inRun.Error() == ErrorCode::Unsupported && !inDefault &&
                          inDefault.Error() == ErrorCode::Unsupported;
    if (!rejected || label.GetText() != OutlineProbeText) {
        Log::Error(LogTextOutlineSelfTest,
                   "Text outline probe: run outlines were not rejected (run {Run}, default "
                   "{Default})",
                   inRun ? "accepted" : ErrorCodeName(inRun.Error()),
                   inDefault ? "accepted" : ErrorCodeName(inDefault.Error()));
        return false;
    }

    return true;
}

} // namespace

bool VerifyTextOutline(GalleryContext& context) noexcept {
    auto label = MakeText(context, OutlineProbeText, OutlineProbeFont);
    if (!label) {
        Log::Error(LogTextOutlineSelfTest, "Text outline probe label could not be shaped: {Error}",
                   ErrorCodeName(label.Error()));
        return false;
    }

    if (auto set = label.Value()->SetOutline({.size = OutlineProbeSize}); !set) {
        Log::Error(LogTextOutlineSelfTest, "Text outline probe could not set its outline: {Error}",
                   ErrorCodeName(set.Error()));
        return false;
    }

    const uint64 failures = PaintList::GlyphOutlineFailures();
    for (const float scale : OutlineProbeScales) {
        if (!CheckOutlineAtScale(context, *label.Value(), scale)) {
            return false;
        }
    }

    if (PaintList::GlyphOutlineFailures() != failures) {
        Log::Error(LogTextOutlineSelfTest, "Text outline probe had {Count} glyph raster failures",
                   PaintList::GlyphOutlineFailures() - failures);
        return false;
    }

    if (!CheckRunOutlinesRejected(context, *label.Value())) {
        return false;
    }

    Log::Info(LogTextOutlineSelfTest, "Text outline probe passed at scales 1 and 2");
    return true;
}

} // namespace rocks::ui::gallery
