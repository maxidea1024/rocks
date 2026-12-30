#include <UiWidget/Text/MarkdownWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

MarkdownWidget::MarkdownWidget(Allocator& allocator) noexcept
    : font_(allocator), allocator_(allocator) {
    InitDefaultClipping(WidgetClipping::ClipToBounds);
}

Result<SharedPtr<Element>> MarkdownWidget::BuildElement(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<SharedPtr<Element>>::Failure(outer.Error());
    }

    auto tree = objects.Resolve<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    const auto font = ToFontStyle(font_, fontSize_);
    if (!font) {
        return Result<SharedPtr<Element>>::Failure(font.Error());
    }

    shaper_ = tree.Value().Get().Value()->FindTextShaper(objects);
    auto view = SharedPtr<MarkdownView>::TryMake(allocator_, allocator_, shaper_);
    if (!view) {
        shaper_.Reset();
        return Result<SharedPtr<Element>>::Failure(view.Error());
    }

    MarkdownView& element = *view.Value();
    auto ready = element.Initialize({.font = font.Value()});
    if (ready) {
        // 선택·복사는 WidgetTree의 클립보드를 쓴다(28.6절).
        element.SetPlatform(tree.Value().Get().Value()->FindPlatform(objects));
        element.SetSelectable(selectable_);
    }

    if (ready && text_.IsValid()) {
        ready = element.SetMarkdown(text_);
    }

    if (!ready) {
        shaper_.Reset();
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(Move(view.Value()));
}

const Text& MarkdownWidget::GetText() const noexcept {
    return text_;
}

Result<void> MarkdownWidget::SetText(const Text& markdown) noexcept {
    Text copy = markdown.Clone();

    if (auto live = CachedElement()) {
        auto shown = StaticElementCast<MarkdownView>(*live).SetMarkdown(copy);
        if (!shown) {
            return shown;
        }
    }

    text_ = Move(copy);
    LogNotifyFailure(NotifyChanged<&MarkdownWidget::text_>(), "text");
    return Result<void>::Success();
}

Result<void> MarkdownWidget::SetFontSize(float size) noexcept {
    if (!math::IsFinite(size) || size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement(); live && size != fontSize_) {
        const auto font = ToFontStyle(font_, size);
        if (!font) {
            return Result<void>::Failure(font.Error());
        }

        auto shown = StaticElementCast<MarkdownView>(*live).SetTextStyle({.font = font.Value()});
        if (!shown) {
            return shown;
        }
    }

    if (fontSize_ != size) {
        fontSize_ = size;
        LogNotifyFailure(NotifyChanged<&MarkdownWidget::fontSize_>(), "fontSize");
    }

    return Result<void>::Success();
}

float MarkdownWidget::FontSize() const noexcept {
    return fontSize_;
}

Result<void> MarkdownWidget::SetFont(const WidgetFont& font) noexcept {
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
        auto shown = StaticElementCast<MarkdownView>(*live).SetTextStyle({.font = style.Value()});
        if (!shown) {
            return shown;
        }
    }

    font_ = Move(copy);
    return Result<void>::Success();
}

const WidgetFont& MarkdownWidget::GetFont() const noexcept {
    return font_;
}

Result<void> MarkdownWidget::SetSelectable(bool selectable) noexcept {
    if (selectable == selectable_) {
        return Result<void>::Success();
    }

    if (auto live = CachedElement()) {
        StaticElementCast<MarkdownView>(*live).SetSelectable(selectable);
    }

    selectable_ = selectable;
    LogNotifyFailure(NotifyChanged<&MarkdownWidget::selectable_>(), "selectable");
    return Result<void>::Success();
}

bool MarkdownWidget::IsSelectable() const noexcept {
    return selectable_;
}

Result<void> MarkdownWidget::RefreshText() noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<MarkdownView>(*live).Refresh() : Result<void>::Success();
}

void MarkdownWidget::ReleaseElements() noexcept {
    Widget::ReleaseElements();
    shaper_.Reset();
}

} // namespace rocks::ui
