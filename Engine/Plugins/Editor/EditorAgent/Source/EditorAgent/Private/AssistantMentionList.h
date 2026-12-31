#pragma once

#include "AssistantMention.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Containers/Span.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

// @를 쓰는 동안 입력 칸 위에 뜨는 목록이다. 초점은 입력 칸에 남고, 고르기는 칸이 화살표 키로 한다.
class AssistantMentionList final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantMentionList, Frame)

public:
    static constexpr usize MaxShown = 8;

    using Pick = Delegate<void(usize)>;

    AssistantMentionList(Allocator& allocator, AssistantParts& parts, Pick&& onPicked) noexcept;
    ~AssistantMentionList() noexcept override;

    Result<void> Build() noexcept;
    // 비면 숨는다. 고른 것은 첫 줄이 된다.
    Result<void> Show(Span<const AssistantMention> mentions) noexcept;
    // 고른 줄을 옮긴다. 끝을 넘으면 처음으로 돈다.
    void Move(int32 step) noexcept;

    bool IsShown() const noexcept {
        return !rows_.IsEmpty();
    }

    usize Chosen() const noexcept {
        return chosen_;
    }

private:
    void Choose(usize index) noexcept;

    AssistantParts& parts_;
    Pick onPicked_;
    SharedPtr<ui::VerticalStack> list_;
    Array<SharedPtr<ui::Button>> rows_;
    usize chosen_ = 0;
};

} // namespace rocks::editor
