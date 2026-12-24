#include "Win64AccessibleText.h"

#include <Core/Math/MathUtility.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <objbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// source를 at에 복사하고 at을 그 뒤로 옮긴다.
template <class Item>
Span<const Item> CopyItems(Span<const Item> source, uint8*& at) noexcept {
    Item* items = reinterpret_cast<Item*>(at);
    for (usize i = 0; i < source.Size(); ++i) {
        ::new (static_cast<void*>(items + i)) Item(source[i]);
    }

    at += source.Size() * sizeof(Item);
    return {items, source.Size()};
}

} // namespace

Win64AccessibleText* Win64AccessibleText::Create(const AccessibilityText& source) noexcept {
    const AccessibilityTextView view = AccessibilityTextView::Of(source);
    // 정렬이 큰 것부터 놓아 사이에 빈 곳이 없다. 배열의 원소는 모두 4 byte 이하로 정렬된다.
    static_assert(alignof(Win64AccessibleText) >= alignof(AccessibilityTextCharacter) &&
                  alignof(AccessibilityTextCharacter) == alignof(uint32) &&
                  alignof(AccessibilityTextLine) == alignof(uint32) &&
                  alignof(uint32) >= alignof(char16_t));
    const usize bytes = sizeof(Win64AccessibleText) +
                        view.characters.Size() * sizeof(AccessibilityTextCharacter) +
                        view.lines.Size() * sizeof(AccessibilityTextLine) +
                        view.words.Size() * sizeof(uint32) + view.text.Size() * sizeof(char16_t);
    void* memory = CoTaskMemAlloc(bytes);
    if (!memory) {
        return nullptr;
    }

    auto* made = ::new (memory) Win64AccessibleText();
    uint8* at = static_cast<uint8*>(memory) + sizeof(Win64AccessibleText);
    made->view_.characters = CopyItems(view.characters, at);
    made->view_.lines = CopyItems(view.lines, at);
    made->view_.words = CopyItems(view.words, at);
    made->view_.text = CopyItems(view.text, at);
    made->view_.firstLine = view.firstLine;
    made->anchor_ = source.anchor;
    made->caret_ = source.caret;
    return made;
}

void Win64AccessibleText::AddRef() noexcept {
    (void)references_.FetchAdd<MemoryOrder::Relaxed>(1);
}

void Win64AccessibleText::Release() noexcept {
    if (references_.FetchSub<MemoryOrder::AcquireRelease>(1) == 1) {
        this->~Win64AccessibleText();
        CoTaskMemFree(this);
    }
}

const AccessibilityTextView& Win64AccessibleText::View() const noexcept {
    return view_;
}

AccessibilityTextRange Win64AccessibleText::Selection() const noexcept {
    return {math::Min(anchor_, caret_), math::Max(anchor_, caret_)};
}

uint32 Win64AccessibleText::Caret() const noexcept {
    return caret_;
}

} // namespace rocks::platform
