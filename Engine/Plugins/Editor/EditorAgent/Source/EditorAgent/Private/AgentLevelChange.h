#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

enum class AgentLevelChangeKind : uint8 {
    Edited,
    Created,
    Deleted,
    Attached
};

// 에이전트가 레벨에서 바꾼 것 하나다. 사용자에게 보이고 저장하는 사본이라 객체를 붙들지 않는다.
struct AgentLevelChange {
    explicit AgentLevelChange(Allocator& allocator) noexcept
        : name(allocator), type(allocator), part(allocator), field(allocator), before(allocator),
          after(allocator) {
    }

    AgentLevelChangeKind kind = AgentLevelChangeKind::Edited;
    // 고친 Actor의 번호다(AgentObjectIds).
    uint32 actor = 0;
    // 고친 객체의 번호다. Actor 자신이면 actor와 같다.
    uint32 object = 0;
    String name;
    String type;
    // 고친 컴포넌트의 이름이다. Actor 자신이면 비어 있다.
    String part;
    // Edited에서만 쓴다.
    String field;
    String before;
    String after;
    // 명령 기록의 자리다(ReversalItem). 되돌릴 때 이것으로 잇는다. 저장하지 않는다.
    ObjectHandle target{};
    Guid slot{};
};

// `edit` 한 번이 한 일이다. undo 하나와 같다.
struct AgentLevelEditRecord {
    explicit AgentLevelEditRecord(Allocator& allocator) noexcept
        : title(allocator), changes(allocator) {
    }

    // 명령 기록의 거래 번호다(TransactionHistory). 바꾼 것이 없으면 0이다.
    uint64 transaction = 0;
    // 편집한 World다(AgentTools::WorldSerial). 저장하지 않으므로 읽어 온 것은 0이고 되돌릴 수 없다.
    uint64 world = 0;
    String title;
    Array<AgentLevelChange> changes;
    // 적지 못한 것의 수다(MaxChanges를 넘었다).
    uint32 more = 0;

    static constexpr usize MaxChanges = 200;
};

} // namespace rocks::editor
