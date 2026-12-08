#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogBreadcrumb{"UiFramework.Breadcrumb"};
constexpr StringView BreadcrumbButtonStyleKey = "BreadcrumbButton";

Brush BreadcrumbIcon(VectorImageKey icon) noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icon;
    brush.imageSize = {BreadcrumbDelimiterSize, BreadcrumbDelimiterSize};
    return brush;
}

} // namespace

Breadcrumb::Breadcrumb(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      buttonStyle_(DefaultBreadcrumbButtonStyle()),
      buttonPadding_(DefaultMetricValue(BreadcrumbButtonPaddingMetric)), crumbs_(allocator) {
}

Breadcrumb::~Breadcrumb() noexcept {
    // 열린 메뉴의 생성기가 이 경로 표시를 raw로 부른다.
    if (overflow_) {
        overflow_->DisconnectMenu();
    }

    for (const Crumb& crumb : crumbs_) {
        crumb.delimiter->DisconnectMenu();
    }
}

Result<SharedPtr<TextLabel>> Breadcrumb::MakeLabel(StringView value, float fontSize) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    Text text = Text::FromValue(value);
    if (!label || !text.IsValid()) {
        return Result<SharedPtr<TextLabel>>::Failure(ErrorCode::OutOfMemory);
    }

    auto shaped = shaper_->Shape(*label.Value(), text, fontSize);
    if (!shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    return label;
}

Result<void> Breadcrumb::Initialize(float fontSize) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(fontSize) || fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    buttonPadding_ = FindMetric(BreadcrumbButtonPaddingMetric);
    // 넘친 앞 조각을 담는 "…" 메뉴다.
    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto overflow = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    if (!icon || !overflow) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = icon.Value()->SetBrush(BreadcrumbIcon(icons::Ellipsis));
    if (ready) {
        ready = overflow.Value()->Construct(
            {.content = icon.Value(),
             .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &Breadcrumb::MakeOverflowMenu),
             .placement = MenuPlacement::Below});
    }

    if (ready) {
        ready = overflow.Value()->SetStyle(buttonStyle_);
    }

    if (ready) {
        ready = TryAddChild(overflow.Value());
    }

    if (!ready) {
        return ready;
    }

    // 앞 구분 표시(UE ShowLeadingDelimiter — 누름은 받지 않는다).
    auto leading = SharedPtr<Image>::TryMake(allocator_, allocator_);
    ready = leading ? leading.Value()->SetBrush(BreadcrumbIcon(icons::ChevronRight))
                    : Result<void>::Failure(leading.Error());
    if (ready) {
        ready = TryAddChild(leading.Value());
    }

    if (!ready) {
        return ready;
    }

    leading_ = leading.Value();
    leading_->SetVisibility(Visibility::Collapsed);
    overflow_ = overflow.Value();
    initialized_ = true;
    return Result<void>::Success();
}

Result<SharedPtr<MenuAnchor>> Breadcrumb::MakeDelimiter(usize index) noexcept {
    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    if (!icon || !anchor) {
        return Result<SharedPtr<MenuAnchor>>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = icon.Value()->SetBrush(BreadcrumbIcon(icons::ChevronRight));
    if (ready) {
        ready = anchor.Value()->Construct(
            {.content = icon.Value(),
             .makeMenu = MenuAnchor::MenuFactory::CreateLambda(
                 [this, index]() noexcept -> Result<SharedPtr<Element>> {
                     return menu_.IsBound()
                                ? menu_.Execute(index)
                                : Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
                 }),
             .placement = MenuPlacement::Below});
    }

    if (ready) {
        ready = anchor.Value()->SetStyle(buttonStyle_);
    }

    if (!ready) {
        return Result<SharedPtr<MenuAnchor>>::Failure(ready.Error());
    }

    // 구분 화살표는 Tab 정지가 아니다(누르기로만 메뉴를 연다 — 26.7절).
    anchor.Value()->SetFocusable(false);
    return anchor;
}

Result<void> Breadcrumb::PushCrumb(StringView text, uint64 data) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize index = crumbs_.Size();
    Crumb crumb(allocator_);
    auto label = MakeLabel(text, fontSize_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto delimiter = MakeDelimiter(index);
    if (!label || !button || !delimiter || !crumb.text.TryAssign(text)) {
        return Result<void>::Failure(!delimiter ? delimiter.Error() : ErrorCode::OutOfMemory);
    }

    auto ready = button.Value()->Construct({.content = label.Value(),
                                            .style = buttonStyle_,
                                            .contentPadding = buttonPadding_,
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center,
                                            .onClicked = Delegate<void()>::CreateLambda(
                                                [this, index]() noexcept { ClickCrumb(index); })});
    if (ready) {
        ready = crumbs_.TryEnsureCapacity(crumbs_.Size() + 1);
    }

    if (ready) {
        ready = TryAddChild(button.Value());
    }

    if (ready) {
        ready = TryAddChild(delimiter.Value());
        if (!ready) {
            (void)RemoveChild(*button.Value());
        }
    }

    if (!ready) {
        return ready;
    }

    crumb.data = data;
    crumb.button = button.Value();
    crumb.delimiter = delimiter.Value();
    (void)crumbs_.TryPushBack(Move(crumb));
    RefreshDelimiters();
    InvalidateLayout();
    return Result<void>::Success();
}

Optional<uint64> Breadcrumb::PopCrumb() noexcept {
    if (crumbs_.IsEmpty()) {
        return {};
    }

    Crumb& last = crumbs_[crumbs_.Size() - 1];
    const uint64 data = last.data;
    last.delimiter->DisconnectMenu();
    (void)RemoveChild(*last.button);
    (void)RemoveChild(*last.delimiter);
    (void)crumbs_.TryRemoveAt(crumbs_.Size() - 1);
    RefreshDelimiters();
    InvalidateLayout();
    return data;
}

void Breadcrumb::ClearCrumbs() noexcept {
    while (PopCrumb()) {
    }
}

usize Breadcrumb::CrumbCount() const noexcept {
    return crumbs_.Size();
}

StringView Breadcrumb::CrumbText(usize index) const noexcept {
    return index < crumbs_.Size() ? crumbs_[index].text.View() : StringView{};
}

uint64 Breadcrumb::CrumbData(usize index) const noexcept {
    return index < crumbs_.Size() ? crumbs_[index].data : 0;
}

void Breadcrumb::SetPersistent(bool persistent) noexcept {
    persistent_ = persistent;
}

void Breadcrumb::SetShowLeadingDelimiter(bool show) noexcept {
    if (leadingDelimiter_ != show) {
        leadingDelimiter_ = show;
        if (leading_) {
            leading_->SetVisibility(show ? Visibility::HitTestInvisible : Visibility::Collapsed);
        }

        InvalidateLayout();
    }
}

void Breadcrumb::SetOnCrumbClicked(Delegate<void(uint64)>&& callback) noexcept {
    clicked_ = Move(callback);
}

void Breadcrumb::SetCrumbMenu(CrumbMenu&& factory) noexcept {
    menu_ = Move(factory);
    RefreshDelimiters();
}

void Breadcrumb::RefreshDelimiters() noexcept {
    // 메뉴가 없으면 화살표는 누름을 받지 않는다. 마지막 조각 뒤 화살표는 메뉴가 있을 때만 보인다.
    for (usize i = 0; i < crumbs_.Size(); ++i) {
        MenuAnchor& delimiter = *crumbs_[i].delimiter;
        const bool last = i + 1 == crumbs_.Size();
        if (last && !menu_.IsBound()) {
            delimiter.SetVisibility(Visibility::Collapsed);
        } else {
            delimiter.SetVisibility(menu_.IsBound() ? Visibility::Visible
                                                    : Visibility::HitTestInvisible);
        }
    }
}

void Breadcrumb::ClickCrumb(usize index) noexcept {
    if (index >= crumbs_.Size()) {
        return;
    }

    // 콜백이 경로를 다시 짤 수 있어 값을 먼저 꺼낸다. 영구가 아니면 그 뒤 조각을 버린다(UE).
    const uint64 data = crumbs_[index].data;
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!persistent_) {
        while (crumbs_.Size() > index + 1) {
            (void)PopCrumb();
        }
    }

    clicked_.ExecuteIfBound(data);
}

usize Breadcrumb::CollapsedCount() const noexcept {
    return collapsed_;
}

Button* Breadcrumb::CrumbButton(usize index) const noexcept {
    return index < crumbs_.Size() ? crumbs_[index].button.Get() : nullptr;
}

MenuAnchor* Breadcrumb::DelimiterButton(usize index) const noexcept {
    return index < crumbs_.Size() ? crumbs_[index].delimiter.Get() : nullptr;
}

Result<SharedPtr<Element>> Breadcrumb::MakeOverflowMenu() noexcept {
    Application* app = Application::Find(*this);
    if (!app || collapsed_ == 0) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *overflow_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), overflow_.Get());
    for (usize i = 0; i < collapsed_; ++i) {
        menu.AddEntry(
            Text::FromValue(crumbs_[i].text.View()),
            {.execute = Delegate<void()>::CreateLambda([this, i]() noexcept { ClickCrumb(i); })});
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

void Breadcrumb::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const ButtonStyle* style = host.FindStyle<ButtonStyle>(BreadcrumbButtonStyleKey);
    const ButtonStyle& next = style ? *style : DefaultBreadcrumbButtonStyle();
    const Vec4 padding = host.Metric(BreadcrumbButtonPaddingMetric);
    if (next == buttonStyle_ && padding == buttonPadding_) {
        return;
    }

    Result<void> applied = Result<void>::Success();
    if (!(next == buttonStyle_)) {
        buttonStyle_ = next;
        if (overflow_) {
            (void)overflow_->SetStyle(buttonStyle_);
        }

        for (const Crumb& crumb : crumbs_) {
            (void)crumb.button->SetStyle(buttonStyle_);
            (void)crumb.delimiter->SetStyle(buttonStyle_);
        }
    }

    if (padding != buttonPadding_) {
        for (usize i = 0; applied && i < crumbs_.Size(); ++i) {
            applied = crumbs_[i].button->SetContentPadding(padding);
        }

        // 다 넣었을 때만 기억한다(실패하면 다음 revision에 다시 시도한다).
        if (applied) {
            buttonPadding_ = padding;
        }
    }

    if (!applied) {
        Log::Warning(LogBreadcrumb, "The breadcrumb theme padding could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }

    InvalidateLayout();
}

Vec2 Breadcrumb::ComputeDesiredSize(float) const noexcept {
    Vec2 desired{leadingDelimiter_ ? BreadcrumbDelimiterSize : 0.0f, BreadcrumbDelimiterSize};
    for (const Crumb& crumb : crumbs_) {
        const Vec2 button = crumb.button->GetDesiredSize();
        desired.x += button.x;
        desired.y = math::Max(desired.y, button.y);
        if (crumb.delimiter->GetVisibility() != Visibility::Collapsed) {
            desired.x += BreadcrumbDelimiterSize;
        }
    }

    return desired;
}

Result<void> Breadcrumb::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float height = geometry.size.y;
    const auto place = [&](Element& child, float x, float width) noexcept {
        return child.ArrangeIfNeeded(
            geometry.MakeChild({width, height}, {1, 0, 0, 1, x, 0}, {}, {}));
    };
    const auto widthOf = [&](usize i) noexcept {
        float width = crumbs_[i].button->GetDesiredSize().x;
        if (crumbs_[i].delimiter->GetVisibility() != Visibility::Collapsed) {
            width += BreadcrumbDelimiterSize;
        }

        return width;
    };
    // 넘치면 앞 조각부터 접는다(마지막 조각은 늘 남긴다). "…"와 그 뒤 화살표 폭을 더 쓴다.
    float total = leadingDelimiter_ ? BreadcrumbDelimiterSize : 0.0f;
    for (usize i = 0; i < crumbs_.Size(); ++i) {
        total += widthOf(i);
    }

    const float overflowWidth = overflow_->GetDesiredSize().x + BreadcrumbDelimiterSize;
    collapsed_ = 0;
    if (total > geometry.size.x) {
        total += overflowWidth;
        while (collapsed_ + 1 < crumbs_.Size() && total > geometry.size.x) {
            total -= widthOf(collapsed_);
            ++collapsed_;
        }
    }

    float x = 0.0f;
    Result<void> arranged = Result<void>::Success();
    if (leadingDelimiter_) {
        arranged = place(*leading_, x, BreadcrumbDelimiterSize);
        x += BreadcrumbDelimiterSize;
    }

    // 크기 0으로 놓인 부품("…"·접힌 조각)은 초점도 받지 않는다(Tab이 보이지 않는 단추에 가지
    // 않는다 — 26.7절). 보이기를 바꾸면 원하는 크기가 바뀌어 접기가 흔들리므로 초점만 끈다.
    // 폭 0 자리의 글자·아이콘이 넘쳐 그려지지 않게 그 부품만 자른다(보이는 부품은 자르지 않는다 —
    // 초점 외곽선이 잘리지 않게).
    overflow_->SetFocusable(collapsed_ > 0);
    overflow_->SetClipToBounds(collapsed_ == 0);
    for (usize i = 0; i < crumbs_.Size(); ++i) {
        const bool shown = i >= collapsed_;
        crumbs_[i].button->SetFocusable(shown);
        crumbs_[i].button->SetClipToBounds(!shown);
        crumbs_[i].delimiter->SetClipToBounds(!shown);
    }

    if (arranged && collapsed_ > 0) {
        arranged = place(*overflow_, x, overflow_->GetDesiredSize().x);
        x += overflowWidth;
    } else if (arranged) {
        // 접히지 않으면 "…"는 크기 0이다(그리지도 누르지도 않는다).
        arranged = place(*overflow_, x, 0.0f);
    }

    for (usize i = 0; arranged && i < crumbs_.Size(); ++i) {
        Crumb& crumb = crumbs_[i];
        if (i < collapsed_) {
            arranged = place(*crumb.button, x, 0.0f);
            if (arranged) {
                arranged = place(*crumb.delimiter, x, 0.0f);
            }

            continue;
        }

        const float button = crumb.button->GetDesiredSize().x;
        arranged = place(*crumb.button, x, button);
        x += button;
        if (arranged && crumb.delimiter->GetVisibility() != Visibility::Collapsed) {
            arranged = place(*crumb.delimiter, x, BreadcrumbDelimiterSize);
            x += BreadcrumbDelimiterSize;
        }
    }

    if (!arranged) {
        Log::Warning(LogBreadcrumb, "The breadcrumb could not be arranged: {Error}",
                     ErrorCodeName(arranged.Error()));
    }

    return arranged;
}

} // namespace rocks::ui
