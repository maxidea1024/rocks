#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <SparksDebugLink/DebugLinkConnection.h>
#include <SparksTools/DebugAdapter.h>

#include "DapExpressions.h"
#include "DapProcessFollower.h"
#include "DapProcessList.h"
#include "DapSources.h"
#include "LspOut.h"

// 디버그 어댑터의 한 세션이다(Docs/Design/SparksDebugger.ko.md 6절). 파일:
//   DapServer.cpp    수명·스레드·요청 분기·게임의 알림
//   DapAttach.cpp    붙기와 다른 process의 세션 더하기
//   DapRequests.cpp  멈춘 동안의 요청(스택·변수·값 바꾸기)과 breakpoint
//   DapSources.cpp   원문 파일과 모듈 경로
//
// 스레드: 본 스레드가 편집기의 요청과 게임의 알림을 온 순서대로 처리한다. 다른 두 스레드는 읽기만
// 한다: 편집기 쪽은 요청을 줄 세우고 pause와 disconnect만 바로 게임에 전한다(본 스레드가 게임의
// 답을 기다리는 중에도 멈출 수 있어야 한다). 게임 쪽은 알림을 줄 세우고 답은 기다리는 본 스레드에
// 준다. allProcesses로 붙었으면 새 process를 찾는 스레드가 하나 더 있다(DapProcessFollower).
namespace rocks::sparks::tools::detail {

class DapServer final {
public:
    // schemas는 엔진 binding schema 폴더들이다. 모두 이 객체보다 오래 산다.
    DapServer(Allocator& allocator, platform::FileSystem& files, Span<const StringView> schemas,
              MessageChannel& channel, DebugProcessList& processes) noexcept;
    ~DapServer() noexcept;
    DapServer(const DapServer&) = delete;
    DapServer& operator=(const DapServer&) = delete;

    // 편집기가 떠날 때까지 돈다. 값은 종료 코드다.
    int32 Run() noexcept;

private:
    enum class ItemKind : uint8 {
        Request,     // 편집기의 메시지
        RequestsEnd, // 편집기의 입력이 끝났다(글자는 까닭 — 비었으면 그냥 끝)
        Event,       // 게임의 알림
        GameGone,    // 게임이 연결을 닫았다
        Look         // 다른 process에 할 일이 생겼다(allProcesses)
    };

    struct Item {
        explicit Item(Allocator& allocator) noexcept : text(allocator) {
        }

        ItemKind kind = ItemKind::Request;
        String text;
    };

    // breakpoint가 멈추는 문장 하나와 그 자리에서 컴파일한 식(Base64)이다.
    struct Place {
        explicit Place(Allocator& allocator) noexcept : condition(allocator), message(allocator) {
        }

        SourceLocation location;
        String condition;
        String message;
    };

    struct Breakpoint {
        explicit Breakpoint(Allocator& allocator) noexcept
            : condition(allocator), message(allocator), wrong(allocator), places(allocator),
              problem(allocator) {
        }

        bool HasExpression() const noexcept {
            return !condition.IsEmpty() || !message.IsEmpty();
        }

        uint32 id = 0;
        uint32 line = 0;     // 편집기가 요청한 줄(1부터)
        uint32 matched = 0;  // 게임이 맞춘 줄(0은 확인되지 않음)
        String condition;    // 조건식
        String message;      // 로그 메시지의 문자열 식(비면 멈춘다)
        DapHitCondition hit; // test가 비면 없다
        String wrong;        // 요청 자체가 틀린 까닭
        Array<Place> places; // 식이 있을 때만
        String problem;      // 확인되지 않은 까닭
    };

    // 게임에 맞춘 결과다.
    struct Outcome {
        explicit Outcome(Allocator& allocator) noexcept : problem(allocator) {
        }

        uint32 matched = 0;
        bool sent = false;
        String problem;
    };

    // 편집기가 breakpoint를 건 파일이다.
    struct Source {
        explicit Source(Allocator& allocator) noexcept : path(allocator), breakpoints(allocator) {
        }

        String path;
        Array<Breakpoint> breakpoints;
    };

    struct GameModule {
        explicit GameModule(Allocator& allocator) noexcept : path(allocator), hash(allocator) {
        }

        String path;
        String hash;
    };

    // 편집기에 준 variablesReference 하나다.
    struct Handle {
        explicit Handle(Allocator& allocator) noexcept : expression(allocator) {
        }

        enum class Kind : uint8 {
            Locals,
            World,
            Value
        } kind = Kind::Locals;
        uint32 stack = 0;
        uint32 frame = 0;
        uint64 ref = 0;
        uint64 children = 0; // 아는 자식 수(모르면 0)
        String expression;   // 이 값을 가리키는 식(Value)
    };

    struct Frame {
        explicit Frame(Allocator& allocator) noexcept : module(allocator) {
        }

        uint32 stack = 0;
        uint32 frame = 0;
        SourceLocation location;
        String module;
    };

    // 게임이 준 변수 하나를 복사한 것이다.
    struct Variable {
        explicit Variable(Allocator& allocator) noexcept
            : name(allocator), type(allocator), value(allocator) {
        }

        String name;
        String type;
        String value;
        uint64 ref = 0;
        uint64 children = 0;
    };

    using Handler = void (DapServer::*)(JsonValue request, JsonValue arguments) noexcept;

    // --- 읽는 스레드
    static void ReadRequests(void* context) noexcept;
    static void ReadGame(void* context) noexcept;
    void Push(ItemKind kind, StringView text) noexcept;
    void PauseNow() noexcept;

    // --- 본 스레드: 메시지
    void Take(Item& item) noexcept;
    void HandleRequest(StringView text) noexcept;
    static Handler FindHandler(StringView command) noexcept;
    void WriteMessage(const StringBuilderBase& text, const Result<void>& finished) noexcept;
    template <typename Fill>
    void Respond(JsonValue request, Fill&& fill) noexcept;
    void Respond(JsonValue request) noexcept;
    void Fail(JsonValue request, StringView message) noexcept;
    template <typename Fill>
    void SendEvent(StringView event, Fill&& fill) noexcept;
    void Console(StringView text) noexcept;

    // 게임에 묻고 답을 기다린다. fill은 command와 인자를 쓴다. 게임이 거절하거나 연결이 없으면
    // 무효 값이고 까닭은 problem_이다. 답은 다음 Ask까지 유효하다.
    template <typename Fill>
    JsonValue Ask(StringView command, Fill&& fill) noexcept;
    JsonValue Ask(StringView command) noexcept;
    JsonValue AskText(StringBuilderBase& text, const Result<void>& finished,
                      uint64 number) noexcept;

    // --- 붙기(DapAttach.cpp)
    // 원문 폴더와 schema를 읽는다. 틀렸으면 까닭을 답하고 false다.
    bool ReadFolders(JsonValue request, JsonValue arguments) noexcept;
    // 붙을 process를 고른다. 못 고르면 까닭을 답하고 0이다.
    uint64 ChooseProcess(JsonValue request, bool all) noexcept;
    // process에 붙는다. 붙지 못하면 까닭을 답하고 false다.
    bool Link(JsonValue request, uint64 process, DebugLinkPeer& game) noexcept;
    // own 밖의 process를 찾기 시작한다. 못 하면 콘솔에 알린다.
    void FollowProcesses(uint32 own) noexcept;
    void NoteNotFollowing(ErrorCode code) noexcept;
    // 찾은 process마다 세션을 더하도록 편집기에 부탁한다.
    void AddSessions() noexcept;
    void StartSession(const DebugProcess& process) noexcept;
    // 우리가 보낸 요청의 답이다.
    void HandleResponse(JsonValue response) noexcept;

    // --- 요청
    void Initialize(JsonValue request, JsonValue arguments) noexcept;
    void Attach(JsonValue request, JsonValue arguments) noexcept;
    void SetBreakpoints(JsonValue request, JsonValue arguments) noexcept;
    void SetExceptionBreakpoints(JsonValue request, JsonValue arguments) noexcept;
    void ConfigurationDone(JsonValue request, JsonValue arguments) noexcept;
    void Threads(JsonValue request, JsonValue arguments) noexcept;
    void StackTrace(JsonValue request, JsonValue arguments) noexcept;
    void Scopes(JsonValue request, JsonValue arguments) noexcept;
    void Variables(JsonValue request, JsonValue arguments) noexcept;
    void SetVariable(JsonValue request, JsonValue arguments) noexcept;
    void Evaluate(JsonValue request, JsonValue arguments) noexcept;
    void ExceptionInfo(JsonValue request, JsonValue arguments) noexcept;
    void Resume(JsonValue request, JsonValue arguments) noexcept;
    void Pause(JsonValue request, JsonValue arguments) noexcept;
    void Disconnect(JsonValue request, JsonValue arguments) noexcept;

    // --- 게임의 알림
    void HandleEvent(StringView text) noexcept;
    void ReadModules(JsonValue event) noexcept;
    void RefreshSources() noexcept;
    void StartGame() noexcept;
    // 멈춰 있었으면 편집기에 이어 간다고 알린다.
    void NoteContinued() noexcept;
    void ForgetStop() noexcept;
    void ForgetGame() noexcept;
    // 읽는 스레드를 끝내고 연결을 닫는다(다시 붙을 수 있다).
    void CloseLink() noexcept;

    // --- breakpoint와 값
    // source의 breakpoint를 게임에 맞춘다. 달라진 것이 있으면 참이다.
    bool Match(Source& source) noexcept;
    Result<bool> TryMatch(Source& source) noexcept;
    // 게임이 멈출 문장마다 breakpoint의 식을 컴파일한다. 틀린 식의 까닭은 outcomes에 둔다.
    Result<void> CompileBreakpoints(Source& source, const DapSourceFile& file,
                                    const GameModule& module, Array<Outcome>& outcomes) noexcept;
    void WriteWanted(LspOut& out, const Breakpoint& breakpoint) noexcept;
    void MatchAll() noexcept;
    void WriteBreakpoint(LspOut& out, const Source& source, const Breakpoint& breakpoint) noexcept;
    void WriteSource(LspOut& out, StringView module) noexcept;
    const GameModule* FindGameModule(StringView path) const noexcept;
    // 편집기에 줄 번호를 만든다(0은 할당 실패 — 펼칠 수 없는 값이 된다).
    uint32 AddHandle(Handle&& handle) noexcept;
    uint32 AddValue(const Variable& variable, StringView expression) noexcept;
    const Handle* FindHandle(JsonValue arguments) const noexcept;
    // 다음 정지까지 유효하다. 없으면 nullptr.
    const Frame* FindFrame(JsonValue arguments) const noexcept;
    bool Copy(JsonValue from, Variable& to) noexcept;
    // 이름(`.`은 필드, `[…]`는 원소)만으로 된 식의 값이다. 못 찾으면 false이고 problem_이 까닭이다.
    bool Resolve(StringView expression, const Frame& frame, Variable& found) noexcept;
    // 식을 컴파일해 게임이 계산한 값이다. 실패하면 false이고 problem_이 까닭이다.
    bool Compute(StringView expression, const Frame& frame, Variable& found) noexcept;
    bool FindLocal(StringView name, const Frame& frame, Variable& found) noexcept;
    bool FindChild(uint64 ref, StringView name, Variable& found) noexcept;
    void WriteVariable(LspOut& out, const Variable& variable, StringView parent) noexcept;
    // parent 안의 name을 가리키는 식을 text에 쓴다(`parent.name`, 원소는 `parent[3]`).
    static void AppendExpression(StringBuilderBase& text, StringView parent,
                                 StringView name) noexcept;

    int64 ClientLine(uint64 line) const noexcept {
        return static_cast<int64>(line) - (linesFromOne_ ? 0 : 1);
    }

    Allocator& allocator_;
    platform::FileSystem& files_;
    Span<const StringView> schemas_;
    MessageChannel& channel_;
    DebugProcessList& processes_;
    DebugLinkConnection link_;
    platform::Thread requestReader_;
    platform::Thread gameReader_;

    // 읽는 스레드와 나누는 것이다.
    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Array<Item> inbox_;        // mutex_ — inboxHead_부터 남은 것
    usize inboxHead_ = 0;      // mutex_
    uint64 droppedLogs_ = 0;   // mutex_
    bool outOfMemory_ = false; // mutex_
    bool linked_ = false;      // mutex_ — 게임과 이어져 있다
    bool leaving_ = false;     // mutex_ — disconnect를 받았다
    uint64 awaited_ = 0;       // mutex_ — 본 스레드가 기다리는 답의 번호(0은 없음)
    bool answered_ = false;    // mutex_
    String answer_;            // mutex_
    platform::Mutex linkWrite_;

    // 본 스레드의 것이다.
    DapSources sources_;
    DapExpressions expressions_;
    Array<Source> watched_;
    Array<GameModule> modules_;
    Array<Handle> handles_;
    Array<Frame> frames_;
    String attachFolders_; // 더하는 세션에 줄 workspaceFolders와 schemas(JSON 객체)
    JsonDocument request_;
    JsonDocument reply_;
    JsonDocument event_;
    StringBuilder<256> problem_;
    String fault_;
    uint64 sent_ = 0;    // 게임에 보낸 요청 수
    int64 sequence_ = 0; // 편집기에 보낸 메시지 수
    uint32 breakpoints_ = 0;
    bool linesFromOne_ = true;
    bool refreshes_ = false;      // 편집기가 invalidated 알림을 안다
    bool startsSessions_ = false; // 편집기가 startDebugging 요청을 안다
    bool attached_ = false;
    bool bound_ = false;      // 스크립트가 도는 게임이 있다
    bool configured_ = false; // 편집기가 breakpoint를 다 보냈다
    bool stopOnFault_ = true;
    bool stopped_ = false;
    bool writeFailed_ = false;
    bool done_ = false;
    // allProcesses로 붙은 동안만 있다. 스레드가 Push를 부르므로 다른 것보다 먼저 사라진다.
    UniquePtr<DapProcessFollower> follower_;
};

template <typename Fill>
void DapServer::Respond(JsonValue request, Fill&& fill) noexcept {
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    out.Object().Key("seq").Number(++sequence_).Key("type").Text("response");
    out.Key("request_seq").Value(request.Find("seq")).Key("success").Flag(true);
    out.Key("command").Value(request.Find("command")).Key("body").Object();
    fill(out);
    out.End().End();
    WriteMessage(text, writer.Finish());
}

template <typename Fill>
void DapServer::SendEvent(StringView event, Fill&& fill) noexcept {
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    out.Object().Key("seq").Number(++sequence_).Key("type").Text("event");
    out.Key("event").Text(event).Key("body").Object();
    fill(out);
    out.End().End();
    WriteMessage(text, writer.Finish());
}

template <typename Fill>
JsonValue DapServer::Ask(StringView command, Fill&& fill) noexcept {
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    const uint64 number = ++sent_;
    out.Object().Key("id").Number(static_cast<int64>(number)).Key("command").Text(command);
    fill(out);
    out.End();
    return AskText(text, writer.Finish(), number);
}

// JSON 객체의 값 읽기다. 없거나 종류가 다르면 기본값이다.
StringView DapText(JsonValue object, StringView name) noexcept;
uint64 DapWhole(JsonValue object, StringView name, uint64 missing) noexcept;
bool DapFlag(JsonValue object, StringView name, bool missing) noexcept;

} // namespace rocks::sparks::tools::detail
