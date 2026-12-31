#pragma once

#include "AgentChatLibrary.h"
#include "AgentChatSelection.h"
#include "AssistantChatActions.h"
#include "AssistantChatGroup.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Core/Time/DateTime.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class ScrollView;
class SearchBox;

} // namespace rocks::ui

namespace rocks::editor {

class AssistantChatRow;

// 왼쪽 옆줄이다: 에이전트 고르기, 새 대화, 찾기, 대화 목록. 접히면 아이콘과 제목의 앞 글자만
// 남는다.
//
// 목록에는 고른 에이전트의 대화만 있고, 찾는 동안에는 모든 에이전트의 것이 나온다.
class AssistantSidebar final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantSidebar, Frame)

public:
    // 한 번에 만드는 줄의 수다.
    static constexpr usize RowStep = 100;

    // 받은 것은 모두 이 객체보다 오래 산다.
    AssistantSidebar(Allocator& allocator, AssistantParts& parts, AgentChatLibrary& library,
                     const AgentChatSelection& agents, AssistantChatActions& actions) noexcept;
    ~AssistantSidebar() noexcept override;

    Result<void> Build() noexcept;
    // now는 UTC다. 묶음을 정한다.
    Result<void> Refresh(bool narrow, DateTime now) noexcept;
    // 다음 Refresh에서 검색 칸에 초점을 준다. 접혀 있으면 먼저 펼쳐야 한다.
    void SearchSoon() noexcept {
        searches_ = true;
    }

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    AssistantChatRow* RowAt(usize index) const noexcept {
        return rows_[index].Get();
    }

private:
    struct Line {
        AssistantChatGroup group = AssistantChatGroup::Today;
        const AgentChatSession* chat = nullptr;
    };

    Result<void> FillAgents(ui::MenuBuilder& menu) noexcept;
    // 보일 대화를 순서대로 모은다. hidden은 RowStep 때문에 빠진 수다.
    Result<void> Collect(DateTime now, Array<Line>& out, usize& hidden) const noexcept;
    bool IsSameList(const Array<Line>& lines) const noexcept;
    void Rebuild(const Array<Line>& lines) noexcept;
    void SetNarrow(bool narrow) noexcept;
    SharedPtr<ui::Button> ToolRow(ui::VectorImageKey icon, const Text& name,
                                  SharedPtr<ui::TextLabel>& label,
                                  AssistantParts::Click&& onClicked) noexcept;

    AssistantParts& parts_;
    AgentChatLibrary& library_;
    const AgentChatSelection& agents_;
    AssistantChatActions& actions_;
    SharedPtr<AssistantMenu> agent_;
    SharedPtr<ui::TextLabel> agentName_;
    SharedPtr<ui::Button> new_;
    SharedPtr<ui::TextLabel> newName_;
    SharedPtr<ui::Button> searchButton_;
    SharedPtr<ui::TextLabel> searchName_;
    SharedPtr<ui::Element> searchBar_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ScrollView> scroll_;
    SharedPtr<ui::VerticalStack> list_;
    SharedPtr<ui::Element> older_;
    SharedPtr<ui::Element> nothing_;
    Array<SharedPtr<AssistantChatRow>> rows_;
    // rows_와 나란하다.
    Array<AssistantChatGroup> groups_;
    uint64 agentsRevision_ = 0;
    // 에이전트 단추의 툴팁을 마지막으로 정한 때의 값이다.
    uint64 agentTip_ = 0;
    bool agentTipNarrow_ = false;
    usize limit_ = RowStep;
    bool narrow_ = false;
    bool arranged_ = false;
    bool searches_ = false;
};

} // namespace rocks::editor
