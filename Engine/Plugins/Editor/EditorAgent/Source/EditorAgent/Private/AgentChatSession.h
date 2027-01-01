#pragma once

#include "AgentChat.h"
#include "AgentChatJournal.h"
#include "AgentChatLink.h"
#include "AgentChatRecord.h"
#include "AgentChatStore.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <UiFramework/Lists/ListPlace.h>

namespace rocks::editor {

// 대화에 말할 수 있는지와 아니면 그 까닭이다.
enum class AgentChatAccess : uint8 {
    Open,
    OtherEditor,  // 다른 에디터가 쓰고 있다
    NewerVersion, // 더 새 에디터가 적은 대화다
    Unreadable,   // 기록을 읽지 못했다
    OtherAgent    // 답하던 에이전트가 없거나 명령이 바뀌었다
};

// 대화가 바깥에서 얻는 것이다(AgentChatLibrary가 채운다).
struct AgentChatSessionHooks {
    using MakeLink = Delegate<Result<UniquePtr<AgentChatLink>>()>;
    using Prepare = Delegate<AgentChatProblem(const AgentChatRecord&, AgentChatCommand&)>;

    MakeLink makeLink;
    Prepare prepare;
    AgentChatClock clock = AgentChatClock::System();
};

// 목록의 대화 하나다. 내용은 처음 열 때 읽고, 그 뒤로 대화가 일어나는 대로 디스크에 덧붙인다. 한
// 번도 말하지 않은 대화는 디스크에 두지 않는다. 보내지 못하고 기다리는 말도 적어 둔다.
//
// 게임 스레드 전용이다. store와 hooks는 이 객체보다 오래 산다.
class AgentChatSession final : private AgentChatJournal {
public:
    // 되돌리려고 적어 두는 파일 내용의 상한이다(대화 하나).
    static constexpr usize MaxKeptFileBytes = usize{50} << 20;

    // 디스크에 있는 대화면 isSaved가 참이다.
    AgentChatSession(Allocator& allocator, AgentChatStore& store,
                     const AgentChatSessionHooks& hooks, AgentChatRecord&& record,
                     bool isSaved) noexcept;
    ~AgentChatSession() noexcept override;
    AgentChatSession(const AgentChatSession&) = delete;
    AgentChatSession& operator=(const AgentChatSession&) = delete;

    const AgentChatRecord& Record() const noexcept {
        return record_;
    }

    // 내용을 읽어 대화를 만든다. 이미 열었으면 아무 일도 없다. 실패는 할당 오류다. 기록을 읽지
    // 못해도 성공이고 Access가 까닭이다.
    Result<void> Open() noexcept;

    // Open 전이면 nullptr이다.
    AgentChat* Chat() noexcept {
        return chat_.Get();
    }

    const AgentChat* Chat() const noexcept {
        return chat_.Get();
    }

    AgentChatAccess Access() const noexcept {
        return access_;
    }

    void SetAccess(AgentChatAccess access) noexcept {
        access_ = access;
    }

    bool IsSaved() const noexcept {
        return saved_;
    }

    // 다른 에디터가 놓았으면 이 에디터가 맡고, 그동안 바뀐 내용을 다시 읽는다. 아직 쓰고 있으면
    // Busy이고 그대로다.
    Result<void> TakeOver() noexcept;
    // 답할 에이전트를 바꾼다. 새 에이전트는 앞 대화를 모르므로 다음 말이 새 세션이다.
    void Adopt(StringView agent, StringView command) noexcept;
    // 다른 에디터가 쓰고 있으면 거짓이고 그대로다.
    bool Rename(StringView title) noexcept;
    bool SetPinned(bool pinned) noexcept;
    // 프로그램을 끝내고 디스크에서 지운다. 다른 에디터가 쓰고 있으면 거짓이다.
    bool Erase() noexcept;

    // 디스크에 다 적힌 그림을 메모리에서 내린다. 매 프레임 불러도 된다.
    void DropSavedPictures() noexcept;

    // 지금 도는 프로그램의 토큰인지다.
    bool Owns(StringView token) const noexcept;

    // 이어진 도구 연결이다. 0이면 없다.
    uint64 connection = 0;
    // 지금 프로그램이 도구 연결을 한 번이라도 했는지와, 하지 못한 것을 대화에 적었는지다.
    bool wasConnected = false;
    bool toldNoEditor = false;
    // 지금 프로그램을 띄운 때다(ms).
    uint64 startedAt = 0;
    // 사용자가 다시 잇게 한 때다(ms). 하지 않았거나 이어졌으면 0이다.
    uint64 reconnectedAt = 0;
    // 사용자가 보던 자리다. 비면 맨 아래다. 저장하지 않는다.
    Optional<ui::ListPlace> place;
    // 연 뒤로 일하는 것을 보았는지다. 디스크에서 읽은 차례와 가른다.
    bool wasWorking = false;
    // 기다리는 말을 보내도 되는지다. 차례가 멈추거나 실패하면 거짓이 된다.
    bool mayContinue = false;
    // 쉬기 시작한 때다(ms). 일하는 중이면 0이다.
    uint64 idleSince = 0;

    // 받아 적은 선택 목록의 AgentChat::OptionsRevision이다.
    uint64 optionsSeen = 0;

    // 사용자와 에이전트가 한 말에 text가 있는지다. 아직 읽지 않았으면 isRead가 거짓이다.
    bool Contains(StringView text, bool& isRead) const noexcept;
    // 찾기에 쓸 글을 읽는다. 이미 읽었으면 아무 일도 없다.
    void ReadWords() noexcept;

private:
    // 디스크에 적는 중인 그림이다.
    struct SavingPicture {
        uint64 entry = 0;
        uint64 ticket = 0;
        usize index = 0;
        usize byteCount = 0;
    };

    AgentChatProblem Prepare(AgentChatCommand& command) noexcept;
    void OnEntry(const AgentChat& chat, const AgentChatEntry& entry) noexcept override;
    void OnTurn(const AgentChat& chat, const AgentChatTurn& turn) noexcept override;
    void OnInfo(const AgentChat& chat) noexcept override;
    void OnWaiting(const AgentChat& chat) noexcept override;
    Result<void> ReadPicture(uint64 entry, usize index, Array<uint8>& out) noexcept override;
    void SavePictures(const AgentChatEntry& entry) noexcept;
    // 디스크에 처음 적는다. 그 뒤로 다른 에디터가 맡지 못한다. 이미 적었으면 아무 일도 없다.
    void StartRecord(DateTime when) noexcept;
    void Save() noexcept;
    // 열지 않은 대화의 기록을 고친다. 그동안만 잠근다. 다른 에디터가 고쳤을 수 있으므로 다시 읽은
    // 것에 change를 한다.
    template <typename Change>
    bool ChangeClosed(Change&& change) noexcept;
    void AddWords(const AgentChatEntry& entry) noexcept;

    Allocator& allocator_;
    AgentChatStore& store_;
    const AgentChatSessionHooks& hooks_;
    AgentChatRecord record_;
    AgentChatAccess access_ = AgentChatAccess::Open;
    platform::FileLock lock_;
    // link_가 chat_보다 오래 산다.
    UniquePtr<AgentChatLink> link_;
    UniquePtr<AgentChat> chat_;
    String token_;
    // 찾기에 쓰는 글이다.
    String words_;
    Array<SavingPicture> saving_;
    usize keptFileBytes_ = 0;
    bool wordsRead_ = false;
    bool saved_ = false;
};

} // namespace rocks::editor
