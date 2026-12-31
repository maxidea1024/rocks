#pragma once

#include "AgentChangeSummary.h"
#include "AgentFileReversal.h"
#include "AgentLevelReversal.h"
#include "AssistantBlock.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::ui {

class CheckBox;

} // namespace rocks::ui

namespace rocks::editor {

class AssistantCard;

// 끝난 차례가 레벨과 파일에 한 일이다. 이미 적용되어 있다. Undo는 레벨의 것을, Review는 그 가운데
// 고른 것을, Revert는 파일 하나를 되돌린다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.7절).
class AssistantChangesCard final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantChangesCard, AssistantBlock)

public:
    AssistantChangesCard(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantChangesCard() noexcept override;

    Result<void> Build() noexcept override;
    // 상태가 그대로면 다시 짓지 않는다. 레벨을 고칠 때마다 불리기 때문이다.
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    using List = SharedPtr<ui::VerticalStack>;

    // Review에서 고를 수 있는 줄이다.
    struct Choice {
        uint32 actor = 0;
        AgentChangeKey key{};
    };

    // 파일을 읽어 상태를 적는다. 대화가 그대로면 앞에 읽은 것을 쓴다.
    usize AppliedFiles() const noexcept;
    void ReadFiles(const AgentChat& chat, const AgentChatEntry& entry) noexcept;
    uint64 Shape(const AgentChatEntry& entry, const AgentChangeSummary& summary,
                 AgentReversalBlock block, bool open) const noexcept;
    // 접힌 머리에 모든 파일의 늘고 준 줄 수를 보인다. 펼치면 파일마다 있다.
    void ShowCounts(const AgentChatEntry& entry, bool open) noexcept;
    void Fill(const AgentChat& chat, const AgentChatEntry& entry,
              const AgentChangeSummary& summary) noexcept;
    void FillFoot(const AgentChangeSummary& summary, AgentReversalBlock block) noexcept;
    void AddLevel(const AgentChangeSummary& summary, const List& list) noexcept;
    void AddActor(const AgentChangeSummary& summary, const AgentChangeGroup& group,
                  const List& list) noexcept;
    // actor는 이 줄이 속한 Actor다. 레벨에 없으면 0이고 누를 수 없다.
    void AddLine(const AgentChangeSummary& summary, const AgentChangeLine& line, uint32 actor,
                 const List& list) noexcept;
    void AddFiles(const AgentChatEntry& entry, const AgentChangeSummary& summary,
                  const List& list) noexcept;
    void AddUndo(const AgentChangeSummary& summary, AgentReversalBlock block,
                 const SharedPtr<ui::HorizontalStack>& row) noexcept;
    // 레벨과 파일을, 또는 파일 여럿을 한 번에 되돌리는 단추다. 한 번에 할 것이 없으면 없다.
    void AddUndoAll(const AgentChangeSummary& summary, AgentReversalBlock block,
                    const SharedPtr<ui::HorizontalStack>& row) noexcept;
    void AddSelected(const AgentChangeSummary& summary, AgentReversalBlock block,
                     const SharedPtr<ui::HorizontalStack>& row) noexcept;

    // 고르는 칸이다. check가 비면 자리만 차지한다.
    SharedPtr<ui::Element> CheckSpace(const SharedPtr<ui::CheckBox>& check) noexcept;
    SharedPtr<ui::CheckBox> ActorCheck(uint32 actor, const Text& name) noexcept;
    SharedPtr<ui::CheckBox> LineCheck(const AgentChangeKey& key, const Text& name) noexcept;
    ui::CheckState ActorState(uint32 actor) const noexcept;
    bool IsExcluded(const AgentChangeKey& key) const noexcept;
    void Exclude(const AgentChangeKey& key, bool excluded) noexcept;
    void ShowSelected() noexcept;
    void SetReviewing(bool reviewing) noexcept;

    uint64 entry_;
    SharedPtr<AssistantCard> card_;
    SharedPtr<ui::Frame> body_;
    SharedPtr<ui::Frame> foot_;
    Array<AgentFileState> files_;
    Array<Choice> choices_;
    Array<AgentChangeKey> excluded_;
    SharedPtr<ui::Button> undoSelected_;
    SharedPtr<ui::TextLabel> selectedText_;
    uint64 shape_ = 0;
    uint64 filesSeen_ = 0;
    bool isBuilt_ = false;
    // 일하는 동안에는 파일도 되돌리지 않는다.
    bool isWorking_ = false;
    bool isReviewing_ = false;
    bool canUndoSelected_ = false;
};

} // namespace rocks::editor
