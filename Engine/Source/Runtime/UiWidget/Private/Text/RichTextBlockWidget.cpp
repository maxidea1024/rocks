#include "../Extensions/ExtensionObjectName.h"
#include "CopyRichTextStyles.h"
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Text/RichTextBlockDecorator.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/WidgetFontSize.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichTextBlockWidget{"UiWidget.RichTextBlock"};
constexpr StringView RichTextDecoratorName = "Decorator";

// 켠 항목만 값이 있는 run 스타일이다. 색은 위젯 tint를 곱한 색이 레이블 색 대신이다(27.11절).
// 글꼴을 덮으면 에셋·typeface·자간·기울임을 모두 정하고, typeface를 덮으면 그 뒤에 바꾼다(53.21.7절
// 23항). 오류: 글꼴의 typeface 이름을 풀지 못함(ToFontStyle).
Result<RichTextRunStyle> ToRunStyle(const RichTextStyle& style, LinearColor tint) noexcept {
    RichTextRunStyle run;
    if (style.overrideFont) {
        // 크기는 overrideFontSize가 정하므로 아무 유효한 값이나 넘긴다.
        const auto font = ToFontStyle(style.font, DefaultWidgetFontSize);
        if (!font) {
            return Result<RichTextRunStyle>::Failure(font.Error());
        }

        run.font = font.Value().font;
        run.typeface = font.Value().typeface;
        run.letterSpacing = font.Value().letterSpacing;
        run.skew = font.Value().skew;
    }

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
    return Result<RichTextRunStyle>::Success(run);
}

} // namespace

RichTextBlockWidget::RichTextBlockWidget(Allocator& allocator) noexcept
    : font_(allocator), styles_(allocator), styleSheet_(allocator), allocator_(allocator),
      decorators_(allocator), decoratorClasses_(allocator), decoratorInstances_(allocator),
      classDecorators_(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

RichTextBlockWidget::Look RichTextBlockWidget::CurrentLook() const noexcept {
    return {.styles = styles_.View(),
            .decorators = decorators_.View(),
            .classDecorators = classDecorators_.View(),
            .sheet = sheet_.Get(),
            .overrideDefaultStyle = overrideDefaultStyle_,
            .font = fontStyle_,
            .tint = tint_};
}

const RichTextStyle* RichTextBlockWidget::DefaultRow(const Look& look) noexcept {
    return look.sheet != nullptr && !look.overrideDefaultStyle ? look.sheet->DefaultStyle()
                                                               : nullptr;
}

Result<TextStyle> RichTextBlockWidget::BaseStyle(const Look& look) noexcept {
    TextStyle base{.font = look.font, .color = ColorRef::Specified(look.tint)};
    const RichTextStyle* row = DefaultRow(look);
    if (row == nullptr) {
        return Result<TextStyle>::Success(base);
    }

    const auto resolved = ToRunStyle(*row, look.tint);
    if (!resolved) {
        return Result<TextStyle>::Failure(resolved.Error());
    }

    const RichTextRunStyle& run = resolved.Value();
    if (run.font) {
        base.font.font = *run.font;
    }

    if (run.letterSpacing) {
        base.font.letterSpacing = *run.letterSpacing;
    }

    if (run.skew) {
        base.font.skew = *run.skew;
    }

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

    return Result<TextStyle>::Success(base);
}

Result<void> RichTextBlockWidget::Apply(RichText& rich, const Look& look) noexcept {
    RichTextStyleSet& set = rich.Styles();
    set.Clear();
    auto applied = set.AddDefaults();
    const auto add = [&](Span<const RichTextStyle> styles) noexcept {
        for (usize i = 0; applied && i < styles.Size(); ++i) {
            const auto run = ToRunStyle(styles[i], look.tint);
            applied = run ? set.Set(styles[i].name.View(), run.Value())
                          : Result<void>::Failure(run.Error());
        }
    };
    if (look.sheet != nullptr) {
        add(look.sheet->Styles());
    }

    add(look.styles);
    if (!applied) {
        return applied;
    }

    // 태그가 Default 행 안에 중첩된 것처럼 덮게 한다(기울임과 굵기를 따로 넘긴다). 크기·색과 글꼴의
    // 나머지(에셋·자간·가짜 기울임)는 BaseStyle에 있다. BaseStyle의 typeface는 기울임을 합성한
    // 값이라, 행이 typeface를 덮지 않아도 합성 전 값을 넘긴다(italic을 끈 태그가 곧게 돌아온다).
    RichTextRunStyle baseRun;
    if (const RichTextStyle* row = DefaultRow(look)) {
        const auto run = ToRunStyle(*row, look.tint);
        if (!run) {
            return Result<void>::Failure(run.Error());
        }

        baseRun = run.Value();
        if (!baseRun.typeface) {
            baseRun.typeface = look.font.typeface;
        }

        baseRun.size = {};
        baseRun.color = {};
        baseRun.font = {};
        baseRun.letterSpacing = {};
        baseRun.skew = {};
    }

    rich.SetBaseRun(baseRun);
    rich.ClearDecorators();
    for (usize i = 0; applied && i < look.decorators.Size(); ++i) {
        applied = rich.AddDecorator(look.decorators[i]);
    }

    for (usize i = 0; applied && i < look.classDecorators.Size(); ++i) {
        applied = rich.AddDecorator(look.classDecorators[i]);
    }

    return applied;
}

Result<void> RichTextBlockWidget::Show(const Look& look) const noexcept {
    auto live = CachedElement();
    if (!live) {
        return Result<void>::Success();
    }

    RichText& rich = StaticElementCast<RichText>(*live);
    const auto base = BaseStyle(look);
    if (!base) {
        return Result<void>::Failure(base.Error());
    }

    auto shown = Apply(rich, look);
    if (shown) {
        // 기본 스타일을 넣으며 글자를 다시 만든다.
        shown = rich.SetTextStyle(base.Value());
    }

    if (shown) {
        return shown;
    }

    // RichText는 실패하면 앞 글자와 기본 글꼴을 유지한다. 다음 갱신이 실패한 값을 쓰지 않게 스타일
    // 집합도 되돌린다(글자를 다시 만들지 않으므로 앞 인라인 Widget이 그대로다).
    if (auto restored = Apply(rich, CurrentLook()); !restored) {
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

    const auto font = ToFontStyle(font_, fontSize_);
    if (!font) {
        return Result<SharedPtr<Element>>::Failure(font.Error());
    }

    fontStyle_ = font.Value();
    // 앞 Element가 해제 없이 버려졌으면 그 데코레이터가 남아 있다.
    ReleaseDecorators();
    registry_ = &objects;
    if (auto created = CreateDecorators(objects); !created) {
        return Result<SharedPtr<Element>>::Failure(created.Error());
    }

    shaper_ = tree.Value().Get().Value()->FindTextShaper(objects);
    auto rich = SharedPtr<RichText>::TryMake(allocator_, allocator_, shaper_);
    if (!rich) {
        shaper_.Reset();
        ReleaseDecorators();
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
    const auto base = BaseStyle(look);
    auto ready = base ? element.Initialize(base.Value()) : Result<void>::Failure(base.Error());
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

    if (ready) {
        ready = element.SetRevealedClusters(revealed_);
    }

    if (!ready) {
        shaper_.Reset();
        ReleaseDecorators();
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

Result<void> RichTextBlockWidget::SetRevealedClusters(Optional<usize> count) noexcept {
    if (auto live = CachedElement()) {
        auto shown = StaticElementCast<RichText>(*live).SetRevealedClusters(count);
        if (!shown) {
            return shown;
        }
    }

    revealed_ = count;
    return Result<void>::Success();
}

Optional<usize> RichTextBlockWidget::RevealedClusters() const noexcept {
    return revealed_;
}

usize RichTextBlockWidget::ClusterCount() const noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<RichText>(*live).ClusterCount() : 0;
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

Result<void> RichTextBlockWidget::SetDecoratorClasses(
    Span<const ClassRef<RichTextBlockDecorator>> classes) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<ClassRef<RichTextBlockDecorator>> replacement(allocator_);
    if (auto copied = replacement.TryAppend(classes); !copied) {
        return copied;
    }

    decoratorClasses_ = Move(replacement);
    return Result<void>::Success();
}

Span<const ClassRef<RichTextBlockDecorator>>
RichTextBlockWidget::DecoratorClasses() const noexcept {
    return decoratorClasses_.View();
}

ObjectHandle RichTextBlockWidget::FindDecorator(ObjectRegistry& objects,
                                                TypeId type) const noexcept {
    if (!CachedElement()) {
        return {};
    }

    for (const ObjectHandle instance : decoratorInstances_.View()) {
        auto actual = objects.AcquireType(objects.OwnerAccess(), instance);
        if (actual && actual.Value().IsA(type)) {
            return instance;
        }
    }

    return {};
}

void RichTextBlockWidget::ReleaseElements() noexcept {
    // 인라인 Widget을 해체하는 동안 글자 Element를 붙잡는다. 먼저 놓으면 해체가 다음 프레임으로
    // 미뤄진다(Docs/Design/UiToolkit 21.4절).
    const SharedPtr<Element> element = CachedElement();
    Widget::ReleaseElements();
    shaper_.Reset();
    // 사용자 해체 hook이 돌므로 마지막이다(hook 안에서 다시 붙이면 새 Element를 만든다).
    ReleaseDecorators();
}

Result<void> RichTextBlockWidget::CreateDecorators(ObjectRegistry& objects) noexcept {
    ++decoratorGeneration_;
    const auto access = objects.OwnerAccess();
    Result<void> created = Result<void>::Success();
    for (const ClassRef<RichTextBlockDecorator>& entry : decoratorClasses_) {
        if (entry.IsNull()) {
            continue;
        }

        auto type = objects.AcquireRegisteredType(access, entry.Id());
        const bool abstract = type && HasFlag(type.Value().Schema().flags, TypeFlags::Abstract);
        if (!type || abstract) {
            Log::Warning(LogRichTextBlockWidget, "A rich text decorator class is skipped: {Reason}",
                         abstract ? StringView("the class is abstract")
                                  : StringView(ErrorCodeName(type.Error())));
            continue;
        }

        StringBuilder<> name(objects.ObjectAllocator());
        created = FindFreeChildName(objects, Handle(), RichTextDecoratorName, name);
        if (!created) {
            break;
        }

        auto made =
            objects.NewObject<RichTextBlockDecorator>(access, entry.Id(), Handle(), name.View());
        if (!made) {
            created = Result<void>::Failure(made.Error());
            break;
        }

        const ObjectHandle instance = made.Value().Handle();
        created = objects.AddReference(access, Handle(), decoratorInstances_, instance);
        if (!created) {
            break;
        }

        auto borrowed = objects.ResolveForWrite<RichTextBlockDecorator>(access, instance);
        if (!borrowed) {
            created = Result<void>::Failure(borrowed.Error());
            break;
        }

        auto decorator = borrowed.Value().Get().Value()->CreateDecorator(objects, Handle());
        if (!decorator || !decorator.Value()) {
            created =
                Result<void>::Failure(decorator ? ErrorCode::InvalidArgument : decorator.Error());
            break;
        }

        created = classDecorators_.TryPushBack(Move(decorator.Value()));
        if (!created) {
            break;
        }
    }

    if (!created) {
        ReleaseDecorators();
    }

    return created;
}

void RichTextBlockWidget::ReleaseDecorators() noexcept {
    classDecorators_.Clear();
    // 해체 hook이 이 위젯을 다시 만들면 그쪽이 남은 객체를 먼저 놓고 새 객체를 만든다. 세대가
    // 바뀌었으면 남은 것은 새 화면의 것이다.
    const uint64 generation = decoratorGeneration_;
    while (generation == decoratorGeneration_ && !decoratorInstances_.IsEmpty()) {
        const auto access = registry_->OwnerAccess();
        const ObjectHandle instance = decoratorInstances_.View()[0];
        auto pinned = registry_->TryPin<RichTextBlockDecorator>(access, instance);
        if (auto removed =
                registry_->RemoveReference(access, Handle(), decoratorInstances_, instance);
            !removed) {
            Log::Error(LogRichTextBlockWidget,
                       "A rich text decorator could not be released: {Error}",
                       ErrorCodeName(removed.Error()));
            return;
        }

        if (!pinned) {
            continue;
        }

        if (auto borrowed = registry_->ResolveForWrite<RichTextBlockDecorator>(access, instance)) {
            borrowed.Value().Get().Value()->OnReleased(*registry_);
        }
    }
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
        look.font.size = size;
        if (auto shown = Show(look); !shown) {
            return shown;
        }

        fontSize_ = size;
        fontStyle_.size = size;
        LogNotifyFailure(NotifyChanged<&RichTextBlockWidget::fontSize_>(), "fontSize");
    }

    return Result<void>::Success();
}

Result<void> RichTextBlockWidget::SetFont(const WidgetFont& font) noexcept {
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

    Look look = CurrentLook();
    look.font = style.Value();
    if (auto shown = Show(look); !shown) {
        return shown;
    }

    font_ = Move(copy);
    fontStyle_ = style.Value();
    return Result<void>::Success();
}

const WidgetFont& RichTextBlockWidget::GetFont() const noexcept {
    return font_;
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

} // namespace rocks::ui
