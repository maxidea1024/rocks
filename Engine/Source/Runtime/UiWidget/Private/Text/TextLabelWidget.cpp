#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::ui {

TextLabelWidget::TextLabelWidget(Allocator& allocator) noexcept
    : font_(allocator), allocator_(allocator) {
}

Result<void> TextLabelWidget::Shape(TextLabel& label, const Text& value,
                                    const FontStyle& font) const noexcept {
    if (!value.IsValid()) {
        return label.SetShapedText({}, {}, {}, font.size, false);
    }

    SharedPtr<TextLabel> marker;
    if (ellipsis_ && shaper_) {
        auto shapedMarker = MakeEllipsisMarker(allocator_, shaper_, font);
        if (!shapedMarker) {
            return Result<void>::Failure(shapedMarker.Error());
        }

        marker = Move(shapedMarker.Value());
    }

    // 글자는 레이블에 묶는다(창 언어를 따른다). 외곽선은 묶음 양식에 실어 다시 풀 때도 유지한다.
    FontStyle style = font;
    style.outline = label.GetOutline();
    auto shaped = shaper_ ? label.BindText(value, shaper_, style)
                          : Result<void>::Failure(ErrorCode::NotReady);
    if (shaped) {
        // 말줄임을 켜면 여러 줄 끝 말줄임이다(Docs/Design/UiToolkit 9.1절 UW4o).
        label.SetOverflow(marker ? TextOverflow::MultiLineEnd : TextOverflow::Clip);
        label.SetEllipsisMarker(Move(marker));
    }

    return shaped;
}

Result<SharedPtr<Element>> TextLabelWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    auto layout = ApplyTextLayout(*label.Value());
    if (!layout) {
        return Result<SharedPtr<Element>>::Failure(layout.Error());
    }

    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<SharedPtr<Element>>::Failure(outer.Error());
    }

    auto tree = objects.Resolve<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    const auto style = ToFontStyle(font_, fontSize_);
    if (!style) {
        return Result<SharedPtr<Element>>::Failure(style.Error());
    }

    fontStyle_ = style.Value();
    shaper_ = tree.Value().Get().Value()->FindTextShaper(objects);
    auto shaped = Shape(*label.Value(), text_, fontStyle_);
    if (!shaped) {
        shaper_.Reset();
        return Result<SharedPtr<Element>>::Failure(shaped.Error());
    }

    label.Value()->SetColor(tint_);
    return Result<SharedPtr<Element>>::Success(Move(label.Value()));
}

Result<void> TextLabelWidget::SetText(const Text& text) noexcept {
    Text copy = text.Clone();

    if (auto live = CachedElement()) {
        auto shaped = Shape(StaticElementCast<TextLabel>(*live), text, fontStyle_);
        if (!shaped) {
            return shaped;
        }
    }

    text_ = Move(copy);
    LogNotifyFailure(NotifyChanged<&TextLabelWidget::text_>(), "text");
    return Result<void>::Success();
}

const Text& TextLabelWidget::GetText() const noexcept {
    return text_;
}

Result<void> TextLabelWidget::SetFontSize(float size) noexcept {
    if (!math::IsFinite(size) || size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (fontSize_ != size) {
        if (auto live = CachedElement()) {
            FontStyle style = fontStyle_;
            style.size = size;
            auto shaped = Shape(StaticElementCast<TextLabel>(*live), text_, style);
            if (!shaped) {
                return shaped;
            }

            fontStyle_ = style;
        }

        fontSize_ = size;
        LogNotifyFailure(NotifyChanged<&TextLabelWidget::fontSize_>(), "fontSize");
    }

    return Result<void>::Success();
}

Result<void> TextLabelWidget::SetFont(const WidgetFont& font) noexcept {
    if (font == font_) {
        return Result<void>::Success();
    }

    const auto style = ToFontStyle(font, fontSize_);
    if (!style) {
        return Result<void>::Failure(style.Error());
    }

    WidgetFont copy(font_.typeface.GetAllocator());
    if (auto copied = copy.TryAssign(font); !copied) {
        return copied;
    }

    if (auto live = CachedElement()) {
        auto shaped = Shape(StaticElementCast<TextLabel>(*live), text_, style.Value());
        if (!shaped) {
            return shaped;
        }

        fontStyle_ = style.Value();
    }

    font_ = Move(copy);
    return Result<void>::Success();
}

const WidgetFont& TextLabelWidget::GetFont() const noexcept {
    return font_;
}

Result<void> TextLabelWidget::SetEllipsis(bool enabled) noexcept {
    if (enabled == ellipsis_) {
        return Result<void>::Success();
    }

    if (auto live = CachedElement()) {
        SharedPtr<TextLabel> marker;
        if (enabled && shaper_) {
            auto shaped = MakeEllipsisMarker(allocator_, shaper_, fontStyle_);
            if (!shaped) {
                return Result<void>::Failure(shaped.Error());
            }

            marker = Move(shaped.Value());
        }

        // 말줄임을 켜면 여러 줄 끝 말줄임이다(Docs/Design/UiToolkit 9.1절 UW4o).

        StaticElementCast<TextLabel>(*live).SetOverflow(marker ? TextOverflow::MultiLineEnd
                                                               : TextOverflow::Clip);

        StaticElementCast<TextLabel>(*live).SetEllipsisMarker(Move(marker));
    }

    ellipsis_ = enabled;
    LogNotifyFailure(NotifyChanged<&TextLabelWidget::ellipsis_>(), "ellipsis");
    return Result<void>::Success();
}

Result<void> TextLabelWidget::SetTint(LinearColor tint) noexcept {
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tint_ = tint;
    if (auto live = CachedElement()) {
        StaticElementCast<TextLabel>(*live).SetColor(tint);
    }

    return Result<void>::Success();
}

LinearColor TextLabelWidget::Tint() const noexcept {
    return tint_;
}

void TextLabelWidget::ReleaseElements() noexcept {
    Widget::ReleaseElements();
    shaper_.Reset();
}

} // namespace rocks::ui
