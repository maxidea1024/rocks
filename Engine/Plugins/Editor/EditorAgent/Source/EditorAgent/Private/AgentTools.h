#pragma once

#include "AgentChanges.h"
#include "AgentEditor.h"
#include "AgentLevelChange.h"
#include "AgentLevelReversal.h"
#include "AgentObjectIds.h"
#include "AgentToolHost.h"
#include "AgentViewQueue.h"

#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/Allocator.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>

namespace rocks::editor {

// 에이전트에게 주는 도구들이다(Docs/Design/EditorAgent). 토큰을 아끼려고 도구 수를 적게 두고,
// 결과는 짧은 줄 글로 쓴다. 모든 결과 끝에 그 에이전트가 마지막으로 본 뒤 바뀐 것(사용자의 편집,
// 선택, 새 오류)을 붙이므로 에이전트가 상태를 되풀이해 묻지 않아도 된다.
//
// 사용 예:
//   AgentTools tools(allocator);
//   tools.SetEditor({.levels = services.levels, ...});   // 프레임마다
//   tools.Call({.connection = connection, .name = "state"}, out);
//
// 게임 스레드 전용이다. SetEditor로 준 세션을 부수기 전에 SetEditor({})를 부른다.
class AgentTools final : public AgentToolHost, private EditorWorldSourceListener {
public:
    explicit AgentTools(Allocator& allocator) noexcept;
    ~AgentTools() noexcept;
    AgentTools(const AgentTools&) = delete;
    AgentTools& operator=(const AgentTools&) = delete;

    // 지금 에디터를 알린다. 같으면 아무 일도 없다.
    void SetEditor(const AgentEditor& editor) noexcept;
    // 끊긴 연결을 잊는다.
    void Forget(uint64 connection) noexcept;

    Span<const AgentTool> Tools() const noexcept override;
    void WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept override;
    AgentCallStatus Call(const AgentCall& call, StringBuilderBase& out) noexcept override;

    // 기다리던 그림을 나아가게 하고 끝난 답을 finished 뒤에 붙인다. 프레임마다 부른다. now는
    // 커지기만 하는 ms다.
    void UpdateViews(uint64 now, Array<AgentFinishedCall>& finished) noexcept;
    bool HasViews() const noexcept {
        return !views_.IsEmpty();
    }

    // 미룬 부름을 거둔다.
    void Cancel(uint64 ticket) noexcept override;

    // name의 도구다. 없으면 nullptr이다.
    static const AgentTool* FindTool(StringView name) noexcept;
    // 사용자가 끌거나 고치는 중이라 지금은 레벨을 고칠 수 없는지다. 곧 끝난다.
    bool IsUserEditing() const noexcept;
    // 레벨을 고치는 부름이 하려는 일을 사용자에게 보일 글로 쓴다. title은 undo에 남을 이름이다.
    void Describe(const AgentCall& call, String& title, StringBuilderBase& lines) noexcept;

    // 마지막 Call이 레벨에 한 일이다. 바꾸지 않았으면 transaction이 0이다. 가져가도 된다.
    AgentLevelEditRecord& LastEdit() noexcept {
        return lastEdit_;
    }

    // World가 바뀔 때마다 오른다.
    uint64 WorldSerial() const noexcept {
        return world_;
    }

    AgentObjectIds& Ids() noexcept {
        return ids_;
    }

    // 지금 레벨에서 차례의 편집을 되돌리는 것이다. 쓸 때마다 만든다.
    AgentLevelReversal Reversal() noexcept {
        return AgentLevelReversal(allocator_, editor_, world_);
    }

    // 되돌릴 수 있는 것이 바뀌었을 때마다 다른 수다. 사용자가 끄는 동안에는 바뀌지 않는다.
    uint64 ReversalStamp() const noexcept;

    bool IsTryoutRunning() const noexcept;

private:
    // 연결 하나가 어디까지 봤는지다.
    struct Seen {
        uint64 cursor = 0;
        uint64 selection = 0;
        uint64 log = 0;
        uint64 world = 0;
    };

    using Handler = bool (AgentTools::*)(const AgentCall& call, StringBuilderBase& out) noexcept;

    // 연결 하나가 지금 World에서 한 거래다.
    struct Done {
        uint64 connection = 0;
        uint64 transaction = 0;
    };

    struct Entry {
        AgentTool tool;
        Handler handler;
        bool needsLevel;
        bool notes; // 결과 뒤에 바뀐 것을 붙이는지다
    };

    static const Entry Entries[];

    bool State(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool Find(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool Get(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool Edit(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool Select(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool Undo(const AgentCall& call, StringBuilderBase& out) noexcept;
    // 답을 미루고 views_에 넣는다.
    bool View(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool Assets(const AgentCall& call, StringBuilderBase& out) noexcept;
    bool ReadLog(const AgentCall& call, StringBuilderBase& out) noexcept;

    // undo 도구가 되돌리거나 다시 할 거래다. 이 대화나 연결이 한 것 가운데 고른다. 없으면 0이고
    // 까닭을 why에 쓴다.
    uint64 NextDone(const AgentCall& call, bool redo, StringBuilderBase& why) noexcept;
    void WriteDigest(StringBuilderBase& out) noexcept;
    void WriteActors(StringBuilderBase& out) noexcept;
    void WriteSelection(StringBuilderBase& out) noexcept;
    void WriteNotes(uint64 connection, StringBuilderBase& out) noexcept;
    void WriteObject(ObjectHandle object, bool all, StringBuilderBase& out) noexcept;
    // connection이 지금까지를 모두 본 것으로 한다.
    void MarkSeen(uint64 connection) noexcept;
    Seen SeenBy(uint64 connection) noexcept;
    // 열린 World를 듣고 있게 한다. 열린 레벨이 없으면 거짓이다.
    bool Follow() noexcept;
    ObjectHandle ObjectOf(JsonValue id, StringBuilderBase& why) noexcept;
    void PullLog() noexcept;

    void OnWorldReleasing(EditorWorldSource& source) noexcept override;
    void OnWorldChanged(EditorWorldSource& source) noexcept override;

    Allocator& allocator_;
    AgentEditor editor_{};
    AgentObjectIds ids_;
    AgentChanges changes_;
    HashMap<uint64, Seen> seen_;
    AgentLevelEditRecord lastEdit_;
    Array<Done> done_;
    AgentViewQueue views_;
    // 지금 부른 것의 답을 미뤘다.
    bool deferred_ = false;
    bool following_ = false;
    uint64 world_ = 1; // World가 바뀔 때마다 오른다
    // 로그 기록의 끝쪽이다. 로그 도구와 새 오류 알림이 함께 본다.
    Array<RingLogEntry> log_;
    uint64 logEpoch_ = 0;
    uint64 lastLog_ = 0;
};

} // namespace rocks::editor
