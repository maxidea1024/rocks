#include "LevelViewportLegendView.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace LevelViewportLegendView_cpp {

namespace {

// 색 칸의 한 변, 칸과 글 사이, 줄 사이, 둘레의 여백이다(논리 단위).
constexpr float SwatchSize = 12.0f;
constexpr float SwatchGap = 6.0f;
constexpr float RowGap = 2.0f;
constexpr float Padding = 8.0f;
// 밝은 장면 위에서도 읽히게 까는 바탕이다(gizmo 값 글 상자와 같다).
constexpr LinearColor BackdropColor{0.141f, 0.141f, 0.141f, 0.65f};
constexpr float BackdropRadius = 4.0f;
constexpr LinearColor TextColor{1.0f, 1.0f, 1.0f, 1.0f};

constexpr TextLiteral MissingTexelStatesNote =
    Loc("LevelEditor.Viewport.MissingTexelStates",
        "Lightmap texel states are missing. Build lighting on this computer to see them.");

ui::Geometry PlacedAt(const ui::Geometry& parent, Vec2 position, Vec2 size) noexcept {
    return parent.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, position.x, position.y}, {},
                            {});
}

} // namespace

} // namespace LevelViewportLegendView_cpp

LevelViewportLegendView::LevelViewportLegendView(Allocator& allocator,
                                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
    SetVisibility(ui::Visibility::Collapsed);
}

Result<void> LevelViewportLegendView::Initialize() noexcept {
    using namespace LevelViewportLegendView_cpp;
    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 줄의 글은 SetViewMode가 바꾼다. 그 전에는 접혀 있다.
    for (usize index = 0; index <= LevelViewportLegendMaxRows; ++index) {
        auto label = ui::MakePlainLabel(allocator_, shaper_, Text(MissingTexelStatesNote),
                                        ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetColor(ui::ColorRef::Specified(TextColor));
        label.Value()->SetVisibility(ui::Visibility::Collapsed);
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        SharedPtr<ui::TextLabel>& slot =
            index < LevelViewportLegendMaxRows ? labels_[index] : note_;
        slot = Move(label.Value());
    }

    return Result<void>::Success();
}

Result<void> LevelViewportLegendView::SetViewMode(render::RenderViewMode mode) noexcept {
    if (mode == mode_ || !note_) {
        return Result<void>::Success();
    }

    mode_ = mode;
    rowCount_ = 0;
    LevelViewportLegendRow rows[LevelViewportLegendMaxRows];
    const usize count = MakeLevelViewportLegend(mode, rows);
    Result<void> bound = Result<void>::Success();
    for (usize index = 0; index < count && bound; ++index) {
        colors_[index] = rows[index].color;
        bound = ui::BindPlainLabel(*labels_[index], shaper_, rows[index].label, ui::NormalFontSize);
    }

    rowCount_ = bound ? count : 0;
    UpdateVisibility();
    return bound;
}

void LevelViewportLegendView::SetNoteVisible(bool visible) noexcept {
    if (isNoteWanted_ == visible) {
        return;
    }

    isNoteWanted_ = visible;
    UpdateVisibility();
}

StringView LevelViewportLegendView::RowText(usize index) const noexcept {
    return labels_[index]->GetText();
}

bool LevelViewportLegendView::IsNoteShown() const noexcept {
    return isNoteWanted_ && mode_ == render::RenderViewMode::LightmapTexels && note_;
}

void LevelViewportLegendView::UpdateVisibility() noexcept {
    const auto shown = [](bool isShown) noexcept {
        return isShown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed;
    };
    for (usize index = 0; index < LevelViewportLegendMaxRows; ++index) {
        if (labels_[index]) {
            labels_[index]->SetVisibility(shown(index < rowCount_));
        }
    }

    if (note_) {
        note_->SetVisibility(shown(IsNoteShown()));
    }

    SetVisibility(shown(rowCount_ != 0 || IsNoteShown()));
    InvalidateLayout();
}

float LevelViewportLegendView::RowHeight(usize index) const noexcept {
    return math::Max(labels_[index]->GetDesiredSize().y, LevelViewportLegendView_cpp::SwatchSize);
}

Vec2 LevelViewportLegendView::ComputeDesiredSize(float) const noexcept {
    using namespace LevelViewportLegendView_cpp;
    Vec2 size{0.0f, 0.0f};
    for (usize index = 0; index < rowCount_; ++index) {
        size.x = math::Max(size.x, SwatchSize + SwatchGap + labels_[index]->GetDesiredSize().x);
        size.y += RowHeight(index) + RowGap;
    }

    if (IsNoteShown()) {
        size.x = math::Max(size.x, note_->GetDesiredSize().x);
        size.y += note_->GetDesiredSize().y + RowGap;
    }

    // 마지막 줄 아래에는 줄 사이가 없다.
    return size.y > 0.0f ? Vec2{size.x + Padding * 2.0f, size.y - RowGap + Padding * 2.0f} : size;
}

Result<void> LevelViewportLegendView::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace LevelViewportLegendView_cpp;
    SetGeometry(geometry);
    float top = Padding;
    for (usize index = 0; index < rowCount_; ++index) {
        const Vec2 size = labels_[index]->GetDesiredSize();
        const float height = RowHeight(index);
        const Vec2 position{Padding + SwatchSize + SwatchGap, top + (height - size.y) * 0.5f};
        if (auto arranged = labels_[index]->ArrangeIfNeeded(PlacedAt(geometry, position, size));
            !arranged) {
            return arranged;
        }

        top += height + RowGap;
    }

    return IsNoteShown()
               ? note_->ArrangeIfNeeded(PlacedAt(geometry, {Padding, top}, note_->GetDesiredSize()))
               : Result<void>::Success();
}

Result<void> LevelViewportLegendView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    using namespace LevelViewportLegendView_cpp;
    const ui::Geometry& geometry = GetGeometry();
    if (auto painted =
            list.TryAddBrush(geometry, ui::Brush::RoundedBox(BackdropColor, BackdropRadius),
                             LinearColor{1.0f, 1.0f, 1.0f, 1.0f}, layer);
        !painted) {
        return painted;
    }

    float top = Padding;
    for (usize index = 0; index < rowCount_; ++index) {
        const float height = RowHeight(index);
        const Vec2 position{Padding, top + (height - SwatchSize) * 0.5f};
        const ui::PaintBox swatch{PlacedAt(geometry, position, {SwatchSize, SwatchSize}),
                                  colors_[index], layer};
        if (auto painted = list.TryAddBox(swatch); !painted) {
            return painted;
        }

        top += height + RowGap;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
