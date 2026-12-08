#include "CoreStyleBuilders.h"

#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

namespace detail {

ActionButtonStyle MakeActionButtonStyle(const StyleMetrics& metrics, ActionButtonKind kind,
                                        bool combo) noexcept {
    // UE ModifyContentPadding: 기본 (2, 3)의 위·아래를 버튼 스타일 NormalPadding 위 값으로 바꾼다
    // (가로 2는 단계 xxSmall).
    const float horizontal = metrics.spacing.xxSmall;
    const auto modify = [horizontal](const ButtonStyle& button) noexcept {
        return Vec4{horizontal, button.normalPadding.y, horizontal, button.normalPadding.y};
    };

    // ToolWidgetsStyle.cpp 55–146행: Default = "Button"·"ComboButton"·SmallButtonText·가운데,
    // Positive = + Plus AccentGreen, Negative = + Warning·Error 아이콘(색 Warning·Error —
    // SActionButton.cpp 171–188행), Simple = SimpleButtonLabelAndIcon·왼쪽·전경색 아이콘(글자
    // 없으면 아이콘 전용 "SimpleButton"), Simple 콤보 = "SimpleComboButton"과 그 단추, Primary =
    // "PrimaryButton"·PrimaryButtonText·아이콘이 있으면 PrimaryButtonLabelAndIcon 여백.
    ActionButtonStyle style;
    style.button = MakeButtonStyle(metrics);
    style.iconButton = style.button;
    style.comboButton = MakeComboButtonStyle(metrics);
    style.text = ButtonTextStyle();
    style.horizontalAlignment = StackAlignment::Center;
    switch (kind) {
    case ActionButtonKind::Default:
        break;
    case ActionButtonKind::Primary:
        style.button = MakePrimaryButtonStyle(metrics);
        style.iconButton = MakePrimaryIconButtonStyle(metrics);
        style.text = PrimaryButtonTextStyle();
        break;
    case ActionButtonKind::Positive:
        style.icon = icons::Plus;
        style.iconTint = ThemeSlot::AccentGreen;
        break;
    case ActionButtonKind::NegativeWarning:
        style.icon = icons::Warning;
        style.iconTint = ThemeSlot::Warning;
        break;
    case ActionButtonKind::NegativeError:
        style.icon = icons::Error;
        style.iconTint = ThemeSlot::Error;
        break;
    case ActionButtonKind::Simple:
        style.horizontalAlignment = StackAlignment::Start;
        if (combo) {
            style.comboButton = MakeSimpleComboButtonStyle(metrics);
            style.button = style.comboButton.button;
        } else {
            style.button = MakeSimpleLabelButtonStyle(metrics);
            style.textlessButton = MakeSimpleButtonStyle(metrics);
        }

        style.iconButton = style.button;
        break;
    }

    style.contentPadding = modify(style.button);
    style.comboContentPadding = modify(style.button);
    return style;
}

} // namespace detail

const ActionButtonStyle& DefaultActionButtonStyle(ActionButtonKind kind, bool combo) noexcept {
    static const ActionButtonStyle styles[] = {
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::Default, false),
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::Primary, false),
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::Positive, false),
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::NegativeWarning,
                                      false),
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::NegativeError,
                                      false),
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::Simple, false)};
    // 표는 ActionButtonKind 값 순서다(값 여섯 — 새 종류는 표에 같이 더한다).
    static_assert(sizeof(styles) / sizeof(styles[0]) ==
                      static_cast<usize>(ActionButtonKind::Simple) + 1,
                  "Every ActionButtonKind needs a default style");
    static const ActionButtonStyle simpleCombo =
        detail::MakeActionButtonStyle(DefaultStyleMetrics(), ActionButtonKind::Simple, true);
    if (kind == ActionButtonKind::Simple && combo) {
        return simpleCombo;
    }

    return styles[static_cast<usize>(kind)];
}

StringView ActionButtonStyleKey(ActionButtonKind kind, bool combo) noexcept {
    switch (kind) {
    case ActionButtonKind::Default:
        return ActionButtonStyleName;
    case ActionButtonKind::Primary:
        return PrimaryButtonStyleName;
    case ActionButtonKind::Positive:
        return PositiveActionButtonStyleName;
    case ActionButtonKind::NegativeWarning:
        return NegativeActionButtonWarningStyleName;
    case ActionButtonKind::NegativeError:
        return NegativeActionButtonErrorStyleName;
    case ActionButtonKind::Simple:
        return combo ? SimpleComboButtonStyleName : SimpleButtonStyleName;
    }

    return ActionButtonStyleName;
}

} // namespace rocks::ui
