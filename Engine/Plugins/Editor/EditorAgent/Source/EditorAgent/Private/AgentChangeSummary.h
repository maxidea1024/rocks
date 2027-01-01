#pragma once

#include "AgentLevelChange.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 줄 하나를 지금 되돌릴 수 있는지다(AgentLevelReversal::Judge).
enum class AgentChangeState : uint8 {
    Unknown,      // 기록에서 찾지 못했다
    Applied,      // 되돌릴 수 있다
    Reversed,     // 카드나 도구가 되돌렸다. 다시 적용할 수 있다
    Undone,       // 사용자가 명령 기록의 undo로 되돌렸다. 기록의 redo로 돌아온다
    EditedLater,  // 뒤에 다른 편집이 고쳤다
    RemovedLater, // 뒤에 다른 편집이 지웠다
    ObjectKept    // 만든 객체를 남기므로 함께 남는다
};

// 명령 기록의 자리다(ReversalItem). 고르고 빼는 단위다.
struct AgentChangeKey {
    ObjectHandle object{};
    Guid slot{};

    friend bool operator==(const AgentChangeKey&, const AgentChangeKey&) noexcept = default;
};

// 화면의 한 줄이다. 같은 필드를 여러 번 고쳤으면 first의 before에서 last의 after로 바뀐 것이다.
struct AgentChangeLine {
    AgentChangeKey Key() const noexcept {
        return {last->target, last->slot};
    }

    const AgentLevelChange* first = nullptr;
    const AgentLevelChange* last = nullptr;
    AgentChangeState state = AgentChangeState::Unknown;
};

// Actor 하나에 한 일이다.
struct AgentChangeGroup {
    explicit AgentChangeGroup(Allocator& allocator) noexcept : lines(allocator) {
    }

    // Actor를 만들었거나 지웠는지다. 그러면 줄은 그것 하나다.
    bool IsWhole() const noexcept {
        return kind == AgentLevelChangeKind::Created || kind == AgentLevelChangeKind::Deleted;
    }

    uint32 actor = 0;
    // 이름과 타입을 읽을 변경이다.
    const AgentLevelChange* named = nullptr;
    AgentLevelChangeKind kind = AgentLevelChangeKind::Edited;
    Array<AgentChangeLine> lines;
};

// 차례 하나가 레벨에 한 일을 화면의 줄로 묶은 것이다(Docs/Design/EditorAgent/02-AssistantChat.ko.md
// 2.7절). 카드와 단추의 수는 모두 이 줄을 센다.
//
// 사용 예:
//   AgentChangeSummary summary(allocator);
//   if (summary.Build(entry.edits.View())) { reversal.Judge(entry.edits.View(), summary); }
//
// Build에 준 편집을 가리키므로 그것보다 오래 쓰지 않는다.
class AgentChangeSummary final {
public:
    explicit AgentChangeSummary(Allocator& allocator) noexcept
        : allocator_(allocator), groups_(allocator) {
    }

    // 실패는 할당 오류다.
    Result<void> Build(Span<const AgentLevelEditRecord> edits) noexcept;

    Span<AgentChangeGroup> Groups() noexcept {
        return groups_.View();
    }

    Span<const AgentChangeGroup> Groups() const noexcept {
        return groups_.View();
    }

    // key의 줄 가운데 상태가 아직 Unknown인 것에 state를 적는다.
    void Mark(const AgentChangeKey& key, AgentChangeState state) noexcept;
    usize LineCount() const noexcept;
    // 값을 고친 줄의 수다.
    usize FieldCount() const noexcept;
    usize Count(AgentChangeState state) const noexcept;

    // 적지 못해 수만 아는 변경이다.
    usize More() const noexcept {
        return more_;
    }

private:
    AgentChangeGroup* Group(uint32 actor) noexcept;

    Allocator& allocator_;
    Array<AgentChangeGroup> groups_;
    usize more_ = 0;
};

} // namespace rocks::editor
