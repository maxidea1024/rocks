#include "AssistantTitleBar.h"

#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

namespace {

constexpr float ToggleLeft = 11.0f;
constexpr float ToggleSize = 28.0f;
// 펼친 옆줄 옆에서 제목이 시작하는 자리다.
constexpr float TitleLeft = 52.0f;
constexpr float EndMargin = 11.0f;
constexpr float Gap = 8.0f;

} // namespace

Result<void> AssistantTitleBar::Build(AssistantParts& parts, const SharedPtr<ui::Element>& toggle,
                                      const SharedPtr<ui::InlineEditableText>& title,
                                      const SharedPtr<ui::Element>& end) noexcept {
    ground_ = parts.Box(ui::StyleBrush::Color(ui::ThemeSlot::Panel), {}, {});
    line_ = parts.Line();
    if (!parts.IsGood()) {
        return parts.Take();
    }

    ground_->SetVisibility(ui::Visibility::HitTestInvisible);
    toggle_ = toggle;
    title_ = title;
    end_ = end;
    const SharedPtr<ui::Element> layers[] = {ground_, toggle_, title_, end_, line_};
    for (const SharedPtr<ui::Element>& layer : layers) {
        if (layer) {
            parts.Check(TryAddChild(layer));
        }
    }

    return parts.Take();
}

void AssistantTitleBar::SetCentered(bool centered) noexcept {
    if (centered_ != centered) {
        centered_ = centered;
        InvalidateArrangement();
    }
}

void AssistantTitleBar::ApplyLook(AssistantParts& parts) noexcept {
    parts.ApplyLook(*ground_, AssistantStyle::BarGlass());
}

Vec2 AssistantTitleBar::ComputeDesiredSize(float) const noexcept {
    return {ToggleLeft + ToggleSize + EndMargin, AssistantStyle::TitleHeight};
}

Result<void> AssistantTitleBar::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!title_) {
        return Result<void>::Success();
    }

    const Vec2 size = geometry.size;
    const Vec2 end = end_ ? end_->GetDesiredSize() : Vec2{};
    const float endLeft = math::Max(0.0f, size.x - EndMargin - end.x);
    const float left = centered_ ? ToggleLeft + ToggleSize + Gap : TitleLeft;
    const float room = math::Max(0.0f, endLeft - (end.x > 0 ? Gap : 0.0f) - left);
    // 올려 잡지 않으면 반올림 때문에 다 들어가는 제목이 말줄임된다.
    const float width =
        title_->IsInEditMode() ? room : math::Min(room, math::Ceil(title_->GetDesiredSize().x));
    const float middle = math::Round((size.x - width) * 0.5f);
    const float titleLeft = centered_ ? math::Clamp(middle, left, left + room - width) : left;

    const auto place = [&](const SharedPtr<ui::Element>& element, Vec2 at, Vec2 room) noexcept {
        return element ? element->ArrangeIfNeeded(
                             geometry.MakeChild(room, {1, 0, 0, 1, at.x, at.y}, {}, {}))
                       : Result<void>::Success();
    };
    Result<void> placed = place(ground_, {}, size);
    if (placed) {
        placed = place(toggle_, {ToggleLeft, math::Round((size.y - ToggleSize) * 0.5f)},
                       {ToggleSize, ToggleSize});
    }

    if (placed) {
        placed = place(title_, {titleLeft, 0}, {width, size.y});
    }

    if (placed) {
        placed = place(end_, {endLeft, math::Round((size.y - end.y) * 0.5f)}, end);
    }

    if (placed) {
        placed =
            place(line_, {0, size.y - AssistantStyle::Outline}, {size.x, AssistantStyle::Outline});
    }

    return placed;
}

} // namespace rocks::editor
