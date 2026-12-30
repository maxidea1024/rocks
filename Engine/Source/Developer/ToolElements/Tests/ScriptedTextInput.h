#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/TextInputContext.h>
#include <UiCore/TextInputPositions.h>

namespace rocks::ui::code_tests {

// 창의 조합 기록이 문맥을 부르는 순서를 흉내 낸다(TextInputSession::Apply).
class ScriptedTextInput {
public:
    explicit ScriptedTextInput(TextInputContext& context) noexcept : context_(context) {
    }

    void Compose(StringView text) noexcept {
        Begin();
        Put(text);
        context_.UpdateCompositionRange(begin_, length_);
        context_.SetSelection(begin_ + length_, 0);
    }

    void Commit(StringView text) noexcept {
        Begin();
        Put(text);
        context_.SetSelection(begin_ + length_, 0);
        composing_ = false;
        context_.EndComposition();
    }

    void Cancel() noexcept {
        Commit({});
    }

    bool SelectionIs(uint32 begin, uint32 length) const noexcept {
        uint32 first = 0;
        uint32 count = 0;
        context_.GetSelection(first, count);
        return first == begin && count == length;
    }

    bool TextIs(StringView expected) const noexcept {
        SystemAllocator allocator;
        Array<char16_t> text(allocator);
        Array<char16_t> wanted(allocator);
        if (!context_.GetText(0, context_.GetTextLength(), text) ||
            !text_input::AppendUtf16(expected, wanted) || text.Size() != wanted.Size()) {
            return false;
        }

        for (usize i = 0; i < text.Size(); ++i) {
            if (text[i] != wanted[i]) {
                return false;
            }
        }

        return true;
    }

private:
    void Begin() noexcept {
        if (!composing_) {
            context_.GetSelection(begin_, length_);
            composing_ = true;
            context_.BeginComposition();
        }
    }

    void Put(StringView text) noexcept {
        SystemAllocator allocator;
        Array<char16_t> units(allocator);
        CHECK(text_input::AppendUtf16(text, units));
        context_.SetText(begin_, length_, units.View());
        length_ = static_cast<uint32>(units.Size());
    }

    TextInputContext& context_;
    uint32 begin_ = 0;
    uint32 length_ = 0;
    bool composing_ = false;
};

} // namespace rocks::ui::code_tests
