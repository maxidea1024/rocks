#pragma once

#include "AgentChatEntry.h"
#include "AgentChatTurn.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::editor {

class AgentChat;

// 대화가 일어나는 대로 적어 두는 곳이다. 항목은 다 쓴 뒤 한 번 온다.
//
// 게임 스레드에서 불린다. 디스크에 쓰는 일로 막지 않는다.
class AgentChatJournal {
public:
    virtual ~AgentChatJournal() noexcept = default;

    virtual void OnEntry(const AgentChat& chat, const AgentChatEntry& entry) noexcept = 0;
    // 차례가 시작할 때와 끝날 때 온다.
    virtual void OnTurn(const AgentChat& chat, const AgentChatTurn& turn) noexcept = 0;
    // 제목, 대화 ID, 고른 선택이 바뀌었다.
    virtual void OnInfo(const AgentChat& chat) noexcept = 0;
    // 기다리는 말(AgentChat::Waiting)이 바뀌었다.
    virtual void OnWaiting(const AgentChat& chat) noexcept = 0;

    // entry 항목의 index번째 그림을 out에 읽는다. 적어 두지 않았으면 NotFound다.
    virtual Result<void> ReadPicture(uint64 entry, usize index, Array<uint8>& out) noexcept {
        static_cast<void>(entry);
        static_cast<void>(index);
        static_cast<void>(out);
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

} // namespace rocks::editor
