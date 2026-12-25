#pragma once

#include <Core/Optional.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Scrolling/ScrollView.h>

// 갤러리 self-test들이 함께 쓰는 입력 도우미다.
namespace rocks::ui::gallery {

inline Optional<Vec2> Center(const Element* element) noexcept {
    if (!element) {
        return {};
    }

    auto bounds = element->GetGeometry().WindowBounds();
    if (!bounds) {
        return {};
    }

    return (bounds.Value().min + bounds.Value().max) * 0.5f;
}

// target을 감싼 스크롤 영역을 target이 보이게 옮기고 다시 배치한다(행이 많아 창 아래로 밀린 견본을
// 누르기 전에).
inline bool Reveal(Application& app, const Element& target, const Geometry& viewport) noexcept {
    for (Element* node = target.Parent(); node; node = node->Parent()) {
        if (auto* scroll = ElementCast<ScrollView>(node)) {
            if (!scroll->ScrollIntoView(target, ScrollIntoViewAlignment::Nearest)) {
                return false;
            }

            break;
        }
    }

    return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
}

} // namespace rocks::ui::gallery
