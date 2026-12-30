#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <ScriptDebug/ScriptDebugController.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksTools/DebugAdapter.h>
#include <TestSupport/Test.h>

#include "../Private/DapFollowedProcesses.h"
#include "SparksToolsLspTestSupport.h"

// 디버그 어댑터 시험이다(Docs/Design/SparksDebugger.ko.md 6절, DB5). 주 스레드가 게임(실제
// ScriptDebugController)이고, 다른 두 스레드가 어댑터와 편집기다. 순서는 메시지와 Gate가 만든다.

using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::sparks_lsp;
namespace sparks_tools_dap_tests_file {

namespace {

constexpr uint32 PatienceMs = 20'000;

constexpr StringView Program = R"(struct Hit {
    var Amount = 2.5;
    var Marks: Array<int> = [1, 2];
}

fn Twice(value: int): int {
    let doubled = value * 2;
    return doubled;
}

fn Main(count: int): int {
    let hit = Hit();
    let name = "Ann";
    var total = count;
    total = total + Twice(total);
    Log.Info("${hit.Amount} ${name}");
    return total;
}

fn Broken(count: int): int {
    return Math.Div(1, count);
}
)";

// 한 번 열리는 문이다.
class Gate final {
public:
    void Open() noexcept {
        platform::LockGuard lock(mutex_);
        open_ = true;
        changed_.NotifyAll();
    }

    bool Wait() noexcept {
        platform::LockGuard lock(mutex_);
        while (!open_) {
            if (changed_.Wait(mutex_, PatienceMs) == platform::WaitResult::TimedOut) {
                return false;
            }
        }

        return true;
    }

    bool IsOpen() noexcept {
        platform::LockGuard lock(mutex_);
        return open_;
    }

private:
    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    bool open_ = false;
};

// 편집기와 어댑터 사이의 양방향 메모리 채널이다.
class DuplexChannel final : public MessageChannel {
public:
    explicit DuplexChannel(Allocator& allocator) noexcept
        : log(allocator), input_(allocator), output_(allocator) {
    }

    Result<usize> Read(Span<char> buffer) noexcept override {
        platform::LockGuard lock(mutex_);
        while (inputAt_ == input_.Size() && !ended_) {
            static_cast<void>(changed_.Wait(mutex_));
        }

        return Result<usize>::Success(Take(input_, inputAt_, buffer));
    }

    Result<void> Write(StringView bytes) noexcept override {
        platform::LockGuard lock(mutex_);
        changed_.NotifyAll();
        return Append(output_, bytes);
    }

    void Log(StringView line) noexcept override {
        platform::LockGuard lock(mutex_);
        static_cast<void>(log.TryAppend(line));
    }

    // --- 편집기 쪽
    bool Send(StringView bytes) noexcept {
        platform::LockGuard lock(mutex_);
        changed_.NotifyAll();
        return Append(input_, bytes).IsOk();
    }

    void End() noexcept {
        platform::LockGuard lock(mutex_);
        ended_ = true;
        changed_.NotifyAll();
    }

    // 출력의 다음 메시지 본문이다. 시간 안에 오지 않으면 false다.
    bool Next(String& body) noexcept {
        constexpr StringView Head = "Content-Length: ";
        platform::LockGuard lock(mutex_);
        for (;;) {
            const StringView rest(output_.Data() + outputAt_, output_.Size() - outputAt_);
            const usize end = rest.Find("\r\n\r\n", StringComparison::CaseSensitive);
            if (rest.StartsWith(Head, StringComparison::CaseSensitive) &&
                end != StringView::NotFound) {
                usize length = 0;
                for (usize at = Head.ByteCount(); at < end; ++at) {
                    length = length * 10 + static_cast<usize>(rest.Data()[at] - '0');
                }

                if (rest.ByteCount() >= end + 4 + length) {
                    outputAt_ += end + 4 + length;
                    return body.TryAssign(StringView(rest.Data() + end + 4, length)).IsOk();
                }
            }

            if (changed_.Wait(mutex_, PatienceMs) == platform::WaitResult::TimedOut) {
                return false;
            }
        }
    }

    // 틀 없이 쓴 출력 전체다.
    StringView Output() const noexcept {
        return StringView(output_.Data(), output_.Size());
    }

    String log;

private:
    static Result<void> Append(Array<char>& to, StringView bytes) noexcept {
        for (const char byte : Span<const char>(bytes.Data(), bytes.ByteCount())) {
            if (auto pushed = to.TryPushBack(byte); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    static usize Take(const Array<char>& from, usize& at, Span<char> buffer) noexcept {
        usize count = 0;
        while (count < buffer.Size() && at < from.Size()) {
            buffer[count++] = from[at++];
        }

        return count;
    }

    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Array<char> input_;
    Array<char> output_;
    usize inputAt_ = 0;
    usize outputAt_ = 0;
    bool ended_ = false;
};

// 시험이 정하는 process 목록이다. 어댑터의 스레드가 읽는 동안 각본이 바꾼다.
class FakeProcesses final : public DebugProcessList {
public:
    struct Entry {
        uint32 id;
        const char* project;
        const char* kind;
        const char* problem;
    };

    Result<void> List(Array<DebugProcess>& out) noexcept override {
        platform::LockGuard lock(mutex_);
        ++calls_;
        changed_.NotifyAll();
        out.Clear();
        for (const Entry& entry : Span<const Entry>(entries_, count_)) {
            DebugProcess process(out.GetAllocator());
            process.id = entry.id;
            process.debugged = StringView(entry.problem) == "Another debugger is already attached";
            if (!process.project.TryAssign(entry.project) || !process.kind.TryAssign(entry.kind) ||
                !process.problem.TryAssign(entry.problem) || !out.TryPushBack(Move(process))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    void Set(Span<const Entry> entries) noexcept {
        platform::LockGuard lock(mutex_);
        count_ = 0;
        for (const Entry& entry : entries) {
            CHECK(count_ < MaxEntries);
            entries_[count_++] = entry;
        }
    }

    // 지금부터 목록을 한 번 더 읽을 때까지 기다린다.
    bool WaitForList() noexcept {
        platform::LockGuard lock(mutex_);
        const uint32 before = calls_;
        while (calls_ == before) {
            if (changed_.Wait(mutex_, PatienceMs) == platform::WaitResult::TimedOut) {
                return false;
            }
        }

        return true;
    }

    uint32 Calls() noexcept {
        platform::LockGuard lock(mutex_);
        return calls_;
    }

private:
    static constexpr usize MaxEntries = 4;

    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Entry entries_[MaxEntries] = {};
    usize count_ = 0;
    uint32 calls_ = 0;
};

// 편집기다: 어댑터와 각본을 각각 다른 스레드에서 돌린다. 확인은 모아서 주 스레드가 단언한다.
struct Editor {
    using Script = void (*)(Editor& editor) noexcept;

    explicit Editor(Script steps) noexcept
        : folder(allocator), channel(allocator), text(allocator), failedOn(allocator),
          document(allocator), script(steps) {
        CHECK(folder.Write("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })"));
        CHECK(folder.Write("Game/Main.spark", Program));
    }

    bool Start() noexcept {
        const bool adapting =
            adapter.Start(
                [](void* context) noexcept {
                    Editor& self = *static_cast<Editor*>(context);
                    self.code = RunDebugAdapter(self.allocator, platform::PhysicalFileSystem(), {},
                                                self.channel, &self.processes);
                },
                this) == platform::ThreadStatus::Success;
        return adapting && thread.Start(
                               [](void* context) noexcept {
                                   Editor& self = *static_cast<Editor*>(context);
                                   self.script(self);
                                   // 각본이 어긋나도 게임과 어댑터는 끝난다.
                                   self.channel.End();
                                   self.ready.Open();
                                   self.finished.Open();
                                   self.reopened.Open();
                               },
                               this) == platform::ThreadStatus::Success;
    }

    void Finish(int32 expected) noexcept {
        CHECK(thread.Join() == platform::ThreadStatus::Success);
        CHECK(adapter.Join() == platform::ThreadStatus::Success);
        CHECK(code == expected);
        CHECK(failedLine == 0);
        if (failedLine != 0) {
            StringBuilder<1024> note(allocator);
            note.AppendFormat("editor failed at line {} on {}\n{}", failedLine, failedOn.View(),
                              channel.log.View());
            platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
        }
    }

    void Expect(bool condition, int line) noexcept {
        if (failedLine == 0 && !condition) {
            failedLine = line;
            static_cast<void>(failedOn.TryAssign(text.View()));
        }
    }

    // 다음 메시지다. 실패하면 빈 객체다.
    JsonValue Next() noexcept {
        if (failedLine != 0 || !channel.Next(text) || !document.Parse(text.View()).Succeeded()) {
            Expect(false, __LINE__);
            static_cast<void>(document.Parse("{}"));
        }

        return document.Root();
    }

    void Send(StringView command, StringView arguments) noexcept {
        StringBuilder<512> body(allocator);
        body.AppendFormat("{{\"seq\":{},\"type\":\"request\",\"command\":\"{}\",\"arguments\":{}}}",
                          ++sent, command, arguments);
        SendBody(body.View());
    }

    void SendBody(StringView body) noexcept {
        StringBuilder<512> frame(allocator);
        frame.AppendFormat("Content-Length: {}\r\n\r\n{}", body.ByteCount(), body);
        Expect(!frame.HasFailed() && channel.Send(frame.View()), __LINE__);
    }

    // 어댑터가 부탁한 새 세션의 configuration이다(사이의 알림은 넘긴다).
    JsonValue NewSession(uint32 process, StringView name, int line) noexcept {
        for (;;) {
            const JsonValue message = Next();
            if (failedLine != 0) {
                failedLine = line;
                return message;
            }

            if (Field(message, "type") == "request") {
                const JsonValue arguments = message.Find("arguments");
                const JsonValue made =
                    arguments.IsValid() ? arguments.Find("configuration") : JsonValue();
                Expect(Field(message, "command") == "startDebugging" &&
                           Field(arguments, "request") == "attach" &&
                           Whole(made, "processId") == process && Field(made, "name") == name &&
                           Item(made.Find("workspaceFolders"), 0).IsString(),
                       line);
                return message;
            }
        }
    }

    // 이 작업 공간으로 붙는 인자다. first는 앞에 둘 항목이다(쉼표까지).
    StringView AttachArguments(StringView first) noexcept {
        String root(allocator);
        LspQuote(root, folder.Root());
        attach.Clear();
        attach.AppendFormat("{{{}\"workspaceFolders\":[{}]}}", first, root.View());
        return attach.View();
    }

    // 요청을 보내고 답을 기다린다(사이의 알림은 넘긴다).
    JsonValue Ask(StringView command, StringView arguments) noexcept {
        Send(command, arguments);
        for (;;) {
            const JsonValue message = Next();
            if (failedLine != 0 ||
                (Field(message, "type") == "response" && Whole(message, "request_seq") == sent)) {
                Expect(Field(message, "command") == command, __LINE__);
                return message;
            }
        }
    }

    // 성공한 답의 body다.
    JsonValue Must(StringView command, StringView arguments, int line) noexcept {
        const JsonValue answer = Ask(command, arguments);
        const JsonValue success = answer.Find("success");
        Expect(success.IsValid() && success.IsBool() && success.GetBool(), line);
        return failedLine == 0 ? answer.Find("body") : document.Root();
    }

    void Refused(StringView command, StringView arguments, StringView why, int line) noexcept {
        const JsonValue answer = Ask(command, arguments);
        const JsonValue success = answer.Find("success");
        Expect(success.IsValid() && success.IsBool() && !success.GetBool() &&
                   Field(answer, "message") == why,
               line);
    }

    // name 알림의 body다(다른 알림은 넘긴다).
    JsonValue Event(StringView name, int line) noexcept {
        for (;;) {
            const JsonValue message = Next();
            if (failedLine != 0) {
                failedLine = line;
                return message;
            }

            if (Field(message, "type") == "event" && Field(message, "event") == name) {
                return message.Find("body");
            }
        }
    }

    // command를 보내고 그 성공한 답과 `continued` 알림을 순서에 상관없이 기다린다(게임이 스스로
    // 이어 가면 알림이 답보다 먼저 올 수 있다).
    void HearsContinue(StringView command, int line) noexcept {
        Send(command, "{}");
        bool answered = false;
        bool heard = false;
        while (!answered || !heard) {
            const JsonValue message = Next();
            if (failedLine != 0) {
                failedLine = line;
                return;
            }

            if (Field(message, "type") == "response" && Whole(message, "request_seq") == sent) {
                Expect(Flag(message, "success"), line);
                answered = true;
            } else if (Field(message, "event") == "continued") {
                Expect(Flag(message.Find("body"), "allThreadsContinued"), line);
                heard = true;
            }
        }
    }

    void Stopped(StringView why, int line) noexcept {
        Expect(Field(Event("stopped", line), "reason") == why, line);
    }

    // 초기화하고 이 프로세스에 붙는다.
    void Attach() noexcept {
        Must("initialize", R"({"adapterID":"sparks","supportsInvalidatedEvent":true})", __LINE__);
        AttachAgain();
    }

    void AttachAgain() noexcept {
        String root(allocator);
        LspQuote(root, folder.Root());
        StringBuilder<512> arguments(allocator);
        arguments.AppendFormat("{{\"processId\":{},\"workspaceFolders\":[{}]}}",
                               platform::CurrentProcessId(), root.View());
        Must("attach", arguments.View(), __LINE__);
        Event("initialized", __LINE__);
    }

    // lines(JSON 배열 안)에 breakpoint를 건다.
    JsonValue Break(StringView lines, int line) noexcept {
        const String path = folder.PathOf("Game/Main.spark");
        String quoted(allocator);
        LspQuote(quoted, path.View());
        StringBuilder<512> arguments(allocator);
        arguments.AppendFormat("{{\"source\":{{\"path\":{}}},\"breakpoints\":[{}]}}", quoted.View(),
                               lines);
        return Must("setBreakpoints", arguments.View(), line).Find("breakpoints");
    }

    static StringView Field(const JsonValue& value, StringView name) noexcept {
        const JsonValue field =
            value.IsValid() && value.IsObject() ? value.Find(name) : JsonValue();
        return field.IsValid() && field.IsString() ? field.GetString() : StringView("<none>");
    }

    static uint64 Whole(const JsonValue& value, StringView name) noexcept {
        const JsonValue field =
            value.IsValid() && value.IsObject() ? value.Find(name) : JsonValue();
        const auto number =
            field.IsValid() ? field.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
        return number ? number.Value() : ~uint64(0);
    }

    static bool Flag(const JsonValue& value, StringView name) noexcept {
        const JsonValue field =
            value.IsValid() && value.IsObject() ? value.Find(name) : JsonValue();
        return field.IsValid() && field.IsBool() && field.GetBool();
    }

    static JsonValue Item(const JsonValue& list, usize index) noexcept {
        return list.IsValid() && list.IsArray() && index < list.Size() ? list.At(index)
                                                                       : JsonValue();
    }

    // body의 variables에서 이름이 name인 것이다.
    static JsonValue Variable(const JsonValue& body, StringView name) noexcept {
        const JsonValue list =
            body.IsValid() && body.IsObject() ? body.Find("variables") : JsonValue();
        for (usize index = 0; list.IsValid() && index < list.Size(); ++index) {
            if (Field(list.At(index), "name") == name) {
                return list.At(index);
            }
        }

        return JsonValue();
    }

    SystemAllocator allocator;
    LspFolder folder;
    FakeProcesses processes;
    DuplexChannel channel;
    Gate ready;    // 편집기가 게임을 기다리게 한 자리를 지났다
    Gate finished; // 각본이 게임을 더 쓰지 않는다
    Gate reopened; // 게임이 다시 연결을 받는다
    String text;
    String failedOn; // 처음 어긋난 메시지
    StringBuilder<512> attach{allocator};
    JsonDocument document;
    Script script;
    platform::Thread adapter;
    platform::Thread thread;
    uint64 sent = 0;
    int failedLine = 0;
    int32 code = -1;
};

class Host final : public ScriptDebugHost {
public:
    void DescribeWorld(JsonWriter& writer) noexcept override {
        static_cast<void>(writer.Key("name"));
        static_cast<void>(writer.String("Arena"));
        static_cast<void>(writer.Key("frame"));
        static_cast<void>(writer.UInt64(12));
    }
};

// 게임이다. Open은 연결만 받고, Bind해야 스크립트가 돈다.
struct Game {
    Game() noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources),
          linked(allocator), session(allocator, nullptr), reason(allocator),
          controller(allocator, pump) {
    }

    ~Game() {
        controller.Close();
    }

    bool Build() noexcept {
        auto manifest =
            sources.TryAdd("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
        auto source = sources.TryAdd("Game/Main.spark", Program, diagnostics);
        if (!manifest || !source) {
            return false;
        }

        auto package = compilation.AddPackage(manifest.Value());
        if (!package) {
            return false;
        }

        auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        if (!module || !compilation.SetKeepLocals(true) || !compilation.Check(diagnostics) ||
            diagnostics.Count() != 0) {
            return false;
        }

        code = compilation.ModuleBytecode(module.Value());
        VmLinkedModule* const links[] = {&linked};
        return code != nullptr && LinkModule(*code, nullptr, linked, reason) &&
               LinkImports(links, reason) && session.AddModule(linked) &&
               controller.Open("Castle", "Test");
    }

    VmCallResult Call(StringView name, uint64 argument) noexcept {
        uint32 function = 0;
        while (code->String(code->functions[function].name) != name) {
            ++function;
        }

        const uint64 scalars[] = {argument};
        auto called = session.CallFunction(linked, function, scalars, {}, {});
        CHECK(static_cast<bool>(called));
        return called ? called.Value() : VmCallResult();
    }

    uint64 Returned() noexcept {
        const Span<const uint64> slots = session.Execution().ReturnedSlots();
        return slots.Size() == 1 ? slots[0] : ~uint64(0);
    }

    SystemAllocator allocator;
    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    VmLinkedModule linked;
    VmSession session;
    StringBuilder<256> reason;
    const BytecodeModule* code = nullptr;
    Host host;
    ScriptDebugEventPump pump;
    ScriptDebugController controller;
};

} // namespace

TEST(SparksTools_DapStopsStepsAndReadsValues) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        at.Attach();
        // 게임이 스크립트를 돌리기 전에 건 것은 게임이 시작하면 맞춘다.
        const JsonValue waiting = at.Break(R"({"line":15},{"line":10})", __LINE__);
        const uint64 id = Editor::Whole(Editor::Item(waiting, 0), "id");
        at.Expect(!Editor::Flag(Editor::Item(waiting, 0), "verified") &&
                      Editor::Field(Editor::Item(waiting, 0), "message") == "No game is running",
                  __LINE__);
        at.ready.Open();
        const JsonValue matched = at.Event("breakpoint", __LINE__).Find("breakpoint");
        at.Expect(Editor::Flag(matched, "verified") && Editor::Whole(matched, "line") == 15 &&
                      Editor::Whole(matched, "id") == id,
                  __LINE__);
        const JsonValue empty = at.Event("breakpoint", __LINE__).Find("breakpoint");
        at.Expect(!Editor::Flag(empty, "verified") &&
                      Editor::Field(empty, "message") == "No code runs on this line",
                  __LINE__);
        at.Refused("stackTrace", R"({"threadId":1})", "The game is running", __LINE__);
        at.Refused("dance", "{}", "The Sparks debugger does not know this request", __LINE__);
        at.Must("setExceptionBreakpoints", R"({"filters":["fault"]})", __LINE__);
        at.Must("configurationDone", "{}", __LINE__);

        at.Stopped("breakpoint", __LINE__);
        const JsonValue threads = at.Must("threads", "{}", __LINE__).Find("threads");
        at.Expect(threads.IsValid() && threads.Size() == 1 &&
                      Editor::Whole(threads.At(0), "id") == 1,
                  __LINE__);
        const JsonValue stack =
            at.Must("stackTrace", R"({"threadId":1,"startFrame":0,"levels":20})", __LINE__);
        const JsonValue frame = Editor::Item(stack.Find("stackFrames"), 0);
        const String path = at.folder.PathOf("Game/Main.spark");
        at.Expect(Editor::Whole(stack, "totalFrames") == 1 && Editor::Whole(frame, "id") == 1 &&
                      Editor::Field(frame, "name") == "Main" &&
                      Editor::Whole(frame, "line") == 15 &&
                      Editor::Field(frame.Find("source"), "path") == path.View() &&
                      Editor::Field(frame.Find("source"), "name") == "Main.spark" &&
                      Editor::Field(frame.Find("source"), "presentationHint") == "<none>",
                  __LINE__);
        const JsonValue scopes = at.Must("scopes", R"({"frameId":1})", __LINE__).Find("scopes");
        at.Expect(Editor::Field(Editor::Item(scopes, 0), "name") == "Locals" &&
                      Editor::Whole(Editor::Item(scopes, 0), "variablesReference") == 1 &&
                      Editor::Field(Editor::Item(scopes, 1), "name") == "World" &&
                      Editor::Whole(Editor::Item(scopes, 1), "variablesReference") == 2,
                  __LINE__);
        const JsonValue locals = at.Must("variables", R"({"variablesReference":1})", __LINE__);
        const JsonValue total = Editor::Variable(locals, "total");
        at.Expect(Editor::Field(total, "value") == "5" && Editor::Field(total, "type") == "int" &&
                      Editor::Field(total, "evaluateName") == "total" &&
                      Editor::Whole(total, "variablesReference") == 0,
                  __LINE__);
        at.Expect(Editor::Whole(Editor::Variable(locals, "hit"), "variablesReference") == 3,
                  __LINE__);
        const JsonValue members = at.Must("variables", R"({"variablesReference":3})", __LINE__);
        at.Expect(Editor::Field(Editor::Variable(members, "Amount"), "evaluateName") ==
                          "hit.Amount" &&
                      Editor::Whole(Editor::Variable(members, "Marks"), "variablesReference") == 4,
                  __LINE__);
        const JsonValue marks =
            at.Must("variables", R"({"variablesReference":4,"start":1,"count":5})", __LINE__);
        at.Expect(marks.Find("variables").Size() == 1 &&
                      Editor::Field(Editor::Variable(marks, "[1]"), "evaluateName") ==
                          "hit.Marks[1]",
                  __LINE__);
        const JsonValue world = at.Must("variables", R"({"variablesReference":2})", __LINE__);
        at.Expect(Editor::Field(Editor::Variable(world, "name"), "value") == "Arena" &&
                      Editor::Field(Editor::Variable(world, "frame"), "value") == "12",
                  __LINE__);

        // 이름·필드·원소는 변수 창의 값을 읽고, 나머지 식은 컴파일해 계산한다.
        at.Expect(Editor::Field(at.Must("evaluate",
                                        R"({"expression":" hit.Marks[1] ","frameId":1})", __LINE__),
                                "result") == "2",
                  __LINE__);
        at.Expect(Editor::Field(at.Must("evaluate",
                                        R"j({"expression":"total + Math.Max(1, 2)","frameId":1})j",
                                        __LINE__),
                                "result") == "7",
                  __LINE__);
        const uint64 computed =
            Editor::Whole(at.Must("evaluate", R"j({"expression":"(hit)","frameId":1})j", __LINE__),
                          "variablesReference");
        StringBuilder<64> children(at.allocator);
        children.AppendFormat("{{\"variablesReference\":{}}}", computed);
        at.Expect(Editor::Field(
                      Editor::Variable(at.Must("variables", children.View(), __LINE__), "Amount"),
                      "evaluateName") == "((hit)).Amount",
                  __LINE__);
        at.Refused("evaluate", R"({"expression":" ","frameId":1})",
                   "Write an expression to evaluate", __LINE__);
        for (const StringView wrong :
             {StringView("nobody"), StringView("hit.Speed"), StringView("hit."),
              StringView("hit[1"), StringView("[1"), StringView("total = 1")}) {
            StringBuilder<128> arguments(at.allocator);
            arguments.AppendFormat("{{\"expression\":\"{}\",\"frameId\":1}}", wrong);
            const JsonValue answer = at.Ask("evaluate", arguments.View());
            at.Expect(!Editor::Flag(answer, "success") &&
                          Editor::Field(answer, "message").ByteCount() > 8,
                      __LINE__);
        }

        // 값을 바꾸면 편집기에 다시 묻게 한다.
        at.Expect(Editor::Field(at.Must("setVariable",
                                        R"({"variablesReference":1,"name":"total","value":"7"})",
                                        __LINE__),
                                "value") == "7",
                  __LINE__);
        const JsonValue area = Editor::Item(at.Event("invalidated", __LINE__).Find("areas"), 0);
        at.Expect(area.IsValid() && area.IsString() && area.GetString() == "variables", __LINE__);
        at.Refused("setVariable", R"({"variablesReference":2,"name":"name","value":"x"})",
                   "The World's values cannot be changed here", __LINE__);
        at.Refused("exceptionInfo", R"({"threadId":1})", "The game did not stop on a fault",
                   __LINE__);
        at.Refused("next", R"({"threadId":2})",
                   "Only the stopped execution can be stepped; continue the others", __LINE__);

        at.Must("stepIn", R"({"threadId":1})", __LINE__);
        at.Stopped("step", __LINE__);
        at.Refused("variables", R"({"variablesReference":3})",
                   "This value belongs to an earlier stop", __LINE__);
        at.Refused("scopes", R"({"frameId":1})", "This frame belongs to an earlier stop", __LINE__);
        const JsonValue deeper = at.Must("stackTrace", R"({"threadId":1,"levels":1})", __LINE__);
        at.Expect(Editor::Whole(deeper, "totalFrames") == 2 &&
                      deeper.Find("stackFrames").Size() == 1 &&
                      Editor::Field(deeper.Find("stackFrames").At(0), "name") == "Twice",
                  __LINE__);
        at.Must("next", R"({"threadId":1})", __LINE__);
        at.Stopped("step", __LINE__);
        at.Must("stepOut", R"({"threadId":1})", __LINE__);
        at.Stopped("step", __LINE__);
        at.Expect(
            Editor::Flag(at.Must("continue", R"({"threadId":1})", __LINE__), "allThreadsContinued"),
            __LINE__);
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(editor.Start());
    CHECK(editor.ready.Wait());
    REQUIRE(game.controller.Bind(game.session, game.host));
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Returned() == 21);
    editor.Finish(LspTestClean);
}

// 조건·횟수·로그 breakpoint를 컴파일해 건다. 틀린 식은 확인되지 않고 까닭이 보인다.
TEST(SparksTools_DapConditionalBreakpoints) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        at.Attach();
        at.Break(R"({"line":15})", __LINE__);
        at.ready.Open();
        at.Event("breakpoint", __LINE__); // 게임이 시작해 맞춰졌다
        const JsonValue set = at.Break(
            R"({"line":15,"condition":"total == 2 || total == 4","hitCondition":"2"},)"
            R"({"line":15,"condition":"total"},)"
            R"({"line":15,"hitCondition":"often"},)"
            R"({"line":15,"logMessage":"open {total"},)"
            R"({"line":14,"logMessage":"count \"{count}\" of {count + 1}","condition":"count == 1"},)"
            R"({"line":10,"condition":"nobody"})",
            __LINE__);
        at.Expect(Editor::Flag(Editor::Item(set, 0), "verified") &&
                      !Editor::Flag(Editor::Item(set, 1), "verified") &&
                      Editor::Field(Editor::Item(set, 1), "message").ByteCount() > 8 &&
                      Editor::Field(Editor::Item(set, 2), "message") ==
                          "A hit condition is a positive number, optionally after ==, >, >=, <, "
                          "<= or %" &&
                      Editor::Field(Editor::Item(set, 3), "message") ==
                          "The message has a '{' without its '}'" &&
                      Editor::Flag(Editor::Item(set, 4), "verified") &&
                      Editor::Field(Editor::Item(set, 5), "message") == "No code runs on this line",
                  __LINE__);
        at.Must("configurationDone", "{}", __LINE__);
        // 로그는 멈추기 전에 온다.
        for (;;) {
            const JsonValue output = at.Event("output", __LINE__);
            if (Editor::Field(output, "category") == "stdout") {
                at.Expect(Editor::Field(output, "output") == "count \"1\" of 2\n" &&
                              Editor::Whole(output, "line") == 14 &&
                              Editor::Field(output.Find("source"), "name") == "Main.spark",
                          __LINE__);
                break;
            }
        }

        at.Stopped("breakpoint", __LINE__);
        at.Must("stackTrace", R"({"threadId":1})", __LINE__);
        at.Expect(
            Editor::Field(at.Must("evaluate", R"({"expression":"count","frameId":1})", __LINE__),
                          "result") == "4",
            __LINE__);
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(editor.Start());
    CHECK(editor.ready.Wait());
    REQUIRE(game.controller.Bind(game.session, game.host));
    game.controller.WaitForStart();
    for (uint64 count = 1; count <= 5; ++count) {
        CHECK(game.Call("Main", count).outcome == VmOutcome::Returned);
        CHECK(game.Returned() == count * 3);
    }

    editor.Finish(LspTestClean);
}

// 원문이 도는 모듈보다 새것이면 멈추지 않고, 고친 원문을 옅게 보인다.
TEST(SparksTools_DapKnowsChangedSources) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        at.Expect(
            at.folder.Write("Game/Main.spark", "fn Main(count: int): int {\n    return 1;\n}\n"),
            __LINE__);
        at.Attach();
        at.Break(R"({"line":2})", __LINE__);
        at.ready.Open();
        const JsonValue changed = at.Event("breakpoint", __LINE__).Find("breakpoint");
        at.Expect(Editor::Field(changed, "message") ==
                      "The source is newer than the running module",
                  __LINE__);
        at.Must("configurationDone", "{}", __LINE__);
        at.Stopped("exception", __LINE__);
        const JsonValue frame = Editor::Item(
            at.Must("stackTrace", R"({"threadId":1})", __LINE__).Find("stackFrames"), 0);
        at.Expect(Editor::Field(frame.Find("source"), "presentationHint") == "deemphasize",
                  __LINE__);
        at.Expect(Editor::Field(at.Must("exceptionInfo", R"({"threadId":1})", __LINE__),
                                "exceptionId") == "DivideByZero",
                  __LINE__);
        // 멈춘 채로 떠나면 게임은 이어 간다.
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(editor.Start());
    CHECK(editor.ready.Wait());
    REQUIRE(game.controller.Bind(game.session, game.host));
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Call("Broken", 0).outcome == VmOutcome::Faulted);
    editor.Finish(LspTestClean);
}

// 도는 게임을 멈춘다. 게임이 끝나면 다음 게임을 기다리고, 프로그램이 끝나면 다시 붙을 수 있다.
TEST(SparksTools_DapPausesAndAttachesAgain) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        at.Attach();
        at.Must("setExceptionBreakpoints", R"({"filters":[]})", __LINE__);
        at.Must("configurationDone", "{}", __LINE__);
        CHECK(at.ready.Wait()); // 게임이 돈다
        at.Must("pause", R"({"threadId":1})", __LINE__);
        at.Stopped("pause", __LINE__);
        at.Must("continue", R"({"threadId":1})", __LINE__);
        at.finished.Open();
        at.Event("terminated", __LINE__);
        at.Refused("continue", R"({"threadId":1})", "The game is running", __LINE__);
        at.reopened.Wait();
        at.AttachAgain();
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(game.controller.Bind(game.session, game.host));
    REQUIRE(editor.Start());
    game.controller.WaitForStart();
    editor.ready.Open();
    while (!editor.finished.IsOpen()) {
        game.controller.Poll();
        CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
        CHECK(game.Call("Broken", 0).outcome == VmOutcome::Faulted); // 멈추지 않는다
    }

    game.controller.Unbind();
    game.controller.Close();
    CHECK(game.controller.Open("Castle", "Test").IsOk());
    editor.reopened.Open();
    editor.Finish(LspTestClean);
}

// 게임 쪽에서 이어 가면(Strata의 Resume) 편집기의 정지 표시도 풀린다.
TEST(SparksTools_DapHearsTheGameContinue) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        at.Attach();
        at.Break(R"({"line":16})", __LINE__);
        at.Must("configurationDone", "{}", __LINE__);
        at.Stopped("breakpoint", __LINE__);
        at.ready.Open(); // 이 뒤에 게임이 스스로 이어 간다
        at.HearsContinue("threads", __LINE__);
        at.Refused("next", R"({"threadId":1})", "The game is running", __LINE__);
        at.Must("disconnect", "{}", __LINE__);
    });
    // 편집기가 정지를 본 뒤 Resume을 누른다. threads 요청은 게임에 닿지 않을 수 있으므로 편집기의
    // 신호를 기다린다. 그동안 온 요청은 이어 간 뒤에 답한다.
    class ResumingPump final : public ScriptDebugPump {
    public:
        bool Wait() noexcept override {
            if (!controller->IsStopped()) {
                static_cast<void>(inner.Wait());
                return true;
            }

            ready->Wait();
            controller->Continue();
            return true;
        }

        void Wake() noexcept override {
            inner.Wake();
        }

        ScriptDebugEventPump inner;
        ScriptDebugController* controller = nullptr;
        Gate* ready = nullptr;
    };
    ResumingPump pump;
    game.controller.Close();
    ScriptDebugController controller(game.allocator, pump);
    pump.controller = &controller;
    pump.ready = &editor.ready;
    REQUIRE(controller.Open("Castle", "Test") && controller.Bind(game.session, game.host));
    REQUIRE(editor.Start());
    controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Returned() == 15);
    // 떠난다는 요청까지 답한다.
    while (controller.IsAttached()) {
        controller.Poll();
        platform::YieldThread();
    }

    editor.Finish(LspTestClean);
    controller.Unbind();
}

// 붙을 수 없는 까닭을 말하고, 떠난다는 말 없이 입력이 끝나면 1이다.
TEST(SparksTools_DapRefusesWrongAttach) {
    Editor editor([](Editor& at) noexcept {
        at.Must("initialize", "{}", __LINE__);
        const StringView folders = "'workspaceFolders' must list the folders of the Sparks sources";
        at.Refused("attach", R"({"processId":4})", folders, __LINE__);
        at.Refused("attach", R"({"processId":4,"workspaceFolders":[]})", folders, __LINE__);
        at.Refused("attach", R"({"processId":4,"workspaceFolders":[1]})", folders, __LINE__);
        at.Refused("attach", R"({"processId":99999999999,"workspaceFolders":["C:/none"]})",
                   "Process 99999999999 does not accept the Sparks debugger", __LINE__);
        at.Must("setBreakpoints", R"({"source":{"path":"x.spark"},"breakpoints":[]})", __LINE__);
        at.Refused("setBreakpoints", R"({"breakpoints":[]})", "The breakpoints need a source file",
                   __LINE__);
        at.Refused("next", R"({"threadId":1})", "The game is running", __LINE__);
    });
    REQUIRE(editor.Start());
    editor.Finish(LspTestUnclean);
    CHECK(editor.channel.log.View() == "sparks-dap: the input ended without 'disconnect'\n");

    SystemAllocator allocator;
    DuplexChannel channel(allocator);
    const StringView arguments[] = {"--port"};
    CHECK(RunDebugAdapter(allocator, platform::PhysicalFileSystem(), arguments, channel) ==
          LspTestUsage);
}

// process를 고르지 않으면 붙을 수 있는 하나에 붙는다. 정할 수 없으면 목록이 까닭이다.
TEST(SparksTools_DapChoosesTheProcess) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        using Entry = FakeProcesses::Entry;
        const uint32 self = platform::CurrentProcessId();
        at.Must("initialize", "{}", __LINE__);
        at.Refused("attach", at.AttachArguments(""),
                   "No running program accepts the Sparks debugger; start Rocks Strata or a game "
                   "with 'script.debug' first",
                   __LINE__);
        at.Refused("attach", at.AttachArguments(R"("processId":4,"allProcesses":true,)"),
                   "'processId' and 'allProcesses' cannot be used together", __LINE__);

        const Entry busy[] = {{7, "Mars", "Game", "Another debugger is already attached"},
                              {9, "", "", "The program does not answer"}};
        at.processes.Set(busy);
        at.Refused("attach", at.AttachArguments(""),
                   "No program can be debugged now: Mars (Game, process 7) - Another debugger is "
                   "already attached, process 9 - The program does not answer",
                   __LINE__);

        const Entry several[] = {{self, "Castle", "Test", ""}, {9, "", "Strata", ""}};
        at.processes.Set(several);
        StringBuilder<256> why(at.allocator);
        why.AppendFormat("Several programs accept the Sparks debugger; choose one with "
                         "'processId': Castle (Test, process {}), Strata (process 9)",
                         self);
        at.Refused("attach", at.AttachArguments(""), why.View(), __LINE__);

        const Entry one[] = {{7, "Mars", "Game", "Another debugger is already attached"},
                             {self, "Castle", "Test", ""}};
        at.processes.Set(one);
        at.Must("attach", at.AttachArguments(""), __LINE__);
        at.Event("initialized", __LINE__);
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(editor.Start());
    editor.Finish(LspTestClean);
}

// 모두에 붙으면 다른 process마다, 나중에 뜬 것까지 세션을 더하도록 편집기에 부탁한다.
TEST(SparksTools_DapFollowsEveryProcess) {
    Game game;
    REQUIRE(game.Build());
    Editor editor([](Editor& at) noexcept {
        using Entry = FakeProcesses::Entry;
        const uint32 self = platform::CurrentProcessId();
        const Entry first[] = {{7, "Mars", "Game", "Another debugger is already attached"},
                               {self, "Castle", "Test", ""},
                               {9, "Pluto", "Game", ""}};
        // 부탁한 세션은 붙어 있다.
        const Entry freed[] = {{7, "Mars", "Game", ""},
                               {self, "Castle", "Test", "Another debugger is already attached"},
                               {9, "Pluto", "Game", "Another debugger is already attached"}};
        const Entry ended[] = {{7, "Mars", "Game", "Another debugger is already attached"},
                               {self, "Castle", "Test", "Another debugger is already attached"}};
        const Entry reused[] = {{7, "Mars", "Game", "Another debugger is already attached"},
                                {self, "Castle", "Test", "Another debugger is already attached"},
                                {9, "Venus", "Game", ""}};
        at.processes.Set(first);
        at.Must("initialize", R"({"supportsStartDebuggingRequest":true})", __LINE__);
        at.Must("attach", at.AttachArguments(R"("allProcesses":true,)"), __LINE__);
        at.Event("initialized", __LINE__);
        at.NewSession(9, "Pluto (Game, process 9)", __LINE__);

        // 다른 디버거가 떨어진 process다. 편집기가 거절한 까닭을 보인다.
        at.processes.Set(freed);
        const uint64 number =
            Editor::Whole(at.NewSession(7, "Mars (Game, process 7)", __LINE__), "seq");
        StringBuilder<256> refusal(at.allocator);
        refusal.AppendFormat("{{\"seq\":90,\"type\":\"response\",\"request_seq\":{},"
                             "\"command\":\"startDebugging\",\"success\":false,"
                             "\"message\":\"too many\"}}",
                             number);
        at.SendBody(refusal.View());
        at.Expect(Editor::Field(at.Event("output", __LINE__), "output") ==
                      "The editor could not start a session for another program: too many\n",
                  __LINE__);

        // 끝난 process의 번호를 물려받은 것은 새 process다.
        at.processes.Set(ended);
        at.Expect(at.processes.WaitForList() && at.processes.WaitForList(), __LINE__);
        at.processes.Set(reused);
        at.NewSession(9, "Venus (Game, process 9)", __LINE__);
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(editor.Start());
    editor.Finish(LspTestClean);
    // 앞 편집기가 떠난 것을 게임이 꺼내지 않으므로 다시 열어 다음 편집기를 받는다.
    game.controller.Close();
    REQUIRE(game.controller.Open("Castle", "Test"));

    // 세션을 더할 줄 모르는 편집기에는 부탁하지 않는다.
    Editor plain([](Editor& at) noexcept {
        using Entry = FakeProcesses::Entry;
        const Entry both[] = {{platform::CurrentProcessId(), "Castle", "Test", ""},
                              {9, "Pluto", "Game", ""}};
        at.processes.Set(both);
        at.Must("initialize", "{}", __LINE__);
        at.Must("attach", at.AttachArguments(R"("allProcesses":true,)"), __LINE__);
        at.Event("initialized", __LINE__);
        at.Expect(Editor::Field(at.Event("output", __LINE__), "output") ==
                      "This editor cannot start more sessions; only this program is debugged\n",
                  __LINE__);
        at.Must("disconnect", "{}", __LINE__);
    });
    REQUIRE(plain.Start());
    plain.Finish(LspTestClean);
    CHECK(plain.processes.Calls() == 1);
}

// 세션을 더하는 규칙이다: 붙지 않으면 몇 번 다시 부탁하고, 사람이 끝낸 세션은 되살리지 않는다.
TEST(SparksTools_DapDecidesWhomToFollow) {
    constexpr uint64 Second = 1'000'000'000;
    struct World {
        // free는 붙을 수 있는 process, debugged는 디버거가 붙은 process다(0은 없음). 부탁한
        // process의 번호이고, 그만두었으면 음수, 할 일이 없으면 0이다.
        int64 Look(uint64 now, uint32 free, uint32 debugged) noexcept {
            Array<DebugProcess> list(allocator);
            Array<tools::detail::DapFollowStep> steps(allocator);
            const uint32 processes[] = {free, debugged};
            for (usize at = 0; at < 2; ++at) {
                if (processes[at] != 0) {
                    DebugProcess process(allocator);
                    process.id = processes[at];
                    process.debugged = at == 1;
                    CHECK(at == 0 || process.problem.TryAssign("busy"));
                    CHECK(list.TryPushBack(Move(process)));
                }
            }

            CHECK(followed.Look(list, now, steps) && steps.Size() <= 1);
            if (steps.IsEmpty()) {
                return 0;
            }

            return steps[0].gaveUp ? -int64(steps[0].process.id) : int64(steps[0].process.id);
        }

        SystemAllocator allocator;
        tools::detail::DapFollowedProcesses followed{allocator};
    };
    World world;
    REQUIRE(world.followed.AddOwn(5));
    CHECK(world.Look(0, 5, 0) == 0); // 이 세션의 것이다
    // 붙지 않으면 10초, 20초 뒤에 다시 부탁하고 그 뒤 40초를 기다려 그만둔다.
    CHECK(world.Look(0, 9, 5) == 9);
    CHECK(world.Look(10 * Second - 1, 9, 5) == 0);
    CHECK(world.Look(10 * Second, 9, 5) == 9);
    CHECK(world.Look(30 * Second - 1, 9, 5) == 0);
    CHECK(world.Look(30 * Second, 9, 5) == 9);
    CHECK(world.Look(70 * Second - 1, 9, 5) == 0);
    CHECK(world.Look(70 * Second, 9, 5) == -9);
    CHECK(world.Look(900 * Second, 9, 5) == 0);

    // 한 번 빠진 것은 끝난 것이 아니다. 두 번이면 번호를 물려받은 새 process다.
    CHECK(world.Look(901 * Second, 0, 5) == 0);
    CHECK(world.Look(902 * Second, 9, 5) == 0);
    CHECK(world.Look(903 * Second, 0, 5) == 0);
    CHECK(world.Look(904 * Second, 0, 5) == 0);
    CHECK(world.Look(905 * Second, 9, 5) == 9);

    // 붙었다가 떨어졌으면 사람이 그 세션을 끝낸 것이다.
    CHECK(world.Look(906 * Second, 0, 9) == 0);
    CHECK(world.Look(999 * Second, 9, 0) == 0);
    // 다른 디버거가 먼저 붙은 process는 떨어진 뒤에 부탁한다.
    CHECK(world.Look(1'000 * Second, 0, 7) == 0);
    CHECK(world.Look(1'001 * Second, 7, 0) == 7);
}

// 목록은 편집기 확장이 읽는 JSON 한 줄이다.
TEST(SparksTools_DapListsProcesses) {
    SystemAllocator allocator;
    const StringView arguments[] = {"--list"};
    FakeProcesses processes;
    DuplexChannel none(allocator);
    CHECK(RunDebugAdapter(allocator, platform::PhysicalFileSystem(), arguments, none, &processes) ==
          LspTestClean);
    CHECK(none.Output() == "[]\n");

    const FakeProcesses::Entry entries[] = {{7, "Mars \"Red\"", "Game", ""},
                                            {9, "", "Strata", "The program does not answer"}};
    processes.Set(entries);
    DuplexChannel two(allocator);
    CHECK(RunDebugAdapter(allocator, platform::PhysicalFileSystem(), arguments, two, &processes) ==
          LspTestClean);
    CHECK(two.Output() ==
          R"([{"process":7,"project":"Mars \"Red\"","kind":"Game"},)"
          R"({"process":9,"project":"","kind":"Strata","problem":"The program does not answer"}])"
          "\n");

    // 실제 목록에는 채널을 연 이 프로세스가 있다.
    Game game;
    REQUIRE(game.Build());
    DuplexChannel real(allocator);
    CHECK(RunDebugAdapter(allocator, platform::PhysicalFileSystem(), arguments, real) ==
          LspTestClean);
    StringBuilder<128> self(allocator);
    self.AppendFormat("{{\"process\":{},\"project\":\"Castle\",\"kind\":\"Test\"}}",
                      platform::CurrentProcessId());
    CHECK(real.Output().Contains(self.View()));
}

} // namespace sparks_tools_dap_tests_file
