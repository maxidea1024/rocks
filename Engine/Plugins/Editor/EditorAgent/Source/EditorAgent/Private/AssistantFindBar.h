#pragma once

#include "AssistantParts.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Controls/SearchResultInfo.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class SearchBox;

} // namespace rocks::ui

namespace rocks::editor {

// 대화 안에서 찾는 칸이다(Ctrl+F). 대화의 오른쪽 위에 떠 있다. Enter와 F3은 다음, Shift를 함께
// 누르면 앞, Escape는 닫기다. 찾는 일은 AssistantTranscript가 한다.
class AssistantFindBar final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantFindBar, Frame)

public:
    struct Args {
        Delegate<void(StringView)> onText{};
        // 참이면 다음이다.
        Delegate<void(bool)> onStep{};
        Delegate<void()> onClose{};
    };

    AssistantFindBar(Allocator& allocator, AssistantParts& parts, Args&& args) noexcept;
    ~AssistantFindBar() noexcept override;

    Result<void> Build() noexcept;
    // 글 칸에 초점을 준다. 있던 글은 모두 골라져 바로 새로 쓸 수 있다.
    void Focus(uint32 user) noexcept;
    void ShowResult(Optional<ui::SearchResultInfo> result) noexcept;

    ui::SearchBox& Search() const noexcept {
        return *search_;
    }

    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           ui::KeyChord chord) noexcept override;

private:
    AssistantParts& parts_;
    Args args_;
    SharedPtr<ui::SearchBox> search_;
};

} // namespace rocks::editor
