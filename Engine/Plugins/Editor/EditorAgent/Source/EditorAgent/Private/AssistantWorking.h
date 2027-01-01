#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

// 답이 오는 동안 대화의 끝에 보이는 한 줄이다. 오래 답이 없으면 그렇다고 말하고 더
// 기다릴지 멈출지 고르게 한다.
class AssistantWorking final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantWorking, AssistantBlock)

public:
    static constexpr uint64 QuietMilliseconds = 120 * 1000;

    AssistantWorking(Allocator& allocator, AssistantView& view) noexcept
        : AssistantBlock(allocator, view) {
    }

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    enum class Says : uint8 {
        Nothing,
        Starting,
        Working,
        Retrying,
        Stopping,
        Asking,
        Quiet
    };

    Says shown_ = Says::Nothing;
    SharedPtr<ui::TextLabel> label_;
    // Quiet에서만 보인다: Keep Waiting, Stop.
    SharedPtr<ui::Element> choices_;
};

} // namespace rocks::editor
