#include "AssistantTranscriptRow.h"

#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/Geometry.h>

namespace rocks::editor {

Result<void> AssistantTranscriptRow::Show(const SharedPtr<ui::Element>& content, float before,
                                          float after, float outdent) noexcept {
    if (before != before_ || after != after_ || outdent != outdent_) {
        outdent_ = outdent;
        before_ = before;
        after_ = after;
        InvalidateLayout();
    }

    if (content == content_ && (!content || content->Parent() == this)) {
        return Result<void>::Success();
    }

    if (content_ && content_->Parent() == this) {
        static_cast<void>(RemoveChild(*content_));
    }

    content_ = {};
    if (content) {
        if (auto added = TryAddChild(content); !added) {
            return added;
        }

        content_ = content;
    }

    InvalidateLayout();
    return Result<void>::Success();
}

bool AssistantTranscriptRow::HasContent() const noexcept {
    return content_ && content_->GetVisibility() != ui::Visibility::Collapsed;
}

float AssistantTranscriptRow::Before() const noexcept {
    return HasContent() ? before_ : 0.0f;
}

float AssistantTranscriptRow::ContentWidth(float width) noexcept {
    return math::Max(0.0f, math::Min(width, AssistantStyle::MaxColumnWidth) -
                               AssistantStyle::ChatMargin * 2);
}

Vec2 AssistantTranscriptRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 size = HasContent() ? content_->GetDesiredSize() : Vec2{};
    return {size.x + AssistantStyle::ChatMargin * 2, Before() + size.y + after_};
}

Vec2 AssistantTranscriptRow::MeasureForWidth(float width) noexcept {
    const float height =
        HasContent() ? content_->MeasureForWidth(ContentWidth(width) + outdent_).y : 0.0f;
    return {width, Before() + height + after_};
}

Result<void> AssistantTranscriptRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!HasContent()) {
        return Result<void>::Success();
    }

    const float column = ContentWidth(geometry.size.x);
    const float width = column + outdent_;
    const Vec2 size{width, math::Max(0.0f, geometry.size.y - Before() - after_)};
    const float left = math::Round((geometry.size.x - column) * 0.5f) - outdent_;
    return content_->ArrangeIfNeeded(
        geometry.MakeChild(size, {1, 0, 0, 1, left, Before()}, {}, {}));
}

} // namespace rocks::editor
