#include <UiFramework/Notifications/NotificationItem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogNotification{"UiFramework.Notification"};

// 배치 값이다(UE SNotificationItemImpl::ConstructInternals·SNotificationBackground — 41.2절).
// 바탕 여백·반경·칸 사이 간격은 테마 키("Notification.*" — Docs/Design/UiToolkit 42.7절 UWS2b)다.
constexpr float NotificationOutlineWidth = 1.0f;
constexpr Vec2 NotificationIconSize{32.0f, 32.0f};
// throbber는 아이콘을 둘러싼 40×40 고리다(UE NotificationList.Throbber 40×40).
constexpr Vec2 NotificationThrobberSize{40.0f, 40.0f};
// throbber가 있을 때 아이콘 칸이 왼쪽으로 나가는 길이다(UE GetIconPadding −6).
constexpr float NotificationThrobberOverhang = 6.0f;
constexpr Vec2 NotificationCopyIconSize{16.0f, 16.0f};
// 줄바꿈 폭은 폭 지정에서 이만큼 뺀다(UE WrapTextAt — 알고리즘 값이라 남긴다).
constexpr float NotificationWrapMargin = 50.0f;
constexpr float NotificationTextFontSize = 12.0f;
// 워터마크다: 크기 = clamp(높이 × 2.5, 130, 220), 자리 (4, 4), 안쪽 2 잘라내기, 색 Notifications
// × 1.15.
constexpr float NotificationWatermarkScale = 2.5f;
constexpr float NotificationWatermarkMin = 130.0f;
constexpr float NotificationWatermarkMax = 220.0f;
constexpr Vec2 NotificationWatermarkOffset{4.0f, 4.0f};
constexpr float NotificationWatermarkInset = 2.0f;
constexpr float NotificationWatermarkTint = 1.15f;

constexpr LinearColor NotificationSuccessGlow{0, 1, 0, 1};
constexpr LinearColor NotificationFailGlow{1, 0, 0, 1};

float NotificationProgress(double time, double start, double duration) noexcept {
    if (duration <= 0) {
        return time >= start ? 1.0f : 0.0f;
    }

    return static_cast<float>(math::Clamp((time - start) / duration, 0.0, 1.0));
}

// UE ECurveEaseFunction::QuadOut이다.
float NotificationQuadOut(float t) noexcept {
    return 1.0f - (1.0f - t) * (1.0f - t);
}

bool IsValidNotificationSeconds(float seconds) noexcept {
    return math::IsFinite(seconds) && seconds >= 0;
}

} // namespace

NotificationItem::NotificationItem(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                   Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      buttons_(allocator) {
    // 창이 알림보다 좁으면 칸 밖의 내용은 잘린다(UE SNotificationBackground ClipToBounds).
    SetClipToBounds(true);
}

NotificationItem::~NotificationItem() noexcept = default;

Result<void> NotificationItem::Construct(NotificationInfo&& info) noexcept {
    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!IsValidNotificationSeconds(info.fadeInDuration) ||
        !IsValidNotificationSeconds(info.fadeOutDuration) ||
        !IsValidNotificationSeconds(info.expireDuration) || !math::IsFinite(info.widthOverride) ||
        info.widthOverride < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fadeInDuration_ = info.fadeInDuration;
    fadeOutDuration_ = info.fadeOutDuration;
    expireDuration_ = info.expireDuration;
    useThrobber_ = info.useThrobber;
    useSuccessFailIcons_ = info.useSuccessFailIcons;
    widthOverride_ = info.widthOverride;
    wrapWidth_ = info.widthOverride > NotificationWrapMargin
                     ? info.widthOverride - NotificationWrapMargin
                     : 0;
    baseImage_ = info.image.IsNull() ? icons::RocksLogo : info.image;
    auto content = BuildContent(info);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    if (auto added = TryAddChild(content.Value()); !added) {
        return added;
    }

    content_ = content.Value();
    ApplyState();
    return Result<void>::Success();
}

Result<SharedPtr<TextLabel>> NotificationItem::MakeLabel(const Text& text, bool bold, bool wrap,
                                                         Text* kept) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return Result<SharedPtr<TextLabel>>::Failure(label.Error());
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    if (auto shaped = ShapeLabel(*label.Value(), text, bold, wrap, kept); !shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    return Result<SharedPtr<TextLabel>>::Success(label.Value());
}

Result<void> NotificationItem::ShapeLabel(TextLabel& label, const Text& text, bool bold, bool wrap,
                                          Text* kept) noexcept {
    // 글자는 굵게 12(UE NotificationList.FontBold), 그 밖은 보통 글자다(NotificationList.
    // WidgetText). 묶인 레이블이라 언어가 바뀌면 다시 푼다(Docs/Design/Localization 9.2b절
    // LZ2b4a). 빈 문구는 빈 글자로 묶는다(줄 높이는 글꼴이 준다).
    const FontStyle font{bold ? Typeface::Bold : Typeface::Regular,
                         bold ? NotificationTextFontSize : NormalFontSize};
    auto shaped = label.BindText(BlankIfEmpty(text), shaper_, font);
    if (!shaped) {
        return shaped;
    }

    // 남긴 문구는 레이블이 보이는 문구와 같다(줄바꿈이 실패해도 묶음은 바뀌었다).
    if (kept) {
        *kept = text.IsEmpty() ? Text() : text.Clone();
    }

    // 글자·보조 글자는 widthOverride − 50에서 줄바꿈한다(UE WrapTextAt).
    return wrap && wrapWidth_ > 0 ? label.SetWrapping(wrapWidth_, text::TextAlignment::Left)
                                  : Result<void>::Success();
}

Result<SharedPtr<Element>> NotificationItem::BuildContent(NotificationInfo& info) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto icons = SharedPtr<Overlay>::TryMake(allocator_, allocator_);
    auto throbber = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto iconHolder = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto titleRow = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto buttonRow = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto width = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    if (!row || !icons || !throbber || !icon || !iconHolder || !column || !titleRow || !buttonRow ||
        !width) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto title = MakeLabel(info.text, true, true, &textValue_);
    auto sub = title ? MakeLabel(info.subText, false, true, &subTextValue_)
                     : Result<SharedPtr<TextLabel>>::Failure(title.Error());
    if (!sub) {
        return Result<SharedPtr<Element>>::Failure(sub.Error());
    }

    text_ = title.Value();
    subText_ = sub.Value();
    if (subTextValue_.IsEmpty()) {
        subText_->SetVisibility(Visibility::Collapsed);
    }

    // 아이콘 칸: throbber 고리(40) 가운데에 상태·기본 아이콘(32)을 겹친다(UE SOverlay — 가운데
    // 정렬, 위 정렬 칸). throbber가 없으면 칸도 32다(ApplyState가 여백을 맞춘다).
    throbber.Value()->SetDesiredSize(NotificationThrobberSize);
    icon.Value()->SetDesiredSize(NotificationIconSize);
    throbber.Value()->SetVisibility(Visibility::Collapsed);
    auto built = throbber.Value()->SetStyleBrush(
        StyleBrush::SvgForeground(icons::Throbber, NotificationThrobberSize));
    // 여백 틀은 투명 바탕이다(Frame 기본 바탕은 흰색).
    if (built) {
        built = iconHolder.Value()->SetStyleBrush(StyleBrush::None());
    }

    if (built) {
        built = iconHolder.Value()->TryAddChild(icon.Value());
    }

    if (built) {
        built = icons.Value()->TryAddSlot(throbber.Value(), 0);
    }

    if (built) {
        built = icons.Value()->TryAddSlot(iconHolder.Value(), 1);
    }

    // 글자 줄(+복사 단추 — UE "Copy to Clipboard").
    if (built) {
        built = titleRow.Value()->TryAddSlot(text_, {.rule = StackSizeRule::Fill});
    }

    if (built && info.useCopyToClipboard) {
        auto copy = SharedPtr<Button>::TryMake(allocator_, allocator_);
        auto glyph = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!copy || !glyph) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        glyph.Value()->SetDesiredSize(NotificationCopyIconSize);
        glyph.Value()->SetVisibility(Visibility::HitTestInvisible);
        built = glyph.Value()->SetStyleBrush(
            StyleBrush::SvgForeground(icons::Copy, NotificationCopyIconSize));
        if (built) {
            built = copy.Value()->Construct(
                {.content = glyph.Value(),
                 .style = FindStyle<ButtonStyle>(SimpleButtonStyleName, SimpleButtonStyle()),
                 .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                     if (auto copied = CopyToClipboard(); !copied) {
                         Log::Warning(LogNotification,
                                      "The notification text could not be copied: {Error}",
                                      ErrorCodeName(copied.Error()));
                     }
                 })});
        }

        if (built) {
            built = SetTextToolTip(
                *copy.Value(), allocator_, shaper_,
                Loc("UiFramework.Notification.CopyToClipboard", "Copy to Clipboard"));
        }

        if (built) {
            built =
                titleRow.Value()->TryAddSlot(copy.Value(), {.alignment = StackAlignment::Start});
        }

        copy_ = copy.Value();
    }

    if (built) {
        built = column.Value()->TryAddSlot(titleRow.Value(), {});
    }

    if (built) {
        built = column.Value()->TryAddSlot(
            subText_, {.before = spacing_.rowGap, .after = spacing_.rowBottom});
    }

    // 하이퍼링크(콜백이 있을 때만 보인다 — 기본 글자 "Show Log", 툴팁은 같은 글자).
    if (built) {
        auto link = SharedPtr<Hyperlink>::TryMake(allocator_, allocator_, shaper_);
        Text shown = info.hyperlinkText.IsEmpty()
                         ? Text(Loc("UiFramework.Notification.ShowLog", "Show Log"))
                         : info.hyperlinkText.Clone();
        built = link ? Result<void>::Success() : Result<void>::Failure(link.Error());
        hyperlinkAction_ = Move(info.onHyperlink);
        if (built) {
            built = link.Value()->Initialize(
                {.text = shown.Clone(),
                 .onNavigate = Delegate<void()>::CreateLambda(
                     [this]() noexcept { hyperlinkAction_.ExecuteIfBound(); })});
        }

        if (built) {
            built = SetTextToolTip(*link.Value(), allocator_, shaper_, shown);
        }

        if (built) {
            hyperlink_ = link.Value();
            hyperlink_->SetVisibility(hyperlinkAction_.IsBound() ? Visibility::Visible
                                                                 : Visibility::Collapsed);
            built = column.Value()->TryAddSlot(hyperlink_, {.before = spacing_.rowGap,
                                                            .after = spacing_.rowBottom,
                                                            .alignment = StackAlignment::Start});
        }
    }

    // 체크 상자(콜백이 있을 때만 — UE GetCheckBoxVisibility, 툴팁은 글자).
    if (built && info.onCheckBoxChanged.IsBound()) {
        auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
        Text checkText;
        auto label = MakeLabel(info.checkBoxText, false, false, &checkText);
        if (!check || !label) {
            return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : check.Error());
        }

        built = check.Value()->TryAddChild(label.Value());
        if (built) {
            built = check.Value()->SetState(info.checkBoxState);
        }

        if (built && !checkText.IsEmpty()) {
            built = SetTextToolTip(*check.Value(), allocator_, shaper_, checkText);
        }

        if (built) {
            check.Value()->SetOnChanged(Move(info.onCheckBoxChanged));
            built = column.Value()->TryAddSlot(check.Value(), {.before = spacing_.rowGap,
                                                               .after = spacing_.rowBottom,
                                                               .alignment = StackAlignment::Start});
        }

        checkBox_ = check.Value();
    }

    // 단추 줄(오른쪽 정렬, 단추마다 오른쪽 4 — 단추가 없어도 위 5짜리 빈 줄이다, UE와 같다).
    for (usize i = 0; built && i < info.buttons.Size(); ++i) {
        NotificationButtonInfo& source = info.buttons[i];
        auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
        auto label = MakeLabel(source.text, false, false);
        if (!button || !label) {
            return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : button.Error());
        }

        const Text& tipText = source.toolTip.IsEmpty() ? source.text : source.toolTip;
        built = button.Value()->Construct(
            {.content = label.Value(), .onClicked = Move(source.onClicked)});
        if (built && !tipText.IsEmpty()) {
            built = SetTextToolTip(*button.Value(), allocator_, shaper_, tipText);
        }

        if (built) {
            built = buttonRow.Value()->TryAddSlot(button.Value(), {.after = spacing_.buttonGap});
        }

        if (built) {
            built = buttons_.TryPushBack({.button = button.Value(),
                                          .visibleIn = source.visibleIn,
                                          .isVisible = Move(source.isVisible),
                                          .isEnabled = Move(source.isEnabled)});
        }
    }

    if (built) {
        built = column.Value()->TryAddSlot(
            buttonRow.Value(), {.before = spacing_.buttonRowGap, .alignment = StackAlignment::End});
    }

    if (built) {
        built = row.Value()->TryAddSlot(icons.Value(), {.alignment = StackAlignment::Start});
    }

    if (built) {
        built = row.Value()->TryAddSlot(column.Value(),
                                        {.rule = StackSizeRule::Fill, .before = ColumnGap()});
    }

    if (built && widthOverride_ > 0) {
        built = width.Value()->SetWidthOverride(widthOverride_);
    }

    if (built) {
        built = width.Value()->TryAddChild(row.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    throbber_ = throbber.Value();
    iconArea_ = icons.Value();
    iconHolder_ = iconHolder.Value();
    icon_ = icon.Value();
    row_ = row.Value().Get();
    column_ = column.Value().Get();
    buttonRow_ = buttonRow.Value().Get();
    return Result<SharedPtr<Element>>::Success(width.Value());
}

Result<void> NotificationItem::CopyToClipboard() noexcept {
    if (!platform_.writeClipboardText) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 글자와 보조 글자를 그 창의 언어로 풀어 줄바꿈으로 잇는다(UE OnCopyTextToClipboard). 해석
    // 실패는 ResolveDisplayText가 Error 로그를 남기고 원문 패턴을 담는다 — 화면 레이블과 같은
    // 글자로 복사한다(메모리 부족만 돌려준다 — 접근성 글자와 같은 규칙).
    String copied(allocator_);
    auto built =
        textValue_.IsEmpty() ? Result<void>::Success() : ResolveDisplayText(textValue_, copied);
    if (!built && built.Error() != ErrorCode::OutOfMemory) {
        built = Result<void>::Success();
    }

    if (built && !subTextValue_.IsEmpty()) {
        String sub(allocator_);
        built = ResolveDisplayText(subTextValue_, sub);
        if (!built && built.Error() != ErrorCode::OutOfMemory) {
            built = Result<void>::Success();
        }

        if (built) {
            built = copied.TryAppend("\n");
        }

        if (built) {
            built = copied.TryAppend(sub.View());
        }
    }

    if (!built) {
        return built;
    }

    return platform_.writeClipboardText(copied.View());
}

Result<void> NotificationItem::SetText(const Text& text) noexcept {
    if (!text_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shaped = ShapeLabel(*text_, text, true, true, &textValue_);
    InvalidateLayout();
    return shaped;
}

Result<void> NotificationItem::SetSubText(const Text& text) noexcept {
    if (!subText_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shaped = ShapeLabel(*subText_, text, false, true, &subTextValue_);
    if (shaped) {
        subText_->SetVisibility(subTextValue_.IsEmpty() ? Visibility::Collapsed
                                                        : Visibility::HitTestInvisible);
    }

    InvalidateLayout();
    return shaped;
}

Result<void> NotificationItem::SetHyperlink(Delegate<void()>&& onHyperlink,
                                            const Text& text) noexcept {
    if (!hyperlink_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!text.IsEmpty()) {
        // 툴팁을 달지 못하면 글자도 앞 문구로 되돌린다(글자와 툴팁이 어긋나지 않게).
        const Text previous = hyperlink_->DefaultAccessibleText();
        auto changed = hyperlink_->SetText(text);
        if (changed) {
            changed = SetTextToolTip(*hyperlink_, allocator_, shaper_, text);
            if (!changed && !previous.IsEmpty()) {
                (void)hyperlink_->SetText(previous);
            }
        }

        if (!changed) {
            return changed;
        }
    }

    hyperlinkAction_ = Move(onHyperlink);
    hyperlink_->SetVisibility(hyperlinkAction_.IsBound() ? Visibility::Visible
                                                         : Visibility::Collapsed);
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> NotificationItem::SetExpireDuration(float seconds) noexcept {
    if (!IsValidNotificationSeconds(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    expireDuration_ = seconds;
    return Result<void>::Success();
}

Result<void> NotificationItem::SetFadeInDuration(float seconds) noexcept {
    if (!IsValidNotificationSeconds(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fadeInDuration_ = seconds;
    return Result<void>::Success();
}

Result<void> NotificationItem::SetFadeOutDuration(float seconds) noexcept {
    if (!IsValidNotificationSeconds(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fadeOutDuration_ = seconds;
    return Result<void>::Success();
}

NotificationCompletionState NotificationItem::GetCompletionState() const noexcept {
    return state_;
}

void NotificationItem::SetCompletionState(NotificationCompletionState state) noexcept {
    state_ = state;
    // Success·Fail은 0.75초 glow다(UE SetCompletionState — 나타남 glow를 영구히 대신한다).
    if (state == NotificationCompletionState::Success ||
        state == NotificationCompletionState::Fail) {
        glowing_ = true;
        introGlowReplaced_ = true;
        glowTime_ = 0;
    }

    ApplyState();
    UpdateTicking();
}

void NotificationItem::RefreshButtons() noexcept {
    // 단추 보임·사용 가능(UE GetButtonVisibility·IsButtonEnabled).
    for (ButtonEntry& entry : buttons_) {
        const bool visible = entry.isVisible.IsBound() ? entry.isVisible.Execute(state_)
                             : entry.visibleIn         ? *entry.visibleIn == state_
                                                       : true;
        const Visibility next = visible ? Visibility::Visible : Visibility::Collapsed;
        if (entry.button->GetVisibility() != next) {
            entry.button->SetVisibility(next);
            InvalidateLayout();
        }

        entry.button->SetEnabled(!entry.isEnabled.IsBound() || entry.isEnabled.Execute(state_));
    }
}

bool NotificationItem::IsSpinning() const noexcept {
    return useThrobber_ && state_ == NotificationCompletionState::Pending;
}

float NotificationItem::ColumnGap() const noexcept {
    const float overhang = IsSpinning() ? NotificationThrobberOverhang : 0.0f;
    return math::Max(0.0f, spacing_.columnGap - overhang);
}

void NotificationItem::ApplyState() noexcept {
    if (icon_) {
        StyleBrush brush = StyleBrush::SvgForeground(baseImage_, NotificationIconSize);
        if (useSuccessFailIcons_ && state_ == NotificationCompletionState::Success) {
            brush = StyleBrush::Svg(icons::Success, NotificationIconSize, ThemeSlot::AccentGreen);
        } else if (useSuccessFailIcons_ && state_ == NotificationCompletionState::Fail) {
            brush = StyleBrush::Svg(icons::Error, NotificationIconSize, ThemeSlot::AccentRed);
        }

        if (auto set = icon_->SetStyleBrush(brush); !set) {
            Log::Warning(LogNotification, "The notification icon could not change: {Error}",
                         ErrorCodeName(set.Error()));
        }
    }

    if (throbber_) {
        const bool spinning = IsSpinning();
        throbber_->SetVisibility(spinning ? Visibility::HitTestInvisible : Visibility::Collapsed);
        const Vec2 inset =
            spinning ? (NotificationThrobberSize - NotificationIconSize) * 0.5f : Vec2{};
        const float shift = spinning ? -NotificationThrobberOverhang : 0.0f;
        auto placed = iconHolder_->SetPadding({inset.x, inset.y, inset.x, inset.y});
        if (placed) {
            placed = iconArea_->SetRenderTransform({1, 0, 0, 1, shift, 0}, {0.5f, 0.5f});
        }

        if (placed) {
            placed = row_->SetSlotBefore(*column_, ColumnGap());
        }

        if (!placed) {
            Log::Warning(LogNotification, "The notification icon area could not change: {Error}",
                         ErrorCodeName(placed.Error()));
        }
    }

    RefreshButtons();
    InvalidateLayout();
    InvalidatePaint();
}

SharedPtr<Element> NotificationItem::Self() const noexcept {
    return owner_ ? owner_->FindChild(this) : SharedPtr<Element>{};
}

void NotificationItem::FadeIn(NotificationList& owner) noexcept {
    owner_ = &owner;
    shown_ = true;
    introTime_ = 0;
    throbberTime_ = 0;
    fadingOut_ = false;
    Step(0);
    if (!finished_) {
        UpdateTicking();
    }
}

void NotificationItem::Detach() noexcept {
    owner_ = nullptr;
    timer_.Reset();
}

void NotificationItem::ExpireAndFadeout() noexcept {
    autoExpire_ = true;
    UpdateTicking();
}

void NotificationItem::Fadeout() noexcept {
    // 사라짐이 이 호출 안에서 끝나면(fadeOut 0) 목록이 마지막 참조를 놓을 수 있다 — 끝까지 쥔다.
    const SharedPtr<Element> keep = Self();
    // 사라짐을 처음부터 다시 시작한다(UE: 새 FadeAnimation을 PlayReverse).
    fadingOut_ = true;
    fadeTime_ = 0;
    Step(0);
    if (!finished_) {
        UpdateTicking();
    }
}

void NotificationItem::Pulse(LinearColor color) noexcept {
    pulseColor_ = color;
    glowing_ = true;
    introGlowReplaced_ = true;
    glowTime_ = 0;
    InvalidatePaint();
    UpdateTicking();
}

void NotificationItem::SetOnFadedOut(Delegate<void()>&& callback) noexcept {
    fadedOut_ = Move(callback);
}

float NotificationItem::Opacity() const noexcept {
    if (!shown_) {
        return 0.0f;
    }

    // 자리가 다 열린 뒤에 보이기 시작한다. 여는 동안에는 상자가 내용보다 작아 글자가 잘린다.
    const double open = OpenDuration();
    const float intro =
        NotificationProgress(introTime_, open, static_cast<double>(fadeInDuration_) - open);
    // 나타나는 중에 사라지기 시작해도 튀지 않게 곱한다.
    return fadingOut_ ? intro * (1.0f - NotificationProgress(fadeTime_, 0, fadeOutDuration_))
                      : intro;
}

float NotificationItem::OpenRatio() const noexcept {
    return shown_ ? NotificationProgress(introTime_, 0, OpenDuration()) : 0.0f;
}

double NotificationItem::OpenDuration() const noexcept {
    return math::Min(NotificationIntroOpenDuration, fadeInDuration_);
}

float NotificationItem::GlowAlpha() const noexcept {
    // UE GetGlowColor: 1 − 곡선 값이고, 곡선이 시작 전(알파 1)이면 0이다. 완료 상태·Pulse glow가
    // 한 번 시작되면 나타남 곡선으로 돌아가지 않는다(UE GlowCurve 핸들 교체).
    float lerp = 1.0f;
    if (glowing_) {
        lerp = NotificationProgress(glowTime_, 0, NotificationGlowDuration);
    } else if (!introGlowReplaced_) {
        lerp = NotificationQuadOut(NotificationProgress(introTime_, NotificationIntroGlowStart,
                                                        NotificationIntroGlowDuration));
    }

    const float alpha = 1.0f - lerp;
    return alpha >= 1.0f ? 0.0f : alpha;
}

LinearColor NotificationItem::GlowColor() const noexcept {
    switch (state_) {
    case NotificationCompletionState::Success:
        return NotificationSuccessGlow;
    case NotificationCompletionState::Fail:
        return NotificationFailGlow;
    case NotificationCompletionState::None:
    case NotificationCompletionState::Pending:
        break;
    }

    return pulseColor_;
}

bool NotificationItem::IsFadingOut() const noexcept {
    return fadingOut_;
}

bool NotificationItem::IsTicking() const noexcept {
    return static_cast<bool>(timer_);
}

float NotificationItem::ThrobberAngle() const noexcept {
    return static_cast<float>(math::TwoPi<double> * throbberTime_ / NotificationThrobberPeriod);
}

Button* NotificationItem::ButtonAt(usize index) const noexcept {
    return index < buttons_.Size() ? buttons_[index].button.Get() : nullptr;
}

Hyperlink* NotificationItem::HyperlinkElement() const noexcept {
    return hyperlink_.Get();
}

CheckBox* NotificationItem::CheckBoxElement() const noexcept {
    return checkBox_.Get();
}

Button* NotificationItem::CopyButton() const noexcept {
    return copy_.Get();
}

Frame* NotificationItem::IconElement() const noexcept {
    return icon_.Get();
}

Frame* NotificationItem::ThrobberElement() const noexcept {
    return throbber_.Get();
}

TextLabel* NotificationItem::TextElement() const noexcept {
    return text_.Get();
}

TextLabel* NotificationItem::SubTextLabel() const noexcept {
    return subText_.Get();
}

bool NotificationItem::NeedsTicking() const noexcept {
    if (!shown_ || finished_) {
        return false;
    }

    const double introEnd =
        math::Max(static_cast<double>(fadeInDuration_),
                  static_cast<double>(NotificationIntroGlowStart + NotificationIntroGlowDuration));
    return introTime_ < introEnd || fadingOut_ || autoExpire_ || glowing_ ||
           (useThrobber_ && state_ == NotificationCompletionState::Pending);
}

void NotificationItem::FinishIntro() noexcept {
    if (!shown_ || finished_) {
        return;
    }

    const double introEnd =
        math::Max(static_cast<double>(fadeInDuration_),
                  static_cast<double>(NotificationIntroGlowStart + NotificationIntroGlowDuration));
    if (introTime_ < introEnd) {
        Step(introEnd - introTime_);
    }
}

void NotificationItem::UpdateTicking() noexcept {
    if (!NeedsTicking()) {
        // 콜백 안에서 자기 타이머를 놓아도 된다(Application AdvanceTimers가 도는 동안 타이머를
        // 강하게 쥔다 — UiTimer.cpp).
        timer_.Reset();
        return;
    }

    if (timer_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Self();
    if (!app || !self) {
        Log::Warning(LogNotification,
                     "A notification cannot animate: it is not in a window with an Application");
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double delta) noexcept { Step(delta); }));
    if (!timer) {
        Log::Warning(LogNotification, "A notification timer could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = timer.Value();
}

void NotificationItem::Step(double delta) noexcept {
    if (!shown_ || finished_) {
        return;
    }

    const double step = delta > 0 ? delta : 0;
    // 자리를 여는 동안만 다시 잰다 — 그 뒤는 불투명도·회전·외곽선뿐이다.
    const bool opening = introTime_ <= static_cast<double>(NotificationIntroOpenDuration);
    introTime_ += step;
    throbberTime_ =
        math::Fmod(throbberTime_ + step, static_cast<double>(NotificationThrobberPeriod));
    if (fadingOut_) {
        fadeTime_ += step;
    }

    if (glowing_) {
        glowTime_ += step;
        glowing_ = glowTime_ < NotificationGlowDuration;
    }

    // 나타남과 expire가 지나면 사라지기 시작한다(UE Update — 자동 사라짐 동안만 센다).
    if (autoExpire_) {
        expireTime_ += step;
        if (!fadingOut_ && expireTime_ > static_cast<double>(fadeInDuration_ + expireDuration_)) {
            fadingOut_ = true;
            fadeTime_ = 0;
        }
    }

    if (auto set = SetRenderOpacity(Opacity()); !set) {
        Log::Warning(LogNotification, "The notification opacity could not change: {Error}",
                     ErrorCodeName(set.Error()));
    }

    if (throbber_ && throbber_->GetVisibility() != Visibility::Collapsed) {
        const float angle = ThrobberAngle();
        const float c = math::Cos(angle);
        const float s = math::Sin(angle);
        if (auto set = throbber_->SetRenderTransform({c, -s, s, c, 0, 0}, {0.5f, 0.5f}); !set) {
            Log::Warning(LogNotification, "The notification throbber could not turn: {Error}",
                         ErrorCodeName(set.Error()));
        }
    }

    // 단추 delegate는 움직이는 동안 프레임마다 묻는다(UE attribute).
    RefreshButtons();
    if (opening) {
        InvalidateLayout();
    }

    InvalidatePaint();
    if (fadingOut_ && fadeTime_ >= static_cast<double>(fadeOutDuration_)) {
        FinishFadeOut();
        return;
    }

    UpdateTicking();
}

void NotificationItem::FinishFadeOut() noexcept {
    // 끝나면 상태를 지우고(UE FadeoutComplete — CS_None) 목록에서 빠진다. 목록이 마지막 참조일 수
    // 있으므로 이 뒤에는 멤버를 쓰지 않는다(부르는 쪽이 붙잡는다 — Fadeout·타이머).
    finished_ = true;
    state_ = NotificationCompletionState::None;
    ApplyState();
    timer_.Reset();
    Delegate<void()> fadedOut = Move(fadedOut_);
    NotificationList* owner = owner_;
    owner_ = nullptr;
    if (owner) {
        owner->Remove(*this);
    }

    fadedOut.ExecuteIfBound();
}

void NotificationItem::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (copy_) {
        const ButtonStyle* simple = host.FindStyle<ButtonStyle>(SimpleButtonStyleName);
        if (auto styled = copy_->SetStyle(simple ? *simple : SimpleButtonStyle()); !styled) {
            Log::Warning(LogNotification, "The copy button style could not be applied: {Error}",
                         ErrorCodeName(styled.Error()));
        }
    }

    const Spacing next{.padding = host.Metric(NotificationPaddingMetric),
                       .cornerRadius = host.Metric(NotificationCornerRadiusMetric),
                       .columnGap = host.Metric(NotificationColumnGapMetric),
                       .rowGap = host.Metric(NotificationRowGapMetric),
                       .rowBottom = host.Metric(NotificationRowBottomPaddingMetric),
                       .buttonRowGap = host.Metric(NotificationButtonRowGapMetric),
                       .buttonGap = host.Metric(NotificationButtonGapMetric)};
    if (next == spacing_) {
        return;
    }

    spacing_ = next;
    ApplySpacing();
    InvalidateLayout();
    InvalidatePaint();
}

void NotificationItem::ApplySpacing() noexcept {
    // 한 변만 바꾸고 나머지 칸 값(규칙·정렬)은 그대로 다시 넣는다.
    const auto respace = [](StackPanel* panel, const Element* child, float before,
                            float after) noexcept {
        if (!panel || !child) {
            return;
        }

        const StackSlot* slot = panel->FindSlotLayout(*child);
        if (!slot) {
            Log::Error(LogNotification, "A notification part is missing from its row");
            return;
        }

        StackSlot next = *slot;
        next.before = before;
        next.after = after;
        if (auto set = panel->SetSlotLayout(*child, next); !set) {
            Log::Warning(LogNotification, "The notification spacing could not be applied: {Error}",
                         ErrorCodeName(set.Error()));
        }
    };
    respace(column_, subText_.Get(), spacing_.rowGap, spacing_.rowBottom);
    respace(column_, hyperlink_.Get(), spacing_.rowGap, spacing_.rowBottom);
    respace(column_, checkBox_.Get(), spacing_.rowGap, spacing_.rowBottom);
    respace(column_, buttonRow_, spacing_.buttonRowGap, 0.0f);
    respace(row_, column_, ColumnGap(), 0.0f);
    for (const ButtonEntry& entry : buttons_) {
        respace(buttonRow_, entry.button.Get(), 0.0f, spacing_.buttonGap);
    }
}

Vec2 NotificationItem::ComputeDesiredSize(float) const noexcept {
    if (!content_) {
        return {};
    }

    // 자리는 세로로만 열린다(위의 알림이 부드럽게 밀린다). 폭은 처음부터 온전하다.
    const Vec4& padding = spacing_.padding;
    const Vec2 full =
        content_->GetDesiredSize() + Vec2{padding.x + padding.z, padding.y + padding.w};
    return {full.x, full.y * OpenRatio()};
}

Result<void> NotificationItem::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_) {
        return Result<void>::Success();
    }

    return content_->ArrangeIfNeeded(geometry.MakeChild(
        content_->GetDesiredSize(), {1, 0, 0, 1, spacing_.padding.x, spacing_.padding.y}, {}, {}));
}

Result<void> NotificationItem::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    if (geometry.size.x <= 0 || geometry.size.y <= 0) {
        return Result<void>::Success();
    }

    // 바탕: Notifications 둥근 상자, 검정 외곽선(glow면 glow 색 × 알파 — 41.6절).
    const LinearColor fill = list.Theme().Get(ThemeSlot::Notifications);
    const float glow = GlowAlpha();
    const LinearColor glowColor = GlowColor();
    const LinearColor outline{glowColor.r * glow, glowColor.g * glow, glowColor.b * glow, 1.0f};
    const Brush box =
        StyleBrush::RoundedBox(fill, spacing_.cornerRadius, outline, NotificationOutlineWidth)
            .Resolve(list.Theme(), list.ColorContext());
    auto painted = list.TryAddBrush(geometry, box, LinearColor{1, 1, 1, 1}, layer);
    if (!painted) {
        return painted;
    }

    // 로고 워터마크(UE SNotificationBackground — 안쪽 2를 잘라낸다).
    const float size = math::Clamp(geometry.size.y * NotificationWatermarkScale,
                                   NotificationWatermarkMin, NotificationWatermarkMax);
    const Vec2 inner =
        geometry.size - Vec2{NotificationWatermarkInset, NotificationWatermarkInset} * 2.0f;
    if (inner.x <= 0 || inner.y <= 0) {
        return Result<void>::Success();
    }

    painted = list.PushClip(geometry.MakeChild(
        inner, {1, 0, 0, 1, NotificationWatermarkInset, NotificationWatermarkInset}, {}, {}));
    if (!painted) {
        return painted;
    }

    const Brush logo = StyleBrush::Svg(icons::RocksLogo, {size, size}, ThemeSlot::White)
                           .Resolve(list.Theme(), list.ColorContext());
    const LinearColor tint{fill.r * NotificationWatermarkTint, fill.g * NotificationWatermarkTint,
                           fill.b * NotificationWatermarkTint, fill.a};
    painted = list.TryAddBrush(geometry.MakeChild({size, size},
                                                  {1, 0, 0, 1, NotificationWatermarkOffset.x,
                                                   NotificationWatermarkOffset.y},
                                                  {}, {}),
                               logo, tint, layer);
    list.PopClip();
    return painted;
}

} // namespace rocks::ui
