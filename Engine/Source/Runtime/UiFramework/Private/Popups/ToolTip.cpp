#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogToolTip{"UiFramework.ToolTip"};

bool IsValidLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0;
}

bool IsValidStyle(const ToolTipStyle& style) noexcept {
    return IsValidMetricPadding(style.padding) && IsValidMetricPadding(style.shortcutPadding) &&
           IsValidLength(style.wrapWidth) && IsValidLength(style.shortcutGap) &&
           IsValidLength(style.lineGap);
}

// 칸의 앞 간격만 바꾸고 나머지 칸 값은 그대로 다시 넣는다.
Result<void> SetSlotBefore(StackPanel& panel, const Element& child, float before) noexcept {
    const StackSlot* slot = panel.FindSlotLayout(child);
    if (!slot) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (slot->before == before) {
        return Result<void>::Success();
    }

    StackSlot next = *slot;
    next.before = before;
    return panel.SetSlotLayout(child, next);
}

} // namespace

ToolTip::ToolTip(Allocator& allocator) noexcept : Frame(allocator), allocator_(allocator) {
}

Result<void> ToolTip::Construct(Args&& args) noexcept {
    const bool parts = args.title || args.shortcut || args.description;
    const int kinds = (args.text ? 1 : 0) + (parts ? 1 : 0) + (args.content.element ? 1 : 0);
    if (kinds > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ToolTipStyle& style =
        args.style ? *args.style : FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle());
    if (!IsValidStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Brush none;
    none.mode = BrushMode::None;
    Result<void> status = Result<void>::Success();
    if (args.text) {
        status = Frame::Construct({.content = args.text, .brush = none});
    } else if (parts) {
        auto built = BuildParts(args, style);
        status = built ? Frame::Construct({.content = built.Value(), .brush = none})
                       : Result<void>::Failure(built.Error());
    } else {
        status = Frame::Construct({.content = Move(args.content), .brush = none});
    }

    if (!status) {
        return status;
    }

    text_ = Move(args.text);
    title_ = Move(args.title);
    description_ = Move(args.description);
    shortcutText_ = Move(args.shortcut);
    auto applied = ApplyStyleValue(style);
    if (applied) {
        styleExplicit_ = args.style != nullptr;
    }

    return applied;
}

Result<SharedPtr<Element>> ToolTip::BuildParts(const Args& args,
                                               const ToolTipStyle& style) noexcept {
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!column || !header) {
        return Result<SharedPtr<Element>>::Failure(!column ? column.Error() : header.Error());
    }

    Result<void> status = Result<void>::Success();
    if (args.title) {
        // 제목은 Fill 칸이다 — 좁은 창에서 남는 폭으로 줄을 나누고 단축키 표지는 오른쪽에 남는다.
        status = header.Value()->TryAddSlot(
            args.title, {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
    }

    if (status && args.shortcut) {
        // 단축키 표지는 바탕·여백만 다른 작은 툴팁 상자다.
        auto chip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
        if (!chip) {
            return Result<SharedPtr<Element>>::Failure(chip.Error());
        }

        ToolTipStyle chipStyle;
        chipStyle.background = style.shortcutBackground;
        chipStyle.padding = style.shortcutPadding;
        chipStyle.text = style.shortcut;
        status = chip.Value()->Construct({.text = args.shortcut, .style = &chipStyle});
        if (status) {
            status = header.Value()->TryAddSlot(chip.Value(),
                                                {.before = args.title ? style.shortcutGap : 0.0f,
                                                 .alignment = StackAlignment::Center});
        }

        chip.Value()->chip_ = true;
        shortcut_ = Move(chip.Value());
    }

    if (status && (args.title || args.shortcut)) {
        status = column.Value()->TryAddSlot(header.Value(), {});
    }

    if (status && args.description) {
        status = column.Value()->TryAddSlot(
            args.description, {.before = (args.title || args.shortcut) ? style.lineGap : 0.0f});
    }

    if (!status) {
        return Result<SharedPtr<Element>>::Failure(status.Error());
    }

    column_ = column.Value().Get();
    header_ = header.Value().Get();
    return Result<SharedPtr<Element>>::Success(column.Value());
}

Result<void> ToolTip::SetStyle(Optional<ToolTipStyle> style) noexcept {
    auto applied = ApplyStyleValue(
        style ? *style : FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle()));
    if (applied) {
        styleExplicit_ = style.HasValue();
    }

    return applied;
}

void ToolTip::ApplyStyles(const UiHostServices& host) noexcept {
    Frame::ApplyStyles(host);
    if (styleExplicit_) {
        return;
    }

    const ToolTipStyle* found = host.FindStyle<ToolTipStyle>(ToolTipStyleName);
    const ToolTipStyle& style = found ? *found : DefaultToolTipStyle();
    if (style == style_) {
        return;
    }

    if (auto applied = ApplyStyleValue(style); !applied) {
        Log::Warning(LogToolTip, "The tooltip theme style could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> ToolTip::ApplyStyleValue(const ToolTipStyle& style) noexcept {
    if (!IsValidStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 짠 툴팁의 설명 앞 줄 간격과 단축키 표지 앞 간격도 스타일 값이다. 실패할 수 있는 칸을 먼저
    // 넣는다(여백은 위에서 검사해 실패하지 않는다).
    Result<void> applied = Result<void>::Success();
    if (column_ && description_ && (title_ || shortcut_)) {
        applied = SetSlotBefore(*column_, *description_.Get(), style.lineGap);
    }

    if (applied && header_ && title_ && shortcut_) {
        applied = SetSlotBefore(*header_, *shortcut_.Get(), style.shortcutGap);
    }

    if (applied) {
        applied = SetPadding(style.padding);
    }

    if (!applied) {
        return applied;
    }

    style_ = style;
    InvalidatePaint();
    return ApplyTextStyle();
}

const ToolTipStyle& ToolTip::GetStyle() const noexcept {
    return style_;
}

Result<void> ToolTip::ApplyTextStyle() noexcept {
    // 글자·설명·제목에 색과 줄바꿈 폭을 적용한다.
    const auto apply = [this](TextLabel* label, const TextStyle& text,
                              bool wraps) noexcept -> Result<void> {
        if (!label) {
            return Result<void>::Success();
        }

        label->SetColor(text.color);
        // 줄바꿈 폭이 0이면(단축키 표지) 한 줄로 둔다.
        return wraps ? label->SetLayoutOptions(style_.wrapWidth, text::TextAlignment::Left,
                                               style_.wrapWidth > 0)
                     : Result<void>::Success();
    };
    auto applied = apply(text_.Get(), style_.text, true);
    if (applied) {
        applied = apply(description_.Get(), style_.description, true);
    }

    if (applied) {
        applied = apply(title_.Get(), style_.title, true);
    }

    if (!applied) {
        return applied;
    }

    if (shortcut_) {
        ToolTipStyle chipStyle;
        chipStyle.background = style_.shortcutBackground;
        chipStyle.padding = style_.shortcutPadding;
        chipStyle.text = style_.shortcut;
        return shortcut_->SetStyle(chipStyle);
    }

    return Result<void>::Success();
}

ColorRef ToolTip::GetForegroundColor() const noexcept {
    return style_.text.color;
}

Result<void> ToolTip::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (style_.background.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(),
                            style_.background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

AccessibleRole ToolTip::GetAccessibleRole() const noexcept {
    return chip_ ? AccessibleRole::Group : AccessibleRole::ToolTip;
}

} // namespace rocks::ui
