#include <EditorFramework/Style/StrataStyle.h>

#include "../Home/HomeStyle.h"

#include <UiCore/StyleRegistry.h>

namespace rocks::editor {

namespace {

// 상태 표시줄 높이와 구획 여백(왼·위·오른·아래, 논리 픽셀 — UE SStatusBar 값)이다.
constexpr float StatusBarHeightValue = 32.0f;
constexpr Vec4 StatusBarSectionMarginValue{1, 0, 1, 0};
constexpr Vec4 StatusBarSectionPaddingValue{6, 0, 6, 0};
// 상태 표시줄 진행 영역 치수(논리 픽셀 — UE 값, 28장 STD100)다.
constexpr float StatusBarProgressWidthValue = 300.0f;
constexpr float StatusBarProgressBarHeightValue = 8.0f;
constexpr float StatusBarProgressSpacingValue = 4.0f;
// 진행 창 치수(논리 픽셀 — UE SSlowTaskWidget 값, 28장 STD102)다.
constexpr float ProgressWindowWidthValue = 600.0f;
constexpr Vec4 ProgressWindowPaddingValue{24, 24, 24, 24};
constexpr float ProgressWindowMainBarHeightValue = 12.0f;
constexpr float ProgressWindowSecondaryBarHeightValue = 3.0f;
// 빈 패널 안내 글자 여백이다.
constexpr Vec4 PanelHintPaddingValue{12, 12, 12, 12};

} // namespace

Result<void> AddStrataStyles(ui::StyleSet& styles) noexcept {
    if (auto parented = styles.SetParentName(ui::EditorStyleName); !parented) {
        return parented;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarBackground,
                              ui::StyleBrush::Color(ui::ThemeSlot::Background));
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarHeight, StatusBarHeightValue); !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarSectionBackground,
                              ui::StyleBrush::Color(ui::ThemeSlot::Panel));
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarSectionMargin, StatusBarSectionMarginValue);
        !set) {
        return set;
    }

    if (auto set =
            styles.Set(StrataStyleKeys::StatusBarSectionPadding, StatusBarSectionPaddingValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarProgressWidth, StatusBarProgressWidthValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarProgressBarHeight,
                              StatusBarProgressBarHeightValue);
        !set) {
        return set;
    }

    if (auto set =
            styles.Set(StrataStyleKeys::StatusBarProgressSpacing, StatusBarProgressSpacingValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::ProgressWindowBackground,
                              ui::StyleBrush::Color(ui::ThemeSlot::Header));
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::ProgressWindowWidth, ProgressWindowWidthValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::ProgressWindowPadding, ProgressWindowPaddingValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::ProgressWindowMainBarHeight,
                              ProgressWindowMainBarHeightValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::ProgressWindowSecondaryBarHeight,
                              ProgressWindowSecondaryBarHeightValue);
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::PanelHintPadding, PanelHintPaddingValue); !set) {
        return set;
    }

    return AddHomeScreenStyles(styles);
}

} // namespace rocks::editor
