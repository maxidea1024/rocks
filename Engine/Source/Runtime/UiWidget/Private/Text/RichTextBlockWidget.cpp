#include "CopyRichTextStyles.h"
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichTextBlockWidget{"UiWidget.RichTextBlock"};

// 켠 항목만 값이 있는 run 스타일이다. 색은 위젯 tint를 곱한 색이 레이블 색 대신이다(27.11절).
RichTextRunStyle ToRunStyle(const RichTextStyle& style, LinearColor tint) noexcept {
    RichTextRunStyle run;
    if (style.overrideTypeface) {
        run.typeface = ToTypeface(style.typeface);
    }

    if (style.overrideItalic) {
        run.italic = style.italic;
    }

    if (style.overrideFontSize) {
        run.size = style.fontSize;
    }

    if (style.overrideTint) {
        run.color = ColorRef::Specified(style.tint * tint);
    }

    run.underline = style.underline;
    run.strikeThrough = style.strikeThrough;
    return run;
}

} // namespace

RichTextBlockWidget::RichTextBlockWidget(Allocator& allocator) noexcept
    : styles_(allocator), styleSheet_(allocator), allocator_(allocator), decorators_(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

RichTextBlockWidget::Look RichTextBlockWidget::CurrentLook() const noexcept {
    return {.styles = styles_.View(),
            .decorators = decorators_.View(),
            .sheet = sheet_.Get(),
            .overrideDefaultStyle = overrideDefaultStyle_,
            .fontSize = fontSize_,
            .tint = tint_};
}

const RichTextStyle* RichTextBlockWidget::DefaultRow(const Look& look) noexcept {
    return look.sheet != nullptr && !look.overrideDefaultStyle ? look.sheet->DefaultStyle()
                                                               : nullptr;
}

TextStyle RichTextBlockWidget::BaseStyle(const Look& look) noexcept {
    TextStyle base{.font = {.size = look.fontSize}, .color = ColorRef::Specified(look.tint)};
    const RichTextStyle* row = DefaultRow(look);
    if (row == nullptr) {
        return base;
    }

    const RichTextRunStyle run = ToRunStyle(*row, look.tint);
    if (run.typeface) {
        base.font.typeface = *run.typeface;
    }

    if (run.italic && *run.italic) {
        // 기울임 짝이 없는 typeface는 그대로다(태그 스타일과 같은 규칙 — 27.3절).
        if (const Optional<Typeface> italic = ItalicTypeface(base.font.typeface)) {
            base.font.typeface = *italic;
        }
    }

    if (run.size) {
        base.font.size = *run.size;
    }

    if (run.color) {
        base.color = *run.color;
    }

    return base;
}

Result<void> RichTextBlockWidget::Apply(RichText& rich, const Look& look) noexcept {
    RichTextStyleSet& set = rich.Styles();
    set.Clear();
    auto applied = set.AddDefaults();
    const auto add = [&](Span<const RichTextStyle> styles) noexcept {
        for (usize i = 0; applied && i < styles.Size(); ++i) {
            applied = set.Set(styles[i].name.View(), ToRunStyle(styles[i], look.tint));
        }
    };
    if (look.sheet != nullptr) {
        add(look.sheet->Styles());
    }

    add(look.styles);
    if (!applied) {
        return applied;
    }

    // 태그가 Default 행 안에 중첩된 것처럼 덮게 한다(기울임과 굵기를 따로 넘긴다). 크기와 색은
    // BaseStyle에 있다.
    RichTextRunStyle baseRun;
    if (const RichTextStyle* row = DefaultRow(look)) {
        baseRun = ToRunStyle(*row, look.tint);
        baseRun.size = {};
        baseRun.color = {};
    }

    rich.SetBaseRun(baseRun);
    rich.ClearDecorators();
    for (usize i = 0; applied && i < look.decorators.Size(); ++i) {
        applied = rich.AddDecorator(look.decorators[i]);
    }

    return applied;
}

Result<void> RichTextBlockWidget::Show(const Look& look) const noexcept {
    auto live = CachedElement();
    if (!live) {
        return Result<void>::Success();
    }

    RichText& rich = StaticElementCast<RichText>(*live);
    auto shown = Apply(rich, look);
    if (shown) {
        // 기본 스타일을 넣으며 글자를 다시 만든다.
        shown = rich.SetTextStyle(BaseStyle(look));
    }

    if (shown) {
        return shown;
    }

    // RichText는 실패하면 앞 글자를 유지한다. 다음 갱신이 실패한 값을 쓰지 않게 스타일도 되돌린다.
    const Look current = CurrentLook();
    auto restored = Apply(rich, current);
    if (restored) {
        restored = rich.SetTextStyle(BaseStyle(current));
    }

    if (!restored) {
        Log::Error(LogRichTextBlockWidget,
                   "The rich text could not restore its previous styles: {Error}",
                   ErrorCodeName(restored.Error()));
    }

    return shown;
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

    // 시트 에셋은 WidgetTemplateLibrary가 자료로 실어야 쓰인다(53.9.2절 3항 — 위젯마다 한 번
    // 경고한다).
    if (!styleSheet_.IsNull() && !sheet_ && !missingSheetWarned_) {
        missingSheetWarned_ = true;
        Log::Warning(LogRichTextBlockWidget,
                     "A rich text widget has a style sheet asset but no style sheet; create the "
                     "screen through WidgetTemplateLibrary or call SetStyleSheet");
    }

    RichText& element = *rich.Value();
    const Look look = CurrentLook();
    auto ready = element.Initialize(BaseStyle(look));
    if (ready) {
        ready = Apply(element, look);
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
    if (auto copied = CopyRichTextStyles(styles, allocator_, replacement); !copied) {
        return copied;
    }

    Look look = CurrentLook();
    look.styles = replacement.View();
    if (auto shown = Show(look); !shown) {
        return shown;
    }

    styles_ = Move(replacement);
    return Result<void>::Success();
}

Result<void>
RichTextBlockWidget::SetStyleSheet(SharedPtr<const RichTextStyleSheetData> sheet) noexcept {
    if (sheet.Get() == sheet_.Get()) {
        return Result<void>::Success();
    }

    Look look = CurrentLook();
    look.sheet = sheet.Get();
    if (auto shown = Show(look); !shown) {
        return shown;
    }

    sheet_ = Move(sheet);
    return Result<void>::Success();
}

const SharedPtr<const RichTextStyleSheetData>& RichTextBlockWidget::StyleSheet() const noexcept {
    return sheet_;
}

Result<void> RichTextBlockWidget::SetStyleSheetAsset(AssetId asset) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return styleSheet_.TryAssign(asset, {});
}

AssetId RichTextBlockWidget::StyleSheetAsset() const noexcept {
    return styleSheet_.asset;
}

const SoftObjectRef<RichTextStyleSheet>& RichTextBlockWidget::StyleSheetAssetRef() const noexcept {
    return styleSheet_;
}

Result<void> RichTextBlockWidget::SetOverrideDefaultStyle(bool enabled) noexcept {
    if (enabled == overrideDefaultStyle_) {
        return Result<void>::Success();
    }

    Look look = CurrentLook();
    look.overrideDefaultStyle = enabled;
    if (auto shown = Show(look); !shown) {
        return shown;
    }

    overrideDefaultStyle_ = enabled;
    return Result<void>::Success();
}

bool RichTextBlockWidget::OverridesDefaultStyle() const noexcept {
    return overrideDefaultStyle_;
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

    Look look = CurrentLook();
    look.decorators = replacement.View();
    if (auto shown = Show(look); !shown) {
        return shown;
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

    if (fontSize_ != size) {
        Look look = CurrentLook();
        look.fontSize = size;
        if (auto shown = Show(look); !shown) {
            return shown;
        }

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

    // 스타일 색은 tint를 곱해 두므로 스타일 집합도 다시 만든다.
    Look look = CurrentLook();
    look.tint = tint;
    if (auto shown = Show(look); !shown) {
        return shown;
    }

    tint_ = tint;
    return Result<void>::Success();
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
