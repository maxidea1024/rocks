#include <EditorFramework/Style/StrataStyle.h>

#include <UiCore/StyleRegistry.h>

namespace rocks::editor {

namespace {

// 상태 표시줄 안쪽 여백(왼·위·오른·아래, 논리 픽셀)이다.
constexpr Vec4 StatusBarPaddingValue{8, 3, 8, 3};
// 상태 표시줄 진행 영역 치수(논리 픽셀 — UE 값, 28장 STD100)다.
constexpr float StatusBarProgressWidthValue = 300.0f;
constexpr float StatusBarProgressBarHeightValue = 8.0f;
constexpr float StatusBarProgressSpacingValue = 4.0f;
// 빈 패널 안내 글자 여백이다.
constexpr Vec4 PanelHintPaddingValue{12, 12, 12, 12};

} // namespace

Result<void> AddStrataStyles(ui::StyleSet& styles) noexcept {
    if (auto parented = styles.SetParentName(ui::EditorStyleName); !parented) {
        return parented;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarBackground,
                              ui::StyleBrush::Color(ui::ThemeSlot::Panel));
        !set) {
        return set;
    }

    if (auto set = styles.Set(StrataStyleKeys::StatusBarPadding, StatusBarPaddingValue); !set) {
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

    return styles.Set(StrataStyleKeys::PanelHintPadding, PanelHintPaddingValue);
}

} // namespace rocks::editor
