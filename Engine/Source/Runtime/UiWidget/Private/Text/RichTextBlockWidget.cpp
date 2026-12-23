#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

RichTextBlockWidget::RichTextBlockWidget(Allocator& allocator) noexcept
    : styles_(allocator), allocator_(allocator), decorators_(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<void>
RichTextBlockWidget::Apply(RichText& rich, Span<const RichTextStyle> styles,
                           Span<const SharedPtr<RichTextDecorator>> decorators) const noexcept {
    RichTextStyleSet& set = rich.Styles();
    set.Clear();
    auto applied = set.AddDefaults();
    for (usize i = 0; applied && i < styles.Size(); ++i) {
        const RichTextStyle& style = styles[i];
        RichTextRunStyle run;
        // 스타일 색은 위젯 tint를 곱한 색이 레이블 색 대신이다(27.11절 — 지금까지의 곱 규칙).
        run.color = ColorRef::Specified(style.tint * tint_);
        run.underline = style.underline;
        run.strikeThrough = style.strikeThrough;
        applied = set.Set(style.name.View(), run);
    }

    if (!applied) {
        return applied;
    }

    rich.ClearDecorators();
    for (usize i = 0; applied && i < decorators.Size(); ++i) {
        applied = rich.AddDecorator(decorators[i]);
    }

    return applied;
}

TextLabel& RichTextBlockWidget::ResolveTextLabel(Element& element) const noexcept {
    return *StaticElementCast<RichText>(element).Label();
}

Result<SharedPtr<Element>> RichTextBlockWidget::BuildElement(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<SharedPtr<Element>>::Failure(outer.Error());
    }

    auto tree = objects.Resolve<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    shaper_ = tree.Value().Get().Value()->FindTextShaper(objects);
    auto rich = SharedPtr<RichText>::TryMake(allocator_, allocator_, shaper_);
    if (!rich) {
        shaper_.Reset();
        return Result<SharedPtr<Element>>::Failure(rich.Error());
    }

    RichText& element = *rich.Value();
    auto ready =
        element.Initialize({.font = {.size = fontSize_}, .color = ColorRef::Specified(tint_)});
    if (ready) {
        ready = Apply(element, styles_.View(), decorators_.View());
    }

    if (ready) {
        ready = ApplyTextLayout(*element.Label());
    }

    // 선택·복사는 WidgetTree의 클립보드를 쓴다(27.8절).
    element.SetPlatform(tree.Value().Get().Value()->FindPlatform(objects));
    element.SetSelectable(selectable_);

    if (ready && ellipsis_) {
        // 말줄임을 켜면 여러 줄 끝 말줄임이다(Docs/Design/UiToolkit 9.1절 UW4o).
        ready = element.SetOverflow(TextOverflow::MultiLineEnd);
    }

    if (ready && text_.IsValid()) {
        ready = element.SetText(text_);
    }

    if (!ready) {
        shaper_.Reset();
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(Move(rich.Value()));
}

const Text& RichTextBlockWidget::GetText() const noexcept {
    return text_;
}

Result<void> RichTextBlockWidget::SetText(const Text& value) noexcept {
    Text copy = value.Clone();

    if (auto live = CachedElement()) {
        auto shown = StaticElementCast<RichText>(*live).SetText(copy);
        if (!shown) {
            return shown;
        }
    }

    text_ = Move(copy);
    LogNotifyFailure(NotifyChanged<&RichTextBlockWidget::text_>(), "text");
    return Result<void>::Success();
}

Result<void> RichTextBlockWidget::SetStyles(Span<const RichTextStyle> styles) noexcept {
    Array<RichTextStyle> replacement(allocator_);
    for (const auto& style : styles) {
        if (style.name.View().IsEmpty() || !style.tint.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const auto& previous : replacement) {
            if (previous.name.View() == style.name.View()) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        auto entry = replacement.TryEmplaceBack(allocator_);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto copied = entry.Value()->name.TryAssign(style.name.View());
        if (!copied) {
            return copied;
        }

        entry.Value()->tint = style.tint;
        entry.Value()->underline = style.underline;
        entry.Value()->strikeThrough = style.strikeThrough;
    }

    if (auto live = CachedElement()) {
        RichText& rich = StaticElementCast<RichText>(*live);
        auto applied = Apply(rich, replacement.View(), decorators_.View());
        if (applied) {
            applied = rich.Refresh();
        }

        if (!applied) {
            return applied;
        }
    }

    styles_ = Move(replacement);
    return Result<void>::Success();
}

Result<void>
RichTextBlockWidget::SetDecorators(Span<const SharedPtr<RichTextDecorator>> decorators) noexcept {
    Array<SharedPtr<RichTextDecorator>> replacement(allocator_);
    for (const auto& decorator : decorators) {
        if (!decorator) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = replacement.TryPushBack(decorator); !added) {
            return added;
        }
    }

    if (auto live = CachedElement()) {
        RichText& rich = StaticElementCast<RichText>(*live);
        auto applied = Apply(rich, styles_.View(), replacement.View());
        if (applied) {
            applied = rich.Refresh();
        }

        if (!applied) {
            return applied;
        }
    }

    decorators_ = Move(replacement);
    return Result<void>::Success();
}

Result<void> RichTextBlockWidget::SetSelectable(bool selectable) noexcept {
    if (selectable == selectable_) {
        return Result<void>::Success();
    }

    if (auto live = CachedElement()) {
        StaticElementCast<RichText>(*live).SetSelectable(selectable);
    }

    selectable_ = selectable;
    LogNotifyFailure(NotifyChanged<&RichTextBlockWidget::selectable_>(), "selectable");
    return Result<void>::Success();
}

bool RichTextBlockWidget::IsSelectable() const noexcept {
    return selectable_;
}

Result<void> RichTextBlockWidget::SetFontSize(float size) noexcept {
    if (!math::IsFinite(size) || size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement(); live && size != fontSize_) {
        auto shown = StaticElementCast<RichText>(*live).SetTextStyle(
            {.font = {.size = size}, .color = ColorRef::Specified(tint_)});
        if (!shown) {
            return shown;
        }
    }

    if (fontSize_ != size) {
        fontSize_ = size;
        LogNotifyFailure(NotifyChanged<&RichTextBlockWidget::fontSize_>(), "fontSize");
    }

    return Result<void>::Success();
}

Result<void> RichTextBlockWidget::SetEllipsis(bool enabled) noexcept {
    if (enabled == ellipsis_) {
        return Result<void>::Success();
    }

    if (auto live = CachedElement()) {
        // 말줄임을 켜면 여러 줄 끝 말줄임이다(Docs/Design/UiToolkit 9.1절 UW4o).
        auto set = StaticElementCast<RichText>(*live).SetOverflow(
            enabled ? TextOverflow::MultiLineEnd : TextOverflow::Clip);
        if (!set) {
            return set;
        }
    }

    ellipsis_ = enabled;
    LogNotifyFailure(NotifyChanged<&RichTextBlockWidget::ellipsis_>(), "ellipsis");
    return Result<void>::Success();
}

Result<void> RichTextBlockWidget::SetTint(LinearColor tint) noexcept {
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tint_ = tint;
    auto live = CachedElement();
    if (!live) {
        return Result<void>::Success();
    }

    // 스타일 색은 tint를 곱해 두었으므로 스타일 집합도 다시 만든다.
    RichText& rich = StaticElementCast<RichText>(*live);
    auto applied = Apply(rich, styles_.View(), decorators_.View());
    if (applied) {
        applied =
            rich.SetTextStyle({.font = {.size = fontSize_}, .color = ColorRef::Specified(tint)});
    }

    return applied;
}

Result<void> RichTextBlockWidget::RefreshText() noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<RichText>(*live).Refresh() : Result<void>::Success();
}

void RichTextBlockWidget::ReleaseElements() noexcept {
    Widget::ReleaseElements();
    shaper_.Reset();
}

} // namespace rocks::ui
