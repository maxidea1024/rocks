#include <EditorViewport/EditorViewportGizmoGuideView.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 값 글 상자다(Docs/Design/RocksStrata 42.8절 8 — UE SGizmoElementValue).
constexpr Vec2 GuideBoxMinimum{80.0f, 28.0f};
constexpr float GuideBoxRadius = 4.0f;
constexpr LinearColor GuideBoxColor{0.141f, 0.141f, 0.141f, 0.65f};
constexpr LinearColor GuideTextColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr Vec4 GuideBoxPadding{8.0f, 0.0f, 8.0f, 0.0f};
constexpr double GuideBoxEdgePadding = 8.0;
// 원점 표시(반지름 4.5·검정 1 px)와 그 조각 수다.
constexpr float GuideMarkRadius = 4.5f;
constexpr float GuideMarkThickness = 1.0f;
constexpr LinearColor GuideMarkColor{0.0f, 0.0f, 0.0f, 1.0f};
constexpr uint32 GuideMarkSegments = 24;
// 넓이가 있는 부채꼴의 최소 점 수(가운데 + 호 둘)다.
constexpr uint32 GuideFanMinimumPoints = 3;
// 값 글의 byte 수다(넘으면 할당한다).
constexpr usize GuideTextBytes = 32;

} // namespace

EditorViewportGizmoGuideView::EditorViewportGizmoGuideView(
    Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), text_(allocator) {
    // 포인터는 viewport 요소가 받는다.
    SetVisibility(ui::Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

Result<void> EditorViewportGizmoGuideView::Initialize() noexcept {
    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label =
        ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::Specified(GuideTextColor));
    auto box = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto built =
        box.Value()->Construct({.content = label.Value(),
                                .brush = ui::Brush::RoundedBox(GuideBoxColor, GuideBoxRadius),
                                .padding = GuideBoxPadding,
                                .desiredSize = GuideBoxMinimum,
                                .horizontalAlignment = ui::StackAlignment::Center,
                                .verticalAlignment = ui::StackAlignment::Center});
    if (!built) {
        return built;
    }

    box.Value()->SetVisibility(ui::Visibility::Collapsed);
    if (auto added = TryAddChild(box.Value()); !added) {
        return added;
    }

    label_ = Move(label.Value());
    box_ = Move(box.Value());
    return Result<void>::Success();
}

void EditorViewportGizmoGuideView::SetGuide(const Optional<EditorViewportGizmoGuide>& guide,
                                            float dpiScale) noexcept {
    if (guide == guide_ && dpiScale == dpiScale_) {
        return;
    }

    guide_ = guide;
    dpiScale_ = dpiScale;
    labelFailed_ = false;
    if (box_) {
        if (auto bound = BindLabel(); !bound) {
            DropLabel(bound.Error());
        }

        box_->SetVisibility(IsLabelShown() ? ui::Visibility::HitTestInvisible
                                           : ui::Visibility::Collapsed);
    }

    InvalidateArrangement();
    InvalidatePaint();
}

bool EditorViewportGizmoGuideView::IsLabelShown() const noexcept {
    return !labelFailed_ && guide_ && guide_->label.kind != EditorViewportGizmoGuideValue::None;
}

void EditorViewportGizmoGuideView::DropLabel(ErrorCode error) noexcept {
    Log::Warning(LogEditorViewport,
                 "The gizmo value could not be shown ({Error}); the guide is drawn without it",
                 ErrorCodeName(error));
    // guide_는 받은 그대로 둔다(같은 가이드가 다시 오면 다시 시도하지 않는다).
    text_.Clear();
    labelFailed_ = true;
}

StringView EditorViewportGizmoGuideView::LabelText() const noexcept {
    return IsLabelShown() ? text_.View() : StringView();
}

Result<void> EditorViewportGizmoGuideView::BindLabel() noexcept {
    if (!IsLabelShown()) {
        return Result<void>::Success();
    }

    StringBuilder<GuideTextBytes> text(allocator_);
    if (auto written = AppendEditorViewportGizmoGuideText(guide_->label, text); !written) {
        return written;
    }

    if (text.View() == text_.View()) {
        return Result<void>::Success();
    }

    if (auto bound =
            ui::BindPlainLabel(*label_, shaper_, Text::FromValue(text.View()), ui::NormalFontSize);
        !bound) {
        return bound;
    }

    return text_.TryAssign(text.View());
}

Vec2 EditorViewportGizmoGuideView::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

Result<void> EditorViewportGizmoGuideView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (IsLabelShown() && box_) {
        // 보조 그림이라 값 글의 실패가 창 배치를 막지 않는다.
        if (auto placed = PlaceLabel(geometry); !placed) {
            DropLabel(placed.Error());
            box_->SetVisibility(ui::Visibility::Collapsed);
        }
    }

    return Result<void>::Success();
}

Result<void> EditorViewportGizmoGuideView::PlaceLabel(const ui::Geometry& geometry) noexcept {
    // 글은 포인터 사건 안에서 바뀔 수 있어 여기서 잰다(작은 상자 — 프레임마다 재도 싸다).
    const float scale = MeasuredLayoutScale();
    if (auto measured = box_->Prepass(scale > 0.0f ? scale : 1.0f); !measured) {
        return measured;
    }

    const Vec2 size = box_->GetDesiredSize();
    const Vec2 center = ToLocal(guide_->label.center);
    const Vec2 origin = ToLocal(guide_->label.origin);
    const Vec2d placed = PlaceEditorViewportGizmoGuideLabel(
        Vec2d(center.x, center.y), Vec2d(origin.x, origin.y), Vec2d(size.x, size.y),
        Vec2d(geometry.size.x, geometry.size.y), GuideBoxEdgePadding);
    // 상자와 글이 픽셀에 걸쳐 흐려지지 않게 왼쪽 위를 물리 픽셀에 맞춘다.
    const double dpi = static_cast<double>(dpiScale_);
    const auto left = static_cast<float>(math::Round((placed.x - size.x * 0.5) * dpi) / dpi);
    const auto top = static_cast<float>(math::Round((placed.y - size.y * 0.5) * dpi) / dpi);
    return box_->Arrange(
        geometry.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, left, top}, {}, {}));
}

Vec2 EditorViewportGizmoGuideView::ToLocal(const Vec2d& pixel) const noexcept {
    const double dpi = static_cast<double>(dpiScale_);
    return Vec2(static_cast<float>(pixel.x / dpi), static_cast<float>(pixel.y / dpi));
}

Result<void> EditorViewportGizmoGuideView::OnPaint(ui::PaintList& list,
                                                   int32 layer) const noexcept {
    if (!guide_) {
        return Result<void>::Success();
    }

    if (auto fan = PaintFan(list, layer); !fan) {
        return fan;
    }

    for (uint32 index = 0; index < guide_->lineCount; ++index) {
        const EditorViewportGizmoGuideLine& line = guide_->lines[index];
        const Vec2 points[] = {ToLocal(line.start), ToLocal(line.end)};
        ui::LineStyle style;
        style.color = line.color;
        style.thickness = static_cast<float>(line.thickness) / dpiScale_;
        style.dashLength = static_cast<float>(line.dash) / dpiScale_;
        style.dashOffset = static_cast<float>(line.dashOffset) / dpiScale_;
        if (auto drawn = list.TryAddLines(GetGeometry(), points, style, layer); !drawn) {
            return drawn;
        }
    }

    return PaintOriginMark(list, layer);
}

Result<void> EditorViewportGizmoGuideView::PaintFan(ui::PaintList& list,
                                                    int32 layer) const noexcept {
    const EditorViewportGizmoGuide& guide = *guide_;
    if (guide.fanCount >= GuideFanMinimumPoints) {
        Vec2 vertices[EditorViewportGizmoGuide::FanSegments * 3];
        usize count = 0;
        for (uint32 index = 1; index + 1 < guide.fanCount; ++index) {
            vertices[count++] = ToLocal(guide.fan[0]);
            vertices[count++] = ToLocal(guide.fan[index]);
            vertices[count++] = ToLocal(guide.fan[index + 1]);
        }

        if (auto filled = list.TryAddTriangles(GetGeometry(), Span<const Vec2>(vertices, count),
                                               guide.fanFill, layer);
            !filled) {
            return filled;
        }
    }

    if (guide.fanCount == 0 || guide.fanOutlineThickness <= 0.0) {
        return Result<void>::Success();
    }

    Vec2 outline[EditorViewportGizmoGuide::MaxFanPoints + 1];
    usize count = 0;
    for (uint32 index = 0; index < guide.fanCount; ++index) {
        outline[count++] = ToLocal(guide.fan[index]);
    }

    // 넓이가 있으면 가운데로 돌아와 닫는다.
    if (guide.fanCount >= GuideFanMinimumPoints) {
        outline[count++] = ToLocal(guide.fan[0]);
    }

    ui::LineStyle style;
    style.color = guide.fanOutline;
    style.thickness = static_cast<float>(guide.fanOutlineThickness) / dpiScale_;
    return list.TryAddLines(GetGeometry(), Span<const Vec2>(outline, count), style, layer);
}

Result<void> EditorViewportGizmoGuideView::PaintOriginMark(ui::PaintList& list,
                                                           int32 layer) const noexcept {
    if (!guide_->originMark) {
        return Result<void>::Success();
    }

    const Vec2 center = ToLocal(*guide_->originMark);
    Vec2 points[GuideMarkSegments + 1];
    for (uint32 index = 0; index <= GuideMarkSegments; ++index) {
        const float turned = math::TwoPi<float> * static_cast<float>(index) / GuideMarkSegments;
        points[index] = center + Vec2(math::Cos(turned), math::Sin(turned)) * GuideMarkRadius;
    }

    ui::LineStyle style;
    style.color = GuideMarkColor;
    style.thickness = GuideMarkThickness;
    return list.TryAddLines(GetGeometry(), points, style, layer);
}

} // namespace rocks::editor
