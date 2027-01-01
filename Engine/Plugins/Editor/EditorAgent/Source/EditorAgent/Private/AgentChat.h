#pragma once

#include "AgentChatAcpDialect.h"
#include "AgentChatAttachment.h"
#include "AgentChatClaudeDialect.h"
#include "AgentChatClock.h"
#include "AgentChatEntry.h"
#include "AgentChatGate.h"
#include "AgentChatJournal.h"
#include "AgentChatLink.h"
#include "AgentChatRecord.h"
#include "AgentChatRequest.h"
#include "AgentChatSignal.h"
#include "AgentChatTurn.h"
#include "AgentChatWaiting.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 대화를 시작할 수 없는 까닭이다.
enum class AgentChatProblem : uint8 {
    None,
    TurnedOff,     // 프로젝트가 플러그인을 껐다
    NotListening,  // 에디터가 에이전트의 연결을 받지 못한다
    BridgeMissing, // RocksAgent가 없다
    NotInstalled,  // 에이전트 프로그램을 찾지 못했다
    NotAllowed,    // 이 프로그램을 실행해도 되는지 사용자가 아직 정하지 않았다
    Failed         // 명령을 만들지 못했다
};

// 에이전트와 나누는 대화 하나다. 화면과 따로 살아서 창을 닫았다 열어도 이어지고, 쓰던 글과 펼친
// 자리도 여기에 둔다.
//
// 프로그램은 첫 말(또는 WarmUp)에 띄우고 대화 동안 켜 둔다. 그래서 에디터 연결과 "지난번 뒤로
// 바뀐 것"이 이어지고 앞 글을 다시 보내지 않는다. 프로그램이 끝났으면 다음 말에 같은 대화로 다시
// 띄운다.
//
// 차례는 하나씩 돈다. 일하는 동안 보낸 말은 기다렸다가 차례가 정상으로 끝나면 하나씩 간다.
// 멈추거나 실패하면 기다리던 말은 남고, 사용자가 다시 보낼 때 이어진다.
//
// 게임 스레드 전용이다. link와 journal은 이 객체보다 오래 산다.
//
// 사용 예:
//   AgentChat chat(allocator, link, AgentChat::Prepare::CreateRaw(this, &Service::PrepareChat));
//   (void)chat.Send("Put a lamp above the crate", {});
//   chat.Update();   // 프레임마다. Revision이 바뀌면 화면을 고친다
class AgentChat final {
public:
    // 띄울 명령을 채운다. command.session과 command.bypass는 대화가 채워서 준다.
    using Prepare = Delegate<AgentChatProblem(AgentChatCommand& command)>;
    // 에디터가 물은 것의 답이다. 거두면 Reject로 온다.
    using Answered = Delegate<void(AgentChatAnswerRole role, StringView note)>;

    AgentChat(Allocator& allocator, AgentChatLink& link, Prepare&& prepare,
              const AgentChatClock& clock = AgentChatClock::System()) noexcept;
    ~AgentChat() noexcept;
    AgentChat(const AgentChat&) = delete;
    AgentChat& operator=(const AgentChat&) = delete;

    void SetJournal(AgentChatJournal* journal) noexcept;

    // ---- 말하기 ----

    // 사용자의 말을 보낸다. 일하는 중이면 기다리게 한다. 빈 말이거나 시작할 수 없으면 거짓이고
    // 대화는 그대로다. 시작할 수 없는 까닭은 Problem이다. 참이면 attachments를 가져간다.
    bool Send(StringView text, Array<AgentChatAttachment>&& attachments) noexcept;
    // 지금 보내지 않고 기다리게 한다. 쉬는 중이어도 SendWaiting을 불러야 간다.
    bool Enqueue(StringView text, Array<AgentChatAttachment>&& attachments) noexcept;
    // 기다리던 첫 말을 보낸다. 쉬는 중이 아니거나 기다리는 말이 없으면 거짓이다.
    bool SendWaiting() noexcept;
    // 기다리던 말을 뺀다. 돌려준 것은 부른 쪽이 고쳐 쓸 수 있다.
    bool TakeWaiting(uint64 number, AgentChatWaiting& taken) noexcept;
    // 조용한 에이전트를 더 기다린다. SilentFor가 0부터 다시 간다.
    void KeepWaiting() noexcept;
    // 대화 밖에서 안 문제를 마지막 차례에 적는다.
    void Report(AgentChatFault fault, StringView text) noexcept;
    // 다음 말의 문맥에 한 줄을 붙인다(예: 되돌린 사실).
    void Note(StringView line) noexcept;
    // 말하기 전에 프로그램을 띄워 고를 것의 목록을 받는다. 이미 돌고 있으면 아무 일도 없다.
    void WarmUp() noexcept;
    // 답을 그만 받는다. 대화는 남고 다음 말이 이어진다. 그만하라는 말을 받는 에이전트는 하던 일을
    // 정리하고 끝내므로 잠시 더 기다린다. 한 번 더 부르면 바로 프로그램을 끝낸다.
    void Stop() noexcept;
    // 프로그램을 바로 끝낸다. 대화는 남고 다음 말이 이어진다.
    void EndNow() noexcept;
    // 온 사건을 처리한다.
    void Update() noexcept;

    // 거절의 까닭을 전할 말이 기다리는데 에이전트가 그 거절 때문에 차례를 끝냈는지다. 사용자가
    // 멈춘 것이 아니므로 기다리는 말을 보내도 된다.
    bool EndedByDecline() const noexcept;

    // 처리하지 않은 사건이 있는지다.
    bool HasEvents() const noexcept {
        return link_.HasEvents();
    }

    // 이 대화의 에이전트가 레벨을 고쳤다. 차례가 끝나면 Changes 항목으로 보인다.
    void AddLevelEdit(AgentLevelEditRecord&& edit) noexcept;
    // 도구가 에이전트에게 준 그림이다. 그 도구의 줄에 보인다. tool이 비면(에이전트가 ID를 알리지
    // 않았다) 아직 그림이 없는 첫 view다. 그런 도구가 없으면 아무 일도 없다.
    void AddToolPicture(StringView tool, Span<const uint8> png) noexcept;
    // entry 항목의 index번째 그림(PNG)을 빈 out에 복사한다. 메모리에 없으면 디스크에서 읽는다.
    // 그림이 아니거나 파일이 없으면 NotFound다.
    Result<void> CopyPicture(uint64 entry, usize index, Array<uint8>& out) const noexcept;
    // 디스크에 적은 그림을 메모리에서 내린다. 아직 보내지 않은 말의 것이면 거짓이고 그대로다.
    bool DropPicture(uint64 entry, usize index) noexcept;
    // 이 대화가 그 World에서 한 거래를 이른 것부터 out 뒤에 붙인다. 실패는 할당 오류다.
    Result<void> CopyLevelTransactions(uint64 world, Array<uint64>& out) const noexcept;
    // Changes 항목을 되돌렸다고 적는다. 다시 한 것이면 거짓을 준다.
    void SetReverted(uint64 entry, bool reverted) noexcept;

    // ---- 물음과 선택 ----

    // number의 물음에 answer번째로 답한다. 이미 끝난 물음이면 아무 일도 없다. 거절하며 적은 까닭을
    // 받을 자리가 없는 에이전트(ACP)에게는 까닭을 기다리는 말의 맨 앞에 넣는다.
    void Answer(uint64 number, usize answer, StringView note) noexcept;
    // Question의 답을 적어 둔다. Answer를 불러야 간다.
    void SetQuestionAnswer(uint64 number, usize question, StringView text) noexcept;
    // 에디터가 사용자에게 묻는다. 답은 answered로 오고, 돌려준 번호로 거둘 수 있다. 0이면 묻지
    // 못했다(answered는 불리지 않는다).
    uint64 Ask(AgentChatRequest&& request, Answered&& answered) noexcept;
    void Withdraw(uint64 number) noexcept;
    // 선택을 바꾼다. 프로그램이 돌면 그쪽이 받아들일 때 바뀌고, 아니면 다음에 띄울 때 전한다.
    // Bypass로 가거나 거기서 나오는 것은 프로그램을 다시 띄워야 하므로 쉬는 중에만 된다.
    bool Choose(StringView option, StringView value) noexcept;
    // 바꾸는 중인 선택인지다.
    bool IsChoosing(StringView option) const noexcept;
    // 앞서 받은 목록이다. 프로그램이 새 목록을 줄 때까지 보인다.
    void SetOptions(Array<AgentChatOption>&& options) noexcept;
    // option에서 사용자가 고른 값이다. 고르지 않았으면 비었다.
    StringView WantedValue(StringView option) const noexcept;
    // 사용자가 고른 것을 모두 out 뒤에 붙인다. Bypass는 넣지 않는다. 실패는 할당 오류다.
    Result<void> CopyPicks(Array<AgentChatPick>& out) const noexcept;
    // 에이전트가 목록을 줄 때마다 커진다. 0이면 아직 받지 못했다.
    uint64 OptionsRevision() const noexcept {
        return optionsRevision_;
    }

    // 레벨을 고치려는 부름을 어떻게 할지다.
    AgentChatGate Gate() const noexcept;

    // ---- 보이는 것 ----

    Span<const AgentChatEntry> Entries() const noexcept {
        return entries_.View();
    }

    Span<const AgentChatTurn> Turns() const noexcept {
        return turns_.View();
    }

    Span<const AgentChatWaiting> Waiting() const noexcept {
        return waiting_.View();
    }

    Span<const AgentChatRequest> Requests() const noexcept {
        return requests_.View();
    }

    Span<const AgentChatOption> Options() const noexcept {
        return options_.View();
    }

    const AgentChatOption* Option(StringView id) const noexcept;
    const AgentChatEntry* Entry(uint64 number) const noexcept;
    const AgentChatTurn* Turn(uint64 number) const noexcept;
    void SetFold(uint64 entry, AgentChatFold fold) noexcept;
    void SetCardFold(uint64 entry, AgentChatFold fold) noexcept;

    // 끝나지 않은 차례가 있는지다.
    bool IsWorking() const noexcept {
        return !turns_.IsEmpty() && turns_.Last().IsOpen();
    }

    bool IsStopping() const noexcept {
        return IsWorking() && turns_.Last().state == AgentChatTurnState::Stopping;
    }

    // 마지막 차례의 상태다. 차례가 없으면 Completed다.
    AgentChatTurnState LastState() const noexcept {
        return turns_.IsEmpty() ? AgentChatTurnState::Completed : turns_.Last().state;
    }

    bool IsRetrying() const noexcept {
        return retrying_;
    }

    bool IsRunning() const noexcept {
        return link_.IsRunning();
    }

    // 프로그램이 아직 고를 것을 알려 주지 않았다.
    bool IsStarting() const noexcept {
        return link_.IsRunning() && !ready_;
    }

    // 마지막 소식 뒤로 지난 ms다. 쉬는 중이면 0이다.
    uint64 SilentFor() const noexcept;
    bool TakesImages() const noexcept;
    bool CanResume() const noexcept;

    AgentChatProblem Problem() const noexcept {
        return problem_;
    }

    // 띄우려던 프로그램과 그 폴더다. Problem이 NotAllowed일 때 사용자에게 보인다.
    StringView ProgramShown() const noexcept {
        return programShown_.View();
    }

    StringView ProgramFolder() const noexcept {
        return directory_.View();
    }

    void ClearProblem() noexcept;

    // 제목이다. 비면 아직 정하지 않았다.
    StringView Title() const noexcept {
        return title_.View();
    }

    bool IsTitleByUser() const noexcept {
        return titleByUser_;
    }

    // 사용자가 정한 제목은 에이전트가 바꾸지 않는다. 빈 글이면 다시 저절로 정한다.
    void Rename(StringView title) noexcept;

    // 에이전트가 기억하는 대화의 ID다.
    StringView Session() const noexcept {
        return session_.View();
    }

    // 다른 에이전트가 잇는다. 프로그램을 끝내고 다음 말을 새 세션으로 시작한다. 보이던 글은 남는다.
    void ForgetSession() noexcept;

    // 문맥이 찬 정도다. 모르면 둘 다 0이다.
    uint64 ContextUsed() const noexcept {
        return contextUsed_;
    }

    uint64 ContextSize() const noexcept {
        return contextSize_;
    }

    // 보이는 것이 바뀔 때마다 커진다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 끝난 차례를 사용자가 아직 보지 않았는지다.
    bool IsUnseen() const noexcept {
        return unseen_;
    }

    void MarkSeen() noexcept {
        unseen_ = false;
    }

    // 쓰다 만 글이다. 화면이 바꾼다.
    AgentChatWaiting& Draft() noexcept {
        return draft_;
    }

    // ---- 되살리기 ----

    // 저장해 둔 것으로 채운다. 빈 대화에만 부른다. 끝나지 않은 차례는 Interrupted로 닫는다.
    void Restore(Array<AgentChatTurn>&& turns, Array<AgentChatEntry>&& entries, StringView session,
                 StringView title, bool titleByUser) noexcept;
    // 보내지 못하고 남은 말이다. Restore 다음에 부른다. 사용자가 다시 보낼 때까지 기다린다.
    void RestoreWaiting(Array<AgentChatWaiting>&& waiting) noexcept;

private:
    // 에디터가 물은 것의 답을 받을 곳이다.
    struct Asked {
        uint64 number = 0;
        Answered answered;
    };

    // 사용자가 고른 선택이다. 프로그램을 띄울 때마다 전한다.
    struct Wanted {
        explicit Wanted(Allocator& allocator) noexcept : option(allocator), value(allocator) {
        }

        String option;
        String value;
        bool told = false;
    };

    bool Begin(StringView text, Array<AgentChatAttachment>&& attachments) noexcept;
    // index 앞에 기다리는 말을 넣는다.
    bool PutWaiting(StringView text, Array<AgentChatAttachment>&& attachments,
                    usize index) noexcept;
    void RecordWaiting() noexcept;
    // byUser가 거짓이면 모드가 정한 답이라 대화에 적지 않는다.
    void Respond(uint64 number, usize answer, StringView note, bool byUser) noexcept;
    // 끝난 물음을 도구의 항목이나 새 항목에 적는다.
    void RecordDecision(const AgentChatRequest& request, AgentChatOutcome outcome,
                        StringView answer, StringView note) noexcept;
    // 답하지 않은 물음을 모두 거둔 것으로 적는다. 물음은 그대로 둔다.
    void RecordWithdrawn() noexcept;
    bool StartProgram() noexcept;
    // 준비됐으면 이번 차례의 말을 보낸다.
    void TrySay() noexcept;
    bool WriteContext(const AgentChatEntry& said, StringBuilderBase& out) noexcept;
    // 아직 전하지 않은 선택을 하나 전한다. 전할 것이 없으면 거짓이다.
    bool TellWanted() noexcept;
    // 고른 값이 새 목록에 없으면 버리고 알린다.
    void DropUnoffered() noexcept;
    void Want(StringView option, StringView value) noexcept;
    bool WantsBypass() const noexcept;
    // 거짓이면 프로그램을 끝냈으므로 남은 줄을 버린다.
    bool ReadLine(StringView line) noexcept;
    bool Post(const StringBuilderBase& lines, const Result<void>& written) noexcept;

    void Apply(AgentChatSignal& signal) noexcept;
    void ApplyText(AgentChatSignalKind kind, StringView text) noexcept;
    void ApplyTool(AgentChatTool&& tool) noexcept;
    void ApplyPlan(Array<AgentChatPlanStep>&& steps) noexcept;
    void ApplyRequest(AgentChatRequest&& request) noexcept;
    void ApplyChosen(StringView option, bool refused) noexcept;
    void ApplyTitle(StringView title) noexcept;
    void Finish(const AgentChatSignal& signal) noexcept;

    bool AddTurn() noexcept;
    void EndTurn(AgentChatTurnState state) noexcept;
    void EndProgram(StringView reason) noexcept;
    void DropRequests() noexcept;
    // 이번 차례가 레벨과 파일에 한 일을 항목 하나로 적는다. 없으면 아무 일도 없다.
    void AddChanges() noexcept;
    // 갖고 있는 파일 내용이 너무 많으면 오래된 것부터 버린다.
    void KeepFileContents() noexcept;
    void CloseText() noexcept;
    AgentChatEntry* Add(AgentChatEntryKind kind, StringView text,
                        AgentChatFault fault = AgentChatFault::None) noexcept;
    AgentChatEntry* FindEntry(uint64 number) noexcept;
    AgentChatEntry* FindTool(StringView id) noexcept;
    void AskForTitle() noexcept;
    // 다 쓴 항목을 기록한다.
    void Record() noexcept;
    void RecordInfo() noexcept;
    // 에이전트가 준 목록 뒤에 에디터의 선택을 붙인다.
    void AddOwnOptions() noexcept;
    bool IsClaude() const noexcept {
        return dialect_ == &claude_;
    }

    Allocator& allocator_;
    AgentChatLink& link_;
    Prepare prepare_;
    AgentChatClock clock_;
    AgentChatJournal* journal_ = nullptr;
    AgentChatClaudeDialect claude_;
    AgentChatAcpDialect acp_;
    // 지금 프로그램이 쓰는 규격이다(claude_나 acp_).
    AgentChatDialect* dialect_;

    Array<AgentChatTurn> turns_;
    Array<AgentChatEntry> entries_;
    Array<AgentChatRequest> requests_;
    Array<Asked> asked_;
    Array<AgentChatWaiting> waiting_;
    Array<AgentChatOption> options_;
    Array<Wanted> wanted_;
    AgentChatWaiting draft_;
    // 사건을 읽는 동안 되쓰는 작업 공간이다.
    Array<AgentChatLinkEvent> events_;
    Array<AgentChatSignal> signals_;

    String session_;
    String title_;
    String directory_;
    String programShown_;
    // 다음 말에 붙일 줄들이다.
    String notes_;
    // 새 대화의 첫 말 앞에 붙일 글이다. 보내면 비운다.
    String introduction_;
    // 이번 차례가 레벨에 한 일이다.
    Array<AgentLevelEditRecord> edits_;
    // 답을 기다리는 선택이다. 비면 없다.
    String choosing_;
    String choosingValue_;
    AgentChatProblem problem_ = AgentChatProblem::None;
    uint64 lastNumber_ = 0;
    uint64 openText_ = 0; // 쓰는 중인 답이나 생각의 번호(0이면 없음)
    uint64 toSay_ = 0;    // 아직 보내지 않은 사용자의 말의 번호(0이면 없음)
    usize recorded_ = 0;  // 이 앞의 항목은 모두 기록했다
    uint64 heard_ = 0;    // 마지막 소식이 온 때다(ms)
    uint64 revision_ = 1;
    uint64 optionsRevision_ = 0;
    uint64 contextUsed_ = 0;
    uint64 contextSize_ = 0;
    // Plan으로 가기 전의 모드다. 계획을 허락하면 여기로 돌아간다.
    String planFrom_;
    bool titleByUser_ = false;
    bool titleAsked_ = false;
    bool closed_ = false;   // 멈춘 뒤 다음 말까지 문을 닫는다
    bool declined_ = false; // 이번 차례에 까닭을 적어 거절했다(EndedByDecline)
    bool ready_ = false;
    // 지금 프로그램이 대화 ID를 알렸는지다.
    bool started_ = false;
    bool retrying_ = false;
    bool unseen_ = false;
};

} // namespace rocks::editor
