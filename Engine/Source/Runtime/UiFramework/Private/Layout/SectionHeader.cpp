#include <Core/Math/MathUtility.h>
#include <UiFramework/Layout/SectionHeader.h>
#include <UiFramework/Layout/Separator.h>

namespace rocks::ui {

SectionHeader::SectionHeader(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

Result<void> SectionHeader::Initialize(SharedPtr<Element> content,
                                       SectionHeaderAlignment alignment) noexcept {
    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!content) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = allocator_;
    auto leading = SharedPtr<Separator>::TryMake(allocator, allocator);
    auto trailing = SharedPtr<Separator>::TryMake(allocator, allocator);
    if (!leading || !trailing) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const ColorRef line = ColorRef::Specified({1, 1, 1, SectionHeaderLineAlpha});
    leading.Value()->SetColor(line);
    trailing.Value()->SetColor(line);
    auto added = TryAddChild(leading.Value());
    if (added) {
        added = TryAddChild(content);
    }

    if (added) {
        added = TryAddChild(trailing.Value());
    }

    if (!added) {
        // 붙은 것만 뗀다(부분 실패에서 앞 상태로).
        (void)RemoveChild(*leading.Value());
        (void)RemoveChild(*content);
        return added;
    }

    leading_ = leading.Value();
    trailing_ = trailing.Value();
    content_ = Move(content);
    alignment_ = alignment;
    return Result<void>::Success();
}

void SectionHeader::SetAlignment(SectionHeaderAlignment alignment) noexcept {
    if (alignment_ != alignment) {
        alignment_ = alignment;
        InvalidateArrangement();
    }
}

SectionHeaderAlignment SectionHeader::Alignment() const noexcept {
    return alignment_;
}

Separator* SectionHeader::LeadingLine() const noexcept {
    return leading_.Get();
}

Separator* SectionHeader::TrailingLine() const noexcept {
    return trailing_.Get();
}

Element* SectionHeader::Content() const noexcept {
    return content_.Get();
}

Vec2 SectionHeader::ComputeDesiredSize(float) const noexcept {
    if (!content_) {
        return {};
    }

    const Vec2 content =
        content_->GetVisibility() == Visibility::Collapsed ? Vec2{} : content_->SlotDesiredSize();
    const float line = leading_ ? leading_->Thickness() : 0;
    return {content.x + contentPadding_ * 2, math::Max(content.y, line)};
}

void SectionHeader::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const float padding = host.Metric(SectionHeaderContentPaddingMetric);
    if (padding != contentPadding_) {
        contentPadding_ = padding;
        InvalidateLayout();
    }
}

Result<void> SectionHeader::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_) {
        return Result<void>::Success();
    }

    const Vec2 content =
        content_->GetVisibility() == Visibility::Collapsed ? Vec2{} : content_->SlotDesiredSize();
    const float free = math::Max(0.0f, geometry.size.x - content.x - contentPadding_ * 2);
    float before = free * 0.5f;
    if (alignment_ == SectionHeaderAlignment::Left) {
        before = 0;
    } else if (alignment_ == SectionHeaderAlignment::Right) {
        before = free;
    }

    const float after = free - before;
    const float line = leading_->Thickness();
    const float lineY = (geometry.size.y - line) * 0.5f;
    const float contentX = before + contentPadding_;
    auto arranged = leading_->ArrangeInSlot(
        GetGeometry().MakeChild({before, line}, {1, 0, 0, 1, 0, lineY}, {}, {}));
    if (arranged) {
        arranged = content_->ArrangeInSlot(GetGeometry().MakeChild(
            content, {1, 0, 0, 1, contentX, (geometry.size.y - content.y) * 0.5f}, {}, {}));
    }

    if (arranged) {
        arranged = trailing_->ArrangeInSlot(GetGeometry().MakeChild(
            {after, line}, {1, 0, 0, 1, contentX + content.x + contentPadding_, lineY}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui
