#pragma once

#include "AgentChatFileChange.h"
#include "AssistantBlock.h"
#include "AssistantDiff.h"

#include <Core/Text/String.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

// 파일 하나에 한 일이다: 프로젝트 폴더에서 시작하는 경로, 늘고 준 줄 수, 지운 줄과 넣은 줄. 길면
// 앞쪽만 보이고 나머지는 줄 수로 말한다. 경로를 누르면 파일을 연다.
class AssistantDiffView final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantDiffView, Frame)

public:
    AssistantDiffView(Allocator& allocator, AssistantView& view) noexcept
        : Frame(allocator), view_(view), path_(allocator) {
    }

    // end는 경로 줄의 오른쪽 끝에 놓는다(예: Revert 단추). 없어도 된다.
    Result<void> Build(const AgentChatFileChange& change,
                       const SharedPtr<ui::Element>& end = {}) noexcept;

private:
    AssistantView& view_;
    String path_;
};

// row에 "+12 −3"을 더한다. 0인 것은 더하지 않는다.
void AddAssistantDiffCounts(AssistantParts& parts, const SharedPtr<ui::HorizontalStack>& row,
                            const AssistantDiffCounts& counts) noexcept;

} // namespace rocks::editor
