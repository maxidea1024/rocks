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

    static constexpr float RowHeight = 28.0f;
    // 줄들의 위아래 여백을 더한 것이다.
    static constexpr float Padding = 12.0f;

    AssistantMentionList(Allocator& allocator, AssistantParts& parts, Pick&& onPicked) noexcept;
    ~AssistantMentionList() noexcept override;

    Result<void> Build() noexcept;
    // 비면 숨는다. 고른 것은 첫 줄이 된다.
    Result<void> Show(Span<const AssistantMention> mentions) noexcept;
    // 고른 줄을 옮긴다. 끝을 넘으면 처음으로 돈다.
    void Move(int32 step) noexcept;

    // 고를 수 있는 줄이 있는지다. 자리가 없어 보이지 않으면 거짓이다.
    bool IsShown() const noexcept {
        return ShownRows() > 0;
    }

    // 찾은 줄의 수다. 자리가 모자라면 모두 보이지는 않는다.
    usize Count() const noexcept {
        return rows_.Size();
    }

    // 창에 들어가는 줄 수를 정한다. 나머지는 보이지도 골라지지도 않는다.
    void SetRoom(usize rows) noexcept;

    usize Chosen() const noexcept {
        return chosen_;
    }

private:
    usize ShownRows() const noexcept {
        return rows_.Size() < room_ ? rows_.Size() : room_;
    }

    void ShowRows() noexcept;
    void Choose(usize index) noexcept;

    AssistantParts& parts_;
    Pick onPicked_;
    SharedPtr<ui::VerticalStack> list_;
    Array<SharedPtr<ui::Button>> rows_;
    usize chosen_ = 0;
    usize room_ = MaxShown;
};

} // namespace rocks::editor
