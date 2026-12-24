#include "DapServer.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

#include "LspFraming.h"

namespace rocks::sparks::tools {
namespace detail {

namespace {

constexpr int32 DapExitClean = 0;
constexpr int32 DapExitUnclean = 1;
constexpr int32 DapExitError = 3;
// 처리하지 못한 알림이 이만큼 쌓이면 새 로그를 버린다.
constexpr usize MaxDapWaitingItems = 10'000;
constexpr StringView DapLogStart = R"({"event":"output")";

} // namespace

StringView DapText(JsonValue object, StringView name) noexcept {
    const JsonValue value = object.IsValid() ? object.Find(name) : JsonValue();
    return value.IsValid() && value.IsString() ? value.GetString() : StringView();
}

uint64 DapWhole(JsonValue object, StringView name, uint64 missing) noexcept {
    const JsonValue value = object.IsValid() ? object.Find(name) : JsonValue();
    if (!value.IsValid() || !value.IsNumber()) {
        return missing;
    }

    const auto number = value.TryGetUInt64();
    return number ? number.Value() : missing;
}

bool DapFlag(JsonValue object, StringView name, bool missing) noexcept {
    const JsonValue value = object.IsValid() ? object.Find(name) : JsonValue();
    return value.IsValid() && value.IsBool() ? value.GetBool() : missing;
}

DapServer::DapServer(Allocator& allocator, platform::FileSystem& files,
                     Span<const StringView> schemas, MessageChannel& channel,
                     DebugProcessList& processes) noexcept
    : allocator_(allocator), files_(files), schemas_(schemas), channel_(channel),
      processes_(processes), inbox_(allocator),
      answer_(allocator), sources_(allocator), expressions_(allocator, sources_),
      watched_(allocator), modules_(allocator),
      handles_(allocator), frames_(allocator), attachFolders_(allocator),
      request_(allocator), reply_(allocator),
      event_(allocator), problem_(allocator), fault_(allocator) {
}

DapServer::~DapServer() noexcept {
    CloseLink();
    if (requestReader_.IsJoinable()) {
        static_cast<void>(requestReader_.Join());
    }
}

void DapServer::CloseLink() noexcept {
    if (gameReader_.IsJoinable()) {
        link_.Shutdown();
        static_cast<void>(gameReader_.Join());
    }

    // 편집기 쪽 스레드가 pause를 쓰는 중일 수 있다.
    platform::LockGuard writing(linkWrite_);
    platform::LockGuard lock(mutex_);
    linked_ = false;
    link_.Close();
}

int32 DapServer::Run() noexcept {
    if (requestReader_.Start(&ReadRequests, this) != platform::ThreadStatus::Success) {
        return DapExitError;
    }

    int32 code = DapExitClean;
    while (!done_) {
        Item item(allocator_);
        Take(item);
        switch (item.kind) {
        case ItemKind::Request:
            HandleRequest(item.text.View());
            break;
        case ItemKind::RequestsEnd: {
            StringBuilder<128> line(allocator_);
            line.AppendFormat("sparks-dap: {}\n", item.text.IsEmpty()
                                                      ? StringView("the input ended without "
                                                                   "'disconnect'")
                                                      : item.text.View());
            channel_.Log(line.View());
            code = DapExitUnclean;
            done_ = true;
            break;
        }
        case ItemKind::Event:
            HandleEvent(item.text.View());
            break;
        case ItemKind::GameGone:
            CloseLink();
            ForgetGame();
            attached_ = false;
            Console("The program ended");
            SendEvent("terminated", [](LspOut&) noexcept {});
            // 목록을 만드는 중이면 기다리므로 알린 뒤에 한다.
            follower_.Reset();
            break;
        case ItemKind::Look:
            AddSessions();
            break;
        }
    }

    platform::LockGuard lock(mutex_);
    return outOfMemory_ || writeFailed_ ? DapExitError : code;
}

// --- 읽는 스레드 ---

void DapServer::ReadRequests(void* context) noexcept {
    DapServer& self = *static_cast<DapServer*>(context);
    LspReader reader(self.allocator_);
    JsonDocument document(self.allocator_);
    for (;;) {
        StringView body;
        StringView problem;
        auto frame = reader.Next(self.channel_, body, problem);
        if (!frame || frame.Value() != LspFrame::Message) {
            self.Push(ItemKind::RequestsEnd, frame ? problem : StringView("the input failed"));
            return;
        }

        StringView command;
        if (document.Parse(body).Succeeded() && document.Root().IsObject()) {
            command = DapText(document.Root(), "command");
        }

        const bool leaving = command == "disconnect";
        if (leaving) {
            platform::LockGuard lock(self.mutex_);
            self.leaving_ = true;
        }

        self.Push(ItemKind::Request, body);
        if (command == "pause") {
            self.PauseNow();
        }

        if (leaving) {
            // 답을 기다리는 본 스레드도 깨운다. 연결이 끊기면 게임은 breakpoint를 지우고 이어 간다.
            platform::LockGuard lock(self.mutex_);
            if (self.linked_) {
                self.link_.Shutdown();
            }

            return;
        }
    }
}

void DapServer::PauseNow() noexcept {
    platform::LockGuard writing(linkWrite_);
    {
        platform::LockGuard lock(mutex_);
        if (!linked_) {
            return;
        }
    }

    // 답은 쓰지 않는다(번호 0).
    static_cast<void>(link_.Write(R"({"id":0,"command":"pause"})"));
}

void DapServer::ReadGame(void* context) noexcept {
    DapServer& self = *static_cast<DapServer*>(context);
    String message(self.allocator_);
    JsonDocument document(self.allocator_);
    for (;;) {
        auto read = self.link_.Read(message);
        if (!read || !read.Value()) {
            break;
        }

        if (message.View().StartsWith(DapLogStart, StringComparison::CaseSensitive)) {
            platform::LockGuard lock(self.mutex_);
            if (self.inbox_.Size() - self.inboxHead_ >= MaxDapWaitingItems) {
                ++self.droppedLogs_;
                continue;
            }
        } else if (!message.View().StartsWith(R"({"event")", StringComparison::CaseSensitive)) {
            const bool parsed =
                document.Parse(message.View()).Succeeded() && document.Root().IsObject();
            const uint64 number = parsed ? DapWhole(document.Root(), "id", 0) : 0;
            platform::LockGuard lock(self.mutex_);
            if (number != 0 && number == self.awaited_) {
                self.answer_ = Move(message);
                self.answered_ = true;
                self.changed_.NotifyAll();
            }

            message = String(self.allocator_);
            continue;
        }

        self.Push(ItemKind::Event, message.View());
    }

    {
        platform::LockGuard lock(self.mutex_);
        self.linked_ = false;
        self.changed_.NotifyAll();
    }

    self.Push(ItemKind::GameGone, {});
}

void DapServer::Push(ItemKind kind, StringView text) noexcept {
    Item item(allocator_);
    item.kind = kind;
    const bool copied = item.text.TryAssign(text).IsOk();
    platform::LockGuard lock(mutex_);
    if (!copied || !inbox_.TryPushBack(Move(item))) {
        // 줄을 세울 수 없으면 본 스레드가 끝낸다.
        outOfMemory_ = true;
    }

    changed_.NotifyAll();
}

// --- 메시지 ---

void DapServer::Take(Item& item) noexcept {
    platform::LockGuard lock(mutex_);
    while (inboxHead_ == inbox_.Size() && !outOfMemory_) {
        static_cast<void>(changed_.Wait(mutex_));
    }

    if (inboxHead_ == inbox_.Size()) {
        item.kind = ItemKind::RequestsEnd;
        static_cast<void>(item.text.TryAssign("out of memory"));
        return;
    }

    item = Move(inbox_[inboxHead_]);
    if (++inboxHead_ == inbox_.Size()) {
        inbox_.Clear();
        inboxHead_ = 0;
    }
}

void DapServer::WriteMessage(const StringBuilderBase& text, const Result<void>& finished) noexcept {
    if (!finished || text.HasFailed()) {
        channel_.Log("sparks-dap: a message could not be made\n");
        writeFailed_ = true;
        return;
    }

    // 쓰지 못하면 편집기가 떠난 것이다. 읽는 쪽이 입력의 끝을 보고 끝낸다.
    if (!writeFailed_ && !LspWriteFrame(channel_, allocator_, text.View())) {
        channel_.Log("sparks-dap: the output failed\n");
        writeFailed_ = true;
    }
}

void DapServer::Respond(JsonValue request) noexcept {
    Respond(request, [](LspOut&) noexcept {});
}

void DapServer::Fail(JsonValue request, StringView message) noexcept {
    StringBuilder<512> text(allocator_);
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    out.Object().Key("seq").Number(++sequence_).Key("type").Text("response");
    out.Key("request_seq").Value(request.Find("seq")).Key("success").Flag(false);
    out.Key("command").Value(request.Find("command")).Key("message").Text(message);
    // format의 {}는 자리 표시라 글자를 변수로 준다.
    out.Key("body").Object().Key("error").Object().Key("id").Number(1).Key("format").Text("{text}");
    out.Key("variables").Object().Key("text").Text(message).End();
    out.Key("showUser").Flag(false).End().End().End();
    WriteMessage(text, writer.Finish());
}

void DapServer::Console(StringView text) noexcept {
    SendEvent("output", [&](LspOut& out) noexcept {
        StringBuilder<256> line(allocator_);
        line.Append(text).Append("\n");
        out.Key("category").Text("console").Key("output").Text(line.View());
    });
}

JsonValue DapServer::Ask(StringView command) noexcept {
    return Ask(command, [](LspOut&) noexcept {});
}

JsonValue DapServer::AskText(StringBuilderBase& text, const Result<void>& finished,
                             uint64 number) noexcept {
    problem_.Clear();
    if (!finished || text.HasFailed()) {
        problem_.Append("out of memory");
        return JsonValue();
    }

    {
        platform::LockGuard lock(mutex_);
        if (!linked_) {
            problem_.Append("No program is attached");
            return JsonValue();
        }

        awaited_ = number;
        answered_ = false;
    }

    bool written = false;
    {
        platform::LockGuard writing(linkWrite_);
        written = static_cast<bool>(link_.Write(text.View()));
    }

    String answer(allocator_);
    {
        platform::LockGuard lock(mutex_);
        while (written && !answered_ && linked_) {
            static_cast<void>(changed_.Wait(mutex_));
        }

        awaited_ = 0;
        if (answered_) {
            answer = Move(answer_);
            answer_ = String(allocator_);
        } else {
            problem_.Append("The program closed the connection");
            return JsonValue();
        }
    }

    if (!reply_.Parse(answer.View()).Succeeded()) {
        problem_.Append("The program sent an answer that is not JSON");
        return JsonValue();
    }

    const JsonValue root = reply_.Root();
    if (!DapFlag(root, "ok", false)) {
        problem_.Append(DapText(root, "error"));
        return JsonValue();
    }

    return root;
}

DapServer::Handler DapServer::FindHandler(StringView command) noexcept {
    struct Entry {
        StringView name;
        Handler handler;
    };
    static constexpr Entry Entries[] = {
        {"initialize", &DapServer::Initialize},
        {"attach", &DapServer::Attach},
        {"setBreakpoints", &DapServer::SetBreakpoints},
        {"setExceptionBreakpoints", &DapServer::SetExceptionBreakpoints},
        {"configurationDone", &DapServer::ConfigurationDone},
        {"threads", &DapServer::Threads},
        {"stackTrace", &DapServer::StackTrace},
        {"scopes", &DapServer::Scopes},
        {"variables", &DapServer::Variables},
        {"setVariable", &DapServer::SetVariable},
        {"evaluate", &DapServer::Evaluate},
        {"exceptionInfo", &DapServer::ExceptionInfo},
        {"continue", &DapServer::Resume},
        {"next", &DapServer::Resume},
        {"stepIn", &DapServer::Resume},
        {"stepOut", &DapServer::Resume},
        {"pause", &DapServer::Pause},
        {"disconnect", &DapServer::Disconnect},
    };
    for (const Entry& entry : Entries) {
        if (entry.name == command) {
            return entry.handler;
        }
    }

    return nullptr;
}

void DapServer::HandleRequest(StringView text) noexcept {
    const bool parsed = request_.Parse(text).Succeeded() && request_.Root().IsObject();
    const JsonValue request = parsed ? request_.Root() : JsonValue();
    if (parsed && DapText(request, "type") == "response") {
        HandleResponse(request);
        return;
    }

    if (!parsed || DapText(request, "type") != "request" || !request.Find("seq").IsValid() ||
        !request.Find("command").IsValid()) {
        channel_.Log("sparks-dap: a message that is not a request was ignored\n");
        return;
    }

    const Handler handler = FindHandler(DapText(request, "command"));
    if (handler == nullptr) {
        Fail(request, "The Sparks debugger does not know this request");
        return;
    }

    (this->*handler)(request, request.Find("arguments"));
}

// --- 수명 ---

void DapServer::Initialize(JsonValue request, JsonValue arguments) noexcept {
    linesFromOne_ = DapFlag(arguments, "linesStartAt1", true);
    refreshes_ = DapFlag(arguments, "supportsInvalidatedEvent", false);
    startsSessions_ = DapFlag(arguments, "supportsStartDebuggingRequest", false);
    Respond(request, [](LspOut& out) noexcept {
        out.Key("supportsConfigurationDoneRequest").Flag(true);
        out.Key("supportsEvaluateForHovers").Flag(true);
        out.Key("supportsConditionalBreakpoints").Flag(true);
        out.Key("supportsHitConditionalBreakpoints").Flag(true);
        out.Key("supportsLogPoints").Flag(true);
        out.Key("supportsSetVariable").Flag(true);
        out.Key("supportsExceptionInfoRequest").Flag(true);
        out.Key("exceptionBreakpointFilters").Array().Object();
        out.Key("filter").Text("fault").Key("label").Text("Script faults");
        out.Key("description").Text("Stop where a script fails");
        out.Key("default").Flag(true).End().EndArray();
    });
}

void DapServer::ConfigurationDone(JsonValue request, JsonValue) noexcept {
    configured_ = true;
    Respond(request);
    if (bound_) {
        StartGame();
    }
}

void DapServer::Pause(JsonValue request, JsonValue) noexcept {
    // 읽는 스레드가 이미 게임에 전했다.
    Respond(request);
}

void DapServer::Disconnect(JsonValue request, JsonValue) noexcept {
    // 연결을 끊는 일은 읽는 스레드가 했다.
    Respond(request);
    done_ = true;
}

// --- 게임의 알림 ---

void DapServer::HandleEvent(StringView text) noexcept {
    if (!event_.Parse(text).Succeeded() || !event_.Root().IsObject()) {
        return;
    }

    const JsonValue event = event_.Root();
    const StringView name = DapText(event, "event");
    if (name == "started") {
        bound_ = true;
        ReadModules(event);
        MatchAll();
        if (configured_) {
            StartGame();
        }
    } else if (name == "modules") {
        ReadModules(event);
        MatchAll();
    } else if (name == "continued") {
        // 게임 쪽에서 이어 갔다(Strata의 Resume, 창 닫기).
        NoteContinued();
        ForgetStop();
    } else if (name == "ended") {
        ForgetGame();
        Console("The game ended; waiting for the next one");
    } else if (name == "stopped") {
        ForgetStop();
        stopped_ = true;
        const StringView reason = DapText(event, "reason");
        const bool faulted = reason == "fault";
        static_cast<void>(fault_.TryAssign(DapText(event, "fault")));
        SendEvent("stopped", [&](LspOut& out) noexcept {
            out.Key("reason").Text(faulted ? StringView("exception") : reason);
            if (faulted) {
                out.Key("description").Text("Paused on a script fault");
                out.Key("text").Text(fault_.View());
            }

            out.Key("threadId").Number(1).Key("allThreadsStopped").Flag(true);
        });
    } else if (name == "output") {
        const StringView level = DapText(event, "level");
        const StringView path = DapText(event, "path");
        StringBuilder<512> line(allocator_);
        if (path.IsEmpty()) {
            line.AppendFormat("[{}][{}] ", level, DapText(event, "category"));
        }

        line.Append(DapText(event, "text")).Append("\n");
        SendEvent("output", [&](LspOut& out) noexcept {
            // breakpoint가 남긴 줄은 그 자리를 안다.
            if (!path.IsEmpty()) {
                WriteSource(out, path);
                out.Key("line").Number(ClientLine(DapWhole(event, "line", 1)));
            }

            out.Key("category")
                .Text(level == "Error" || level == "Fatal" ? StringView("stderr")
                                                           : StringView("stdout"));
            out.Key("output").Text(line.View());
        });
        uint64 dropped = 0;
        {
            platform::LockGuard lock(mutex_);
            if (inboxHead_ == inbox_.Size()) {
                dropped = droppedLogs_;
                droppedLogs_ = 0;
            }
        }

        if (dropped != 0) {
            StringBuilder<128> note(allocator_);
            note.AppendFormat("{} log lines were not shown because the editor reads too slowly",
                              dropped);
            Console(note.View());
        }
    }
}

void DapServer::ReadModules(JsonValue event) noexcept {
    modules_.Clear();
    const JsonValue list = event.Find("modules");
    for (usize index = 0; list.IsValid() && list.IsArray() && index < list.Size(); ++index) {
        GameModule module(allocator_);
        if (!module.path.TryAssign(DapText(list.At(index), "path")) ||
            !module.hash.TryAssign(DapText(list.At(index), "hash")) ||
            !modules_.TryPushBack(Move(module))) {
            Console("Out of memory: some modules are not known to the debugger");
            return;
        }
    }

    // 게임이 새 코드를 읽었으면 파일도 바뀌었다.
    RefreshSources();
}

void DapServer::RefreshSources() noexcept {
    StringBuilder<256> problem(allocator_);
    expressions_.Clear();
    auto read = sources_.Refresh(files_, problem);
    if (!read) {
        problem.Clear();
        problem.Append(ErrorCodeName(read.Error()));
    }

    if (!read || !read.Value()) {
        StringBuilder<512> text(allocator_);
        text.AppendFormat("The Sparks sources could not be read: {}", problem.View());
        Console(text.View());
    }
}

void DapServer::StartGame() noexcept {
    if (!stopOnFault_ && !Ask("setStopOnFault", [](LspOut& out) noexcept {
                              out.Key("enabled").Flag(false);
                          }).IsValid()) {
        Console(problem_.View());
    }

    // 게임이 그 사이 끝났으면 다음 started에서 다시 한다.
    static_cast<void>(Ask("start"));
}

void DapServer::ForgetStop() noexcept {
    stopped_ = false;
    handles_.Clear();
    frames_.Clear();
}

void DapServer::NoteContinued() noexcept {
    if (stopped_) {
        SendEvent("continued", [](LspOut& out) noexcept {
            out.Key("threadId").Number(1).Key("allThreadsContinued").Flag(true);
        });
    }
}

void DapServer::ForgetGame() noexcept {
    NoteContinued();
    ForgetStop();
    bound_ = false;
    modules_.Clear();
    MatchAll();
}

} // namespace detail

int32 RunDebugAdapter(Allocator& allocator, platform::FileSystem& files,
                      Span<const StringView> arguments, MessageChannel& channel,
                      DebugProcessList* processes) noexcept {
    constexpr int32 ExitUsageError = 2;
    constexpr int32 ExitError = 3;
    detail::LocalDebugProcessList local(allocator);
    DebugProcessList& list = processes != nullptr ? *processes : local;
    Array<StringView> schemas(allocator);
    bool listing = false;
    for (usize at = 0; at < arguments.Size(); ++at) {
        if (arguments[at] == "--stdio") {
            continue;
        }

        if (arguments[at] == "--list") {
            listing = true;
            continue;
        }

        if (arguments[at] == "--schema" && at + 1 < arguments.Size()) {
            if (!schemas.TryPushBack(arguments[++at])) {
                return ExitError;
            }

            continue;
        }

        StringBuilder<256> text(allocator);
        text.AppendFormat("sparks-dap: unknown argument '{}'\nusage: sparks-lsp dap [--stdio] "
                          "[--schema <folder>]... | dap --list\n",
                          arguments[at]);
        channel.Log(text.View());
        return ExitUsageError;
    }

    if (listing) {
        Array<DebugProcess> found(allocator);
        StringBuilder<> text(allocator);
        auto done = list.List(found);
        if (done) {
            done = detail::DapWriteProcesses(text, found);
        }

        if (done) {
            done = text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                    : channel.Write(text.View());
        }

        if (!done) {
            StringBuilder<128> line(allocator);
            line.AppendFormat("sparks-dap: the programs could not be listed ({})\n",
                              ErrorCodeName(done.Error()));
            channel.Log(line.View());
        }

        return done ? detail::DapExitClean : ExitError;
    }

    detail::DapServer server(allocator, files, schemas.View(), channel, list);
    return server.Run();
}

} // namespace rocks::sparks::tools
