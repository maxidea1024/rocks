#pragma once

#include <Core/Result.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui {

enum class ColorSource : uint8 {
    Specified,
    Theme,
    Foreground,
    SubduedForeground,
    Style
};

struct StyleColorContext {
    LinearColor foreground{1, 1, 1, 1};
    LinearColor style{1, 1, 1, 1};
};

// 테마나 부모가 바뀌어도 색 선택 방식을 보존한다. 직접 지정한 색은 선형 공간의 값이다.
struct ROCKS_UICORE_API ColorRef {
    ColorSource source = ColorSource::Specified;
    ThemeSlot slot = ThemeSlot::White;
    LinearColor value{1, 1, 1, 1};
    // 테마 색의 HSV 채도·명도 배율이다(Theme만 — 1이면 테마 색 그대로). Docs/Design/RocksStrata
    // 44.4.1 2 — UE backplate 올림·눌림 색 공식(채도 x0.5·명도 x0.5)을 테마를 따라가게 둔다.
    float saturationScale = 1.0f;
    float valueScale = 1.0f;
    static ColorRef FromTheme(ThemeSlot slot) noexcept;
    // 테마 색 slot의 채도·명도에 배율을 곱한 색이다(풀 때 0..1로 자른다, 알파 그대로). 배율이
    // 유한하지 않거나 음수면 InvalidArgument다.
    //
    // 사용 예(Play 단추 올림 색):
    //   auto hovered = ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 0.5f, 1.0f);
    static Result<ColorRef> FromThemeScaled(ThemeSlot slot, float saturationScale,
                                            float valueScale) noexcept;
    static ColorRef Specified(LinearColor color) noexcept;
    bool IsValid() const noexcept;
    LinearColor Resolve(const ThemeColors& theme, const StyleColorContext& context) const noexcept;
    bool operator==(const ColorRef&) const noexcept = default;
};

} // namespace rocks::ui
