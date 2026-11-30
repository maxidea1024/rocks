#pragma once

#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui::gallery::content_browser {

// 패널을 접거나 창이 좁아져도 사용자가 마지막으로 조절한 너비를 기억한다.
class BrowserColumns final : public StackPanel {
public:
    explicit BrowserColumns(Allocator& allocator) noexcept
        : StackPanel(allocator, StackDirection::Horizontal) {
    }

    static constexpr float HandleWidth = 6;

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        const bool source = ChildAt(0)->GetVisibility() != Visibility::Collapsed;
        const bool filter = ChildAt(2)->GetVisibility() != Visibility::Collapsed;
        const float space =
            math::Max(0.f, geometry.size.x -
                               HandleWidth * (static_cast<int>(source) + static_cast<int>(filter)));
        const float minimum = (source ? MinSource : 0) + (filter ? MinFilter : 0);
        const float available = math::Max(0.f, space - math::Min(240.f, space * 0.45f));
        const float requested = (source ? sourceWidth : 0) + (filter ? filterWidth : 0);
        const float scale = minimum > available ? available / minimum : 1.f;
        const float extra =
            requested > minimum
                ? math::Clamp((available - minimum) / (requested - minimum), 0.f, 1.f)
                : 0.f;
        const float left = source ? MinSource * scale + (sourceWidth - MinSource) * extra : 0.f;
        const float middle = filter ? MinFilter * scale + (filterWidth - MinFilter) * extra : 0.f;
        if (left != arrangedSource || middle != arrangedFilter) {
            if (auto r = SetSlotLayout(*ChildAt(0), {.minSize = left, .maxSize = left}); !r) {
                return r;
            }

            if (auto r = SetSlotLayout(*ChildAt(2), {.minSize = middle, .maxSize = middle}); !r) {
                return r;
            }

            arrangedSource = left;
            arrangedFilter = middle;
        }

        return StackPanel::Arrange(geometry);
    }

    float Width(bool source) const noexcept {
        return source ? arrangedSource : arrangedFilter;
    }

    void Resize(bool source, float wanted) noexcept {
        const bool otherVisible = ChildAt(source ? 2 : 0)->GetVisibility() != Visibility::Collapsed;
        const float width = GetGeometry().size.x - HandleWidth * (otherVisible ? 2 : 1);
        const float maxWidth =
            width - math::Min(240.f, width * 0.45f) - (otherVisible ? Width(!source) : 0.f);
        const float minimum = source ? MinSource : MinFilter;
        (source ? sourceWidth : filterWidth) =
            math::Clamp(wanted, minimum, math::Max(minimum, maxWidth));
        InvalidateLayout();
    }

private:
    static constexpr float MinSource = 110.f;
    static constexpr float MinFilter = 90.f;

    float sourceWidth = 184.f;
    float filterWidth = 132.f;
    float arrangedSource = -1.f;
    float arrangedFilter = -1.f;
};

} // namespace rocks::ui::gallery::content_browser
