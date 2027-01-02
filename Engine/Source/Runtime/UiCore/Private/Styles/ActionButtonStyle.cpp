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
    // "PrimaryButton"·PrimaryButtonText. Simple 밖의 종류는 기본 버튼과 높이와 가로 여백이 같다.
    // 내용이 늘 아이콘 높이 16이므로(글자만 있어도) 단추 여백은 IconButtonPadding이고 내용 여백은
    // 없다(Docs/Design/UiToolkit 42.8절).
    ActionButtonStyle style;
    style.iconButton = MakePrimaryIconButtonStyle(metrics);
    style.button = MakeButtonStyle(metrics);
    style.button.normalPadding = style.iconButton.normalPadding;
    style.button.pressedPadding = style.iconButton.pressedPadding;
    style.iconButton = style.button;
    style.comboButton = MakeComboButtonStyle(metrics);
    style.text = ButtonTextStyle();
    style.horizontalAlignment = StackAlignment::Center;
    switch (kind) {
    case ActionButtonKind::Default:
        break;
    case ActionButtonKind::Primary:
        style.button = MakePrimaryIconButtonStyle(metrics);
        style.iconButton = style.button;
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
        style.contentPadding = modify(style.button);
        style.comboContentPadding = modify(style.button);
        break;
    }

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
