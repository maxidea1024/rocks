#pragma once

#include "AgentChangeSummary.h"
#include "AgentChatEntry.h"
#include "AgentFileReversal.h"
#include "AgentLevelReversal.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 대화의 요소가 창에 시키는 일이다. 요소는 대화를 직접 바꾸지 않는다. 단추를 누른 자리에서 화면을
// 다시 만들면 누른 단추가 그 안에서 사라지므로, 여기서는 대화만 바꾸고 화면은 다음 프레임에
// 맞춘다.
//
// 번호는 AgentChat의 것이다. 이미 없어진 것이면 아무 일도 없다.
class AssistantActions {
public:
    virtual void SetFold(uint64 entry, AgentChatFold fold) noexcept = 0;
    virtual void SetCardFold(uint64 entry, AgentChatFold fold) noexcept = 0;

    virtual void Answer(uint64 request, usize answer, StringView note) noexcept = 0;
    virtual void SetQuestionAnswer(uint64 request, usize question, StringView text) noexcept = 0;

    virtual void Copy(StringView text) noexcept = 0;
    // 답 하나를 이룬 글을 모두 복사한다.
    virtual void CopyAnswer(uint64 turn) noexcept = 0;
    // 보낸 글을 입력 칸으로 옮긴다.
    virtual void EditMessage(uint64 entry) noexcept = 0;
    // 같은 말을 다시 보낸다. undoFirst면 그 차례가 레벨에 한 일을 먼저 되돌린다.
    virtual void Retry(uint64 turn, bool undoFirst) noexcept = 0;
    virtual bool CanRetry(uint64 turn) const noexcept = 0;
    // 되돌릴 레벨 변경이 그 차례에 있는지다.
    virtual bool HasUndoableChanges(uint64 turn) const noexcept = 0;

    // Changes 항목의 레벨 편집을 지금 되돌릴 수 있는지를 summary의 줄마다 적는다.
    virtual AgentReversalBlock JudgeChanges(uint64 entry, AgentChangeSummary& summary) noexcept = 0;
    // excluded가 아닌 것을 되돌린다.
    virtual void UndoChanges(uint64 entry, Span<const AgentChangeKey> excluded) noexcept = 0;
    // 되돌린 것을 다시 적용한다.
    virtual void RedoChanges(uint64 entry) noexcept = 0;
    // JudgeChanges와 FileState의 답이 바뀌었을 수 있을 때마다 다른 수다.
    virtual uint64 ChangesStamp() const noexcept = 0;
    virtual AgentFileState FileState(uint64 entry, usize file) const noexcept = 0;
    // 파일을 고치기 전의 내용으로 되돌린다. reapplies면 되돌린 것을 다시 적용한다.
    virtual void RevertFile(uint64 entry, usize file, bool reapplies) noexcept = 0;
    // 레벨에서 고르고 카메라를 옮긴다. id는 AgentObjectIds의 번호다.
    virtual void ShowObject(uint32 id) noexcept = 0;
    virtual void OpenFile(StringView path) noexcept = 0;
    virtual void OpenLink(StringView href) noexcept = 0;
    // 답의 링크(rocks:12, /Game/…)가 가리키는 것이 지금도 있는지다. 다른 링크면 참이다.
    virtual bool LinkExists(StringView href) const noexcept = 0;
    // LinkExists의 답이 바뀌었을 수 있을 때마다 다른 수다.
    virtual uint64 LinksStamp() const noexcept = 0;
    // 객체는 레벨에서, 에셋은 Asset Browser에서 한꺼번에 고른다. 없어진 것은 뺀다.
    virtual void SelectLinks(Span<const StringView> hrefs) noexcept = 0;

    // 대화는 그대로인데 화면만 다시 맞춰야 할 때다.
    virtual void RefreshSoon() noexcept = 0;
    virtual void Reconnect() noexcept = 0;
    virtual void OpenLog() noexcept = 0;
    virtual void OpenSettings() noexcept = 0;

protected:
    ~AssistantActions() = default;
};

} // namespace rocks::editor
