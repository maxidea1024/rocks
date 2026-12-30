#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <UiCore/Element.h>
#include <UiFramework/Text/TextLabel.h>

// 입력 편집기 시험이 만든 요소를 읽는 도우미다.
namespace rocks::input_view_test {

// root 아래에서 skip번째 T다(자기부터 깊이 우선). 없으면 null이다.
template <class T>
T* FindElement(ui::Element* root, usize& skip) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root); self != nullptr && skip-- == 0) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindElement<T>(root->ChildAt(index), skip)) {
            return found;
        }
    }

    return nullptr;
}

// text가 원문 언어로 expected인지다.
inline bool ShowsText(const Text& text, StringView expected) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

// root 아래의 보이는 글줄 가운데 expected인 것이 있는지다.
inline bool FindText(ui::Element& root, StringView expected) noexcept {
    if (root.GetVisibility() == ui::Visibility::Collapsed) {
        return false;
    }

    const auto* label = ui::ElementCast<ui::TextLabel>(&root);
    if (label != nullptr && label->GetText() == expected) {
        return true;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (root.ChildAt(index) != nullptr && FindText(*root.ChildAt(index), expected)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::input_view_test
