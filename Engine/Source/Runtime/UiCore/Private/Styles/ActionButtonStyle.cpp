#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

namespace {

// UE ModifyContentPadding: 기본 (2, 3)의 위·아래를 버튼 스타일 NormalPadding 위 값으로 바꾼다.
Vec4 ModifyContentPadding(const ButtonStyle& style) noexcept {
    return {ActionButtonHorizontalPadding, style.normalPadding.y, ActionButtonHorizontalPadding,
            style.normalPadding.y};
}

ActionButtonStyle Make(const ButtonStyle& button, const ButtonStyle& iconButton,
                       Optional<VectorImageKey> icon, Optional<ThemeSlot> tint,
                       const TextStyle& text, StackAlignment alignment) noexcept {
    ActionButtonStyle style;
    style.button = button;
    style.iconButton = iconButton;
    style.icon = icon;
    style.iconTint = tint;
    style.text = text;
    style.contentPadding = ModifyContentPadding(button);
    style.horizontalAlignment = alignment;
    return style;
}

} // namespace

const ActionButtonStyle& DefaultActionButtonStyle(ActionButtonKind kind) noexcept {
    // ToolWidgetsStyle.cpp 55–146행: Default = "Button"·SmallButtonText·가운데, Positive = + Plus
    // AccentGreen, Negative = + Warning·Error 아이콘(색 Warning·Error — SActionButton.cpp
    // 171–188행), Simple = SimpleButtonLabelAndIcon·왼쪽·전경색 아이콘, Primary = "PrimaryButton"·
    // PrimaryButtonText·아이콘이 있으면 PrimaryButtonLabelAndIcon 여백.
    static const ActionButtonStyle styles[] = {
        Make(DefaultButtonStyle(), DefaultButtonStyle(), {}, {}, ButtonTextStyle(),
             StackAlignment::Center),
        Make(PrimaryButtonStyle(), PrimaryIconButtonStyle(), {}, {}, PrimaryButtonTextStyle(),
             StackAlignment::Center),
        Make(DefaultButtonStyle(), DefaultButtonStyle(), icons::Plus, ThemeSlot::AccentGreen,
             ButtonTextStyle(), StackAlignment::Center),
        Make(DefaultButtonStyle(), DefaultButtonStyle(), icons::Warning, ThemeSlot::Warning,
             ButtonTextStyle(), StackAlignment::Center),
        Make(DefaultButtonStyle(), DefaultButtonStyle(), icons::Error, ThemeSlot::Error,
             ButtonTextStyle(), StackAlignment::Center),
        Make(SimpleLabelButtonStyle(), SimpleLabelButtonStyle(), {}, {}, ButtonTextStyle(),
             StackAlignment::Start)};
    // 표는 ActionButtonKind 값 순서다(값 여섯 — 새 종류는 표에 같이 더한다).
    static_assert(sizeof(styles) / sizeof(styles[0]) ==
                      static_cast<usize>(ActionButtonKind::Simple) + 1,
                  "Every ActionButtonKind needs a default style");
    return styles[static_cast<usize>(kind)];
}

} // namespace rocks::ui
