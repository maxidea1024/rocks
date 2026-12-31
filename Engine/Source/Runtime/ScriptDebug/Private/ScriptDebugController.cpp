#include <ScriptDebug/ScriptDebugController.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Clock.h>
#include "ScriptDebugLog.h"

namespace rocks {

namespace {

using sparks::BytecodeBank;
using sparks::BytecodeModule;
using sparks::VmStopAction;
using sparks::VmValueView;

// 한 번에 보내는 자식과 frame의 상한이다(4.5절).
constexpr uint32 MaxChildrenAtOnce = 100;
constexpr uint32 MaxFramesAtOnce = 100;
// 한 줄로 보이는 값의 최대 byte 수다. 긴 값은 펼쳐 본다.
constexpr usize MaxValueBytes = 1'024;
// 로그 breakpoint 한 줄의 최대 byte 수다.
constexpr usize MaxMessageBytes = 16 * 1'024;
constexpr StringView FrameEnded = "This frame has ended";

JsonWriterOptions Compact() noexcept {
    JsonWriterOptions options;
    options.compact = true;
    return options;
}

StringView StopReasonName(sparks::VmStopReason reason) noexcept {
    switch (reason) {
    case sparks::VmStopReason::Breakpoint:
        return "breakpoint";
    case sparks::VmStopReason::Step:
        return "step";
    case sparks::VmStopReason::Pause:
        return "pause";
    case sparks::VmStopReason::Fault:
        return "fault";
    }

    return "step";
}

StringView ModulePath(const BytecodeModule& module) noexcept {
    return module.path == sparks::NoBytecodeIndex ? StringView() : module.String(module.path);
}

// owner 안의 자식 name까지의 경로를 out에 둔다: `Hinge` + `Limits` → `Hinge.Limits`, `[2]`는 그대로
// 붙는다.
Result<void> JoinPath(StringView owner, StringView name, String& out) noexcept {
    if (auto assigned = out.TryAssign(owner); !assigned) {
        return assigned;
    }

    if (!owner.IsEmpty() && !name.IsEmpty() && name.Data()[0] != '[') {
        if (auto dotted = out.TryAppend("."); !dotted) {
            return dotted;
        }
    }

    return out.TryAppend(name);
}

StringView FunctionName(const sparks::VmLinkedModule& module, uint32 function) noexcept {
    const BytecodeModule& code = module.Module();
    return function < code.functions.Size() ? code.String(code.functions[function].name)
                                            : StringView();
}

// 이름·모듈·줄·열 묶음이다(frame과 정지 알림이 같은 모양).
void WritePlace(JsonWriter& writer, const sparks::VmLinkedModule& module, uint32 function,
                const sparks::BytecodeLocation& location) noexcept {
    static_cast<void>(writer.Key("function"));
    static_cast<void>(writer.String(FunctionName(module, function)));
    static_cast<void>(writer.Key("path"));
    static_cast<void>(writer.String(ModulePath(module.Module())));
    static_cast<void>(writer.Key("line"));
    static_cast<void>(writer.UInt64(location.line));
    static_cast<void>(writer.Key("column"));
    static_cast<void>(writer.UInt64(location.column));
}

// 모듈 원문의 hash를 16진 글자로 적은 것이다.
struct HashText {
    explicit HashText(const BytecodeModule& module) noexcept {
        constexpr char Digits[] = "0123456789abcdef";
        for (usize index = 0; index < sparks::BytecodeHashBytes; ++index) {
            text[index * 2] = Digits[module.contentHash[index] >> 4];
            text[index * 2 + 1] = Digits[module.contentHash[index] & 15];
        }
    }

    StringView View() const noexcept {
        return StringView(text, sizeof(text));
    }

    char text[sparks::BytecodeHashBytes * 2];
};

// text를 최대 bytes까지 글자 경계에서 자른다.
StringView Shorten(StringView text, usize bytes) noexcept {
    if (text.ByteCount() <= bytes) {
        return text;
    }

    while (bytes != 0 && (static_cast<uint8>(text.Data()[bytes]) & 0xC0) == 0x80) {
        --bytes;
    }

    return text.SliceBytes(0, bytes);
}

} // namespace

ScriptDebugController::ScriptDebugController(Allocator& allocator, ScriptDebugPump& pump) noexcept
    : allocator_(allocator), pump_(pump), server_(allocator, *this), debugger_(allocator, *this),
      breakpoints_(allocator), expandables_(allocator), probes_(allocator), refusal_(allocator) {
}

ScriptDebugController::~ScriptDebugController() noexcept {
    Close();
}

Result<void> ScriptDebugController::Open(StringView project, StringView kind) noexcept {
    return server_.Open(project, kind);
}

void ScriptDebugController::Close() noexcept {
    Unbind();
    logConnection_.Store<platform::MemoryOrder::Release>(0);
    server_.Close();
    connection_ = 0;
    receivedPauses_ = 0;
    appliedPause_ = 0;
    handledPauses_ = 0;
}

// ---- 묶기 ----

Result<void> ScriptDebugController::Bind(sparks::VmSession& session,
                                         ScriptDebugHost& host) noexcept {
    if (session_ != nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    session_ = &session;
    host_ = &host;
    abandoned_ = false;
    Start();
    Poll();
    return Result<void>::Success();
}

void ScriptDebugController::Unbind() noexcept {
    if (session_ == nullptr) {
        return;
    }

    AllowPause(false);
    breakpoints_.Clear(debugger_);
    static_cast<void>(debugger_.Detach());
    detaching_ = false;
    started_ = false;
    session_ = nullptr;
    host_ = nullptr;
    if (connection_ != 0) {
        StringBuilder<64> text(allocator_);
        JsonWriter writer(text, Compact());
        static_cast<void>(writer.BeginObject());
        static_cast<void>(writer.Key("event"));
        static_cast<void>(writer.String("ended"));
        static_cast<void>(writer.EndObject());
        Send(text, writer.Finish());
    }
}

void ScriptDebugController::Start() noexcept {
    if (connection_ == 0 || session_ == nullptr || abandoned_) {
        return;
    }

    started_ = false;
    if (!debugger_.Attached()) {
        if (auto attached = debugger_.Attach(*session_); !attached) {
            Log::Error(LogScriptDebug, "The Sparks debugger could not attach to the game ({Error})",
                       ErrorCodeName(attached.Error()));
            return;
        }
    }

    detaching_ = false;
    debugger_.SetStopOnFault(true);
    AllowPause(true);
    // adapter는 이 알림마다 breakpoint를 다시 보낸다.
    static_cast<void>(ModulesChanged());
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, Compact());
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key("event"));
    static_cast<void>(writer.String("started"));
    static_cast<void>(Modules(JsonValue(), writer));
    static_cast<void>(writer.EndObject());
    Send(text, writer.Finish());
}

void ScriptDebugController::Disarm() noexcept {
    breakpoints_.Clear(debugger_);
    debugger_.SetStopOnFault(false);
    AllowPause(false);
}

void ScriptDebugController::AllowPause(bool allowed) noexcept {
    platform::LockGuard<platform::Mutex> lock(pauseMutex_);
    canPause_ = allowed;
}

void ScriptDebugController::Abandon() noexcept {
    abandoned_ = true;
    Disarm();
    detaching_ = true;
    ResumeUnasked();
}

void ScriptDebugController::Continue() noexcept {
    waiting_ = false;
    ResumeUnasked();
}

void ScriptDebugController::ResumeUnasked() noexcept {
    pump_.Wake();
    if (!stopped_) {
        return;
    }

    // 디버거가 방금 step을 시켰어도 이쪽이 이긴다.
    action_ = VmStopAction::Continue;
    if (resuming_) {
        return;
    }

    resuming_ = true;
    if (connection_ != 0) {
        StringBuilder<64> text(allocator_);
        JsonWriter writer(text, Compact());
        static_cast<void>(writer.BeginObject());
        static_cast<void>(writer.Key("event"));
        static_cast<void>(writer.String("continued"));
        static_cast<void>(writer.EndObject());
        Send(text, writer.Finish());
    }
}

// ---- 요청 처리 ----

bool ScriptDebugController::OnReceived(StringView message) noexcept {
    // 도는 실행을 멈추는 요청은 게임 스레드가 큐를 볼 때까지 기다리지 않는다. 큐에도 넣어 답한다.
    if (message.Contains("\"pause\"")) {
        JsonDocument document(allocator_);
        static_cast<void>(document.Parse(message));
        const JsonValue command =
            document.Root().IsValid() ? document.Root().Find("command") : JsonValue();
        if (command.IsValid() && command.IsString() && command.GetString() == "pause") {
            platform::LockGuard<platform::Mutex> lock(pauseMutex_);
            ++receivedPauses_;
            if (canPause_) {
                debugger_.RequestPause();
                appliedPause_ = receivedPauses_;
            }
        }
    }

    return false;
}

void ScriptDebugController::OnQueued() noexcept {
    pump_.Wake();
}

void ScriptDebugController::Poll() noexcept {
    if (detaching_ && debugger_.Detach()) {
        detaching_ = false;
    }

    sparks::DebugLinkEvent event(allocator_);
    while (server_.TryTake(event)) {
        Take(event);
    }

    if (connection_ == 0 || session_ == nullptr) {
        return;
    }

    if (ModulesChanged()) {
        StringBuilder<> text(allocator_);
        JsonWriter writer(text, Compact());
        static_cast<void>(writer.BeginObject());
        static_cast<void>(writer.Key("event"));
        static_cast<void>(writer.String("modules"));
        static_cast<void>(Modules(JsonValue(), writer));
        static_cast<void>(writer.EndObject());
        Send(text, writer.Finish());
    }

    if (const uint64 dropped = server_.TakeDroppedLogs(); dropped != 0) {
        StringBuilder<96> text(allocator_);
        text.AppendFormat("{} log lines were not sent because the debugger reads too slowly",
                          dropped);
        WriteLog("Warning", "Sparks", text.View());
    }
}

void ScriptDebugController::WaitForStart(bool untilAttached) noexcept {
    if (!server_.IsOpen() || session_ == nullptr) {
        return;
    }

    // 이번 기다림은 `start`를 한 번 받으면 끝난다. 디버거가 바로 떠나 Poll 한 번에 둘 다 와도 같다.
    waiting_ = true;
    Poll();
    const auto waits = [&] {
        return waiting_ && !started_ && !abandoned_ && (untilAttached || connection_ != 0);
    };
    if (!waits()) {
        waiting_ = false;
        return;
    }

    ScriptDebugStop reason;
    reason.waiting = true;
    pump_.Stopped(reason);
    const uint64 begin = platform::MonotonicNanoseconds();
    while (waits()) {
        if (!pump_.Wait()) {
            Abandon();
        }

        Poll();
    }

    waiting_ = false;
    const uint64 stopped = platform::MonotonicNanoseconds() - begin;
    pump_.Resumed(stopped);
    host_->OnResumed(stopped);
}

void ScriptDebugController::Take(sparks::DebugLinkEvent& event) noexcept {
    switch (event.kind) {
    case sparks::DebugLinkEventKind::Connected:
        connection_ = event.connection;
        logConnection_.Store<platform::MemoryOrder::Release>(event.connection);
        Log::Info(LogScriptDebug, "A Sparks debugger attached");
        // 멈춰 있을 때 새 연결이 오는 일은 없다(끊기면 이어 간다).
        Start();
        break;
    case sparks::DebugLinkEventKind::Message:
        if (event.connection == connection_) {
            Handle(event.message.View());
        }

        break;
    case sparks::DebugLinkEventKind::Disconnected:
        if (event.connection != connection_) {
            break;
        }

        Log::Info(LogScriptDebug, "The Sparks debugger detached");
        connection_ = 0;
        logConnection_.Store<platform::MemoryOrder::Release>(0);
        started_ = false;
        Disarm();
        // 멈춰 있었으면 이어 간다. 디버거가 죽어도 게임은 멈춘 채 남지 않는다.
        detaching_ = !debugger_.Detach();
        action_ = VmStopAction::Continue;
        resuming_ = true;
        break;
    }
}

const ScriptDebugController::Command* ScriptDebugController::FindCommand(StringView name) noexcept {
    using Self = ScriptDebugController;
    static constexpr Command Commands[] = {
        {"modules", &Self::Modules, When::Bound},
        {"matchLines", &Self::MatchLines, When::Bound},
        {"setBreakpoints", &Self::SetBreakpoints, When::Bound},
        {"setStopOnFault", &Self::SetStopOnFault, When::Bound},
        {"start", &Self::StartRunning, When::Bound},
        {"pause", &Self::Pause, When::Bound},
        {"continue", &Self::Resume, When::Stopped},
        {"stepOver", &Self::Resume, When::Stopped},
        {"stepInto", &Self::Resume, When::Stopped},
        {"stepOut", &Self::Resume, When::Stopped},
        {"executions", &Self::Executions, When::Stopped},
        {"frames", &Self::Frames, When::Stopped},
        {"locals", &Self::Locals, When::Stopped},
        {"children", &Self::Children, When::Stopped},
        {"evaluate", &Self::Evaluate, When::Stopped},
        {"setLocal", &Self::SetLocal, When::Stopped},
        {"setField", &Self::SetField, When::Stopped},
        {"world", &Self::World, When::Stopped},
    };
    for (const Command& command : Commands) {
        if (command.name == name) {
            return &command;
        }
    }

    return nullptr;
}

void ScriptDebugController::Handle(StringView message) noexcept {
    refusal_.Clear();
    JsonDocument document(allocator_);
    static_cast<void>(document.Parse(message));
    const JsonValue request = document.Root();
    const JsonValue id = request.IsValid() ? request.Find("id") : JsonValue();
    const JsonValue name = request.IsValid() ? request.Find("command") : JsonValue();
    if (name.IsValid() && name.IsString() && name.GetString() == "pause") {
        ++handledPauses_; // OnReceived가 센 순서와 같다
    }

    const auto number =
        id.IsValid() ? id.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
    if (!number || !name.IsValid() || !name.IsString()) {
        Log::Warning(LogScriptDebug, "The Sparks debugger sent a message that is not a request");
        return;
    }

    // 답을 다 만든 뒤에 이어 가기를 시작하므로(resuming_), 답은 늘 다음 정지 알림보다 먼저다.
    StringBuilder<> body(allocator_);
    JsonWriter writer(body, Compact());
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key("id"));
    static_cast<void>(writer.UInt64(number.Value()));
    static_cast<void>(writer.Key("ok"));
    static_cast<void>(writer.Bool(true));
    const Command* const command = FindCommand(name.GetString());
    Result<void> handled = Result<void>::Success();
    if (command == nullptr) {
        handled = Refuse("The game does not know this request");
    } else if (command->when != When::Always && session_ == nullptr) {
        handled = Refuse("No game is running");
    } else if (command->when == When::Stopped && !stopped_) {
        handled = Refuse("The game is running");
    } else {
        handled = (this->*command->handler)(request, writer);
    }

    if (handled) {
        static_cast<void>(writer.EndObject());
        Send(body, writer.Finish());
        return;
    }

    StringBuilder<512> refusal(allocator_);
    JsonWriter refused(refusal, Compact());
    static_cast<void>(refused.BeginObject());
    static_cast<void>(refused.Key("id"));
    static_cast<void>(refused.UInt64(number.Value()));
    static_cast<void>(refused.Key("ok"));
    static_cast<void>(refused.Bool(false));
    static_cast<void>(refused.Key("error"));
    static_cast<void>(refused.String(
        refusal_.View().IsEmpty() ? StringView(ErrorCodeName(handled.Error())) : refusal_.View()));
    static_cast<void>(refused.EndObject());
    Send(refusal, refused.Finish());
}

void ScriptDebugController::Send(const StringBuilderBase& text,
                                 const Result<void>& finished) noexcept {
    Result<void> sent = !finished          ? Result<void>::Failure(finished.Error())
                        : text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                           : server_.Send(connection_, text.View());
    if (!sent) {
        Log::Error(LogScriptDebug, "A message to the Sparks debugger could not be sent ({Error})",
                   ErrorCodeName(sent.Error()));
    }
}

void ScriptDebugController::WriteLog(StringView level, StringView category,
                                     StringView text) noexcept {
    WriteOutput(level, category, text, nullptr);
}

void ScriptDebugController::WriteOutput(StringView level, StringView category, StringView text,
                                        const sparks::VmStop* stop) noexcept {
    const uint64 connection = logConnection_.Load<platform::MemoryOrder::Acquire>();
    if (connection == 0) {
        return;
    }

    StringBuilder<512> message(allocator_);
    JsonWriter writer(message, Compact());
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key("event"));
    static_cast<void>(writer.String("output"));
    static_cast<void>(writer.Key("level"));
    static_cast<void>(writer.String(level));
    static_cast<void>(writer.Key("category"));
    static_cast<void>(writer.String(category));
    static_cast<void>(writer.Key("text"));
    static_cast<void>(writer.String(text));
    if (stop != nullptr) {
        WritePlace(writer, *stop->module, stop->function, stop->location);
    }

    static_cast<void>(writer.EndObject());
    if (writer.Finish()) {
        static_cast<void>(server_.SendLog(connection, message.View()));
    }
}

bool ScriptDebugController::ModulesChanged() noexcept {
    const bool changed = modulesSeen_ != debugger_.Revision();
    modulesSeen_ = debugger_.Revision();
    return changed;
}

const BytecodeModule* ScriptDebugController::FindModule(StringView path) const noexcept {
    for (const sparks::VmLinkedModule* module : session_->Modules()) {
        if (module->Module().path != sparks::NoBytecodeIndex &&
            ModulePath(module->Module()) == path) {
            return &module->Module();
        }
    }

    return nullptr;
}

// ---- 정지 ----

bool ScriptDebugController::Accepts(const sparks::VmStop& stop) noexcept {
    ScriptDebugVerdict verdict(allocator_);
    const BytecodeModule& code = stop.module->Module();
    const BytecodeModule* const live =
        code.path == sparks::NoBytecodeIndex ? nullptr : FindModule(ModulePath(code));
    if (auto judged = breakpoints_.Judge(debugger_, stop, live, verdict); !judged) {
        // 정하지 못했으면 멈춘다.
        WriteOutput("Error", "Breakpoint", ErrorCodeName(judged.Error()), &stop);
        return true;
    }

    for (const String& message : verdict.messages) {
        WriteOutput("Info", "Breakpoint", Shorten(message.View(), MaxMessageBytes), &stop);
    }

    for (const String& problem : verdict.problems) {
        WriteOutput("Error", "Breakpoint", problem.View(), &stop);
    }

    return verdict.stops;
}

VmStopAction ScriptDebugController::OnStopped(sparks::VmDebugger& debugger,
                                              const sparks::VmStop& stop) noexcept {
    if (connection_ == 0 || abandoned_) {
        return VmStopAction::Continue;
    }

    if (stop.reason == sparks::VmStopReason::Breakpoint && !Accepts(stop)) {
        return VmStopAction::Ignore;
    }

    stopped_ = true;
    resuming_ = false;
    // 멈춰 있을 때 온 pause는 이미 이루어진 것이다. 멈추는 사이에 온 것도 같다. 재개한 뒤에 다시
    // 멈추지 않는다.
    AllowPause(false);
    debugger.CancelPause();
    action_ = VmStopAction::Continue;
    const uint64 begin = platform::MonotonicNanoseconds();
    StringBuilder<512> text(allocator_);
    JsonWriter writer(text, Compact());
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key("event"));
    static_cast<void>(writer.String("stopped"));
    static_cast<void>(writer.Key("reason"));
    static_cast<void>(writer.String(StopReasonName(stop.reason)));
    if (stop.reason == sparks::VmStopReason::Fault) {
        static_cast<void>(writer.Key("fault"));
        static_cast<void>(writer.String(sparks::VmFaultKindName(stop.fault)));
    }

    WritePlace(writer, *stop.module, stop.function, stop.location);
    static_cast<void>(writer.EndObject());
    Send(text, writer.Finish());
    ScriptDebugStop reason;
    reason.path = ModulePath(stop.module->Module());
    reason.line = stop.location.line;
    if (stop.reason == sparks::VmStopReason::Fault) {
        reason.fault = sparks::VmFaultKindName(stop.fault);
    }

    pump_.Stopped(reason);
    sparks::DebugLinkEvent event(allocator_);
    // 이어 가라는 요청 뒤에 온 것은 다음 Poll이나 다음 정지가 처리한다.
    while (!resuming_) {
        if (server_.TryTake(event)) {
            Take(event);
        } else if (!pump_.Wait()) {
            Abandon();
        }
    }

    ReleaseExpandables();
    stopped_ = false;
    AllowPause(connection_ != 0 && !abandoned_);
    const uint64 stopped = platform::MonotonicNanoseconds() - begin;
    pump_.Resumed(stopped);
    host_->OnResumed(stopped);
    return action_;
}

void ScriptDebugController::OnModuleUnavailable(const sparks::VmLinkedModule& module,
                                                ErrorCode error) noexcept {
    Log::Error(LogScriptDebug, "Breakpoints in {Module} do not work because of {Error}",
               ModulePath(module.Module()), ErrorCodeName(error));
}

void ScriptDebugController::ReleaseExpandables() noexcept {
    for (Expandable& item : expandables_) {
        if (item.value.bank == BytecodeBank::Buf) {
            session_->Execution().Release(const_cast<sparks::VmBuffer*>(item.value.Buffer()));
        }
    }

    expandables_.Clear();
    probes_.Clear();
}

// ---- 요청 하나하나 ----

Result<void> ScriptDebugController::Refuse(StringView reason) noexcept {
    refusal_.Clear();
    refusal_.Append(reason);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<uint32> ScriptDebugController::Number(const JsonValue& request, StringView name) noexcept {
    const JsonValue value = request.Find(name);
    const auto number =
        value.IsValid() ? value.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
    if (!number || number.Value() > NumericLimits<uint32>::Max()) {
        // 여러 칸이 틀리면 첫 까닭을 알린다.
        if (refusal_.View().IsEmpty()) {
            refusal_.AppendFormat("'{}' must be a non-negative integer", name);
        }

        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint32>::Success(static_cast<uint32>(number.Value()));
}

Result<StringView> ScriptDebugController::Text(const JsonValue& request, StringView name) noexcept {
    const JsonValue value = request.Find(name);
    if (!value.IsValid() || !value.IsString()) {
        refusal_.Clear();
        refusal_.AppendFormat("'{}' must be text", name);
        return Result<StringView>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<StringView>::Success(value.GetString());
}

Result<void> ScriptDebugController::Modules(const JsonValue&, JsonWriter& answer) noexcept {
    static_cast<void>(answer.Key("modules"));
    static_cast<void>(answer.BeginArray());
    for (const sparks::VmLinkedModule* module : session_->Modules()) {
        const BytecodeModule& code = module->Module();
        static_cast<void>(answer.BeginObject());
        static_cast<void>(answer.Key("path"));
        static_cast<void>(answer.String(ModulePath(code)));
        static_cast<void>(answer.Key("hash"));
        static_cast<void>(answer.String(HashText(code).View()));
        static_cast<void>(answer.EndObject());
    }

    return answer.EndArray();
}

Result<void> ScriptDebugController::MatchLines(const JsonValue& request,
                                               JsonWriter& answer) noexcept {
    auto path = Text(request, "path");
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    const JsonValue wanted = request.Find("lines");
    if (!wanted.IsValid() || !wanted.IsArray()) {
        return Refuse("'lines' must be an array");
    }

    const BytecodeModule* const module = FindModule(path.Value());
    static_cast<void>(answer.Key("hash"));
    static_cast<void>(module == nullptr ? answer.String("")
                                        : answer.String(HashText(*module).View()));
    static_cast<void>(answer.Key("lines"));
    static_cast<void>(answer.BeginArray());
    Array<sparks::BytecodeLocation> places(allocator_);
    for (usize index = 0; index < wanted.Size(); ++index) {
        const auto line = wanted.At(index).TryGetUInt64();
        if (!line || line.Value() == 0 || line.Value() > NumericLimits<uint32>::Max()) {
            return Refuse("Every line must be a positive integer");
        }

        places.Clear();
        if (module != nullptr) {
            if (auto found =
                    sparks::VmBreakpointPlaces(*module, static_cast<uint32>(line.Value()), places);
                !found) {
                return found;
            }
        }

        static_cast<void>(answer.BeginArray());
        for (const sparks::BytecodeLocation& place : places) {
            static_cast<void>(answer.BeginObject());
            static_cast<void>(answer.Key("line"));
            static_cast<void>(answer.UInt64(place.line));
            static_cast<void>(answer.Key("column"));
            static_cast<void>(answer.UInt64(place.column));
            static_cast<void>(answer.EndObject());
        }

        static_cast<void>(answer.EndArray());
    }

    return answer.EndArray();
}

Result<void> ScriptDebugController::SetBreakpoints(const JsonValue& request,
                                                   JsonWriter& answer) noexcept {
    auto path = Text(request, "path");
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    const JsonValue wanted = request.Find("breakpoints");
    if (!wanted.IsValid() || !wanted.IsArray()) {
        return Refuse("'breakpoints' must be an array");
    }

    // 식은 adapter가 본 원문으로 컴파일한 것이다. 그 사이 게임이 다른 코드를 읽었으면 받지 않는다.
    const BytecodeModule* const module = FindModule(path.Value());
    if (const JsonValue hash = request.Find("hash"); hash.IsValid() && hash.IsString() &&
                                                     module != nullptr &&
                                                     hash.GetString() != HashText(*module).View()) {
        return Refuse("The game has loaded other code for this module");
    }

    Array<uint32> matched(allocator_);
    if (auto set = breakpoints_.Set(debugger_, module, path.Value(), wanted, matched, refusal_);
        !set) {
        return set;
    }

    static_cast<void>(answer.Key("lines"));
    static_cast<void>(answer.BeginArray());
    for (const uint32 line : matched) {
        static_cast<void>(answer.UInt64(line));
    }

    return answer.EndArray();
}

Result<void> ScriptDebugController::SetStopOnFault(const JsonValue& request, JsonWriter&) noexcept {
    const JsonValue enabled = request.Find("enabled");
    if (!enabled.IsValid() || !enabled.IsBool()) {
        return Refuse("'enabled' must be true or false");
    }

    debugger_.SetStopOnFault(enabled.GetBool());
    return Result<void>::Success();
}

Result<void> ScriptDebugController::Pause(const JsonValue&, JsonWriter&) noexcept {
    // 읽는 스레드가 이미 실행에 알렸거나, 멈춰 있어 이미 이루어진 요청이면 할 일이 없다.
    platform::LockGuard<platform::Mutex> lock(pauseMutex_);
    if (handledPauses_ > appliedPause_ && !stopped_) {
        debugger_.RequestPause();
    }

    return Result<void>::Success();
}

Result<void> ScriptDebugController::StartRunning(const JsonValue&, JsonWriter&) noexcept {
    started_ = true;
    waiting_ = false;
    return Result<void>::Success();
}

Result<void> ScriptDebugController::Resume(const JsonValue& request, JsonWriter&) noexcept {
    const StringView name = request.Find("command").GetString();
    action_ = name == "stepOver"   ? VmStopAction::StepOver
              : name == "stepInto" ? VmStopAction::StepInto
              : name == "stepOut"  ? VmStopAction::StepOut
                                   : VmStopAction::Continue;
    resuming_ = true;
    return Result<void>::Success();
}

Result<void> ScriptDebugController::Executions(const JsonValue&, JsonWriter& answer) noexcept {
    Array<sparks::VmDebugExecution> waiting(allocator_);
    if (auto listed = debugger_.Suspended(waiting); !listed) {
        return listed;
    }

    static_cast<void>(answer.Key("executions"));
    static_cast<void>(answer.BeginArray());
    Array<sparks::VmDebugFrame> frames(allocator_);
    for (const sparks::VmDebugExecution& execution : waiting) {
        if (auto read = debugger_.Frames(execution.stack, frames); !read) {
            return read;
        }

        StringBuilder<128> name(allocator_);
        if (!frames.IsEmpty()) {
            name.Append(FunctionName(*frames[0].module, frames[0].function));
        }

        if (execution.instance != 0) {
            name.Append(" on ");
            if (!host_->AppendReference({}, execution.instance, name)) {
                name.AppendFormat("#{}", execution.instance);
            }
        }

        static_cast<void>(answer.BeginObject());
        static_cast<void>(answer.Key("stack"));
        static_cast<void>(answer.UInt64(execution.stack));
        static_cast<void>(answer.Key("name"));
        static_cast<void>(answer.String(name.View()));
        static_cast<void>(answer.EndObject());
        if (name.HasFailed()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return answer.EndArray();
}

Result<void> ScriptDebugController::Frames(const JsonValue& request, JsonWriter& answer) noexcept {
    auto stack = Number(request, "stack");
    auto first = Number(request, "first");
    auto count = Number(request, "count");
    if (!stack || !first || !count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<sparks::VmDebugFrame> frames(allocator_);
    if (auto read = debugger_.Frames(stack.Value(), frames); !read) {
        return read.Error() == ErrorCode::NotFound ? Refuse("This execution has ended")
                                                   : Move(read);
    }

    static_cast<void>(answer.Key("total"));
    static_cast<void>(answer.UInt64(frames.Size()));
    static_cast<void>(answer.Key("frames"));
    static_cast<void>(answer.BeginArray());
    const uint32 most = count.Value() < MaxFramesAtOnce ? count.Value() : MaxFramesAtOnce;
    for (usize index = first.Value(); index < frames.Size() && index - first.Value() < most;
         ++index) {
        const sparks::VmDebugFrame& frame = frames[index];
        static_cast<void>(answer.BeginObject());
        WritePlace(answer, *frame.module, frame.function, frame.location);
        static_cast<void>(answer.Key("native"));
        static_cast<void>(answer.Bool(frame.nativeCaller));
        static_cast<void>(answer.EndObject());
    }

    return answer.EndArray();
}

void ScriptDebugController::WriteReference(JsonWriter& answer, Expandable&& item,
                                           uint32 children) noexcept {
    const VmValueView value = item.value;
    // 자리를 얻지 못하면 펼칠 수 없는 값으로 보인다(값의 글자는 그대로 있다).
    if (!expandables_.TryPushBack(Move(item))) {
        return;
    }

    if (value.bank == BytecodeBank::Buf) {
        session_->Execution().Retain(const_cast<sparks::VmBuffer*>(value.Buffer()));
    }

    if (children != 0) {
        static_cast<void>(answer.Key("children"));
        static_cast<void>(answer.UInt64(children));
    }

    static_cast<void>(answer.Key("ref"));
    static_cast<void>(answer.UInt64(expandables_.Size()));
}

void ScriptDebugController::WriteVariable(JsonWriter& answer, StringView name,
                                          const VmValueView& value,
                                          const Expandable* parent) noexcept {
    StringBuilder<256> text(allocator_);
    if (!sparks::VmAppendValue(value, *host_, text)) {
        text.Clear();
        text.Append("<out of memory>");
    }

    static_cast<void>(answer.BeginObject());
    static_cast<void>(answer.Key("name"));
    static_cast<void>(answer.String(name));
    static_cast<void>(answer.Key("type"));
    static_cast<void>(answer.String(value.type));
    static_cast<void>(answer.Key("value"));
    static_cast<void>(answer.String(Shorten(text.View(), MaxValueBytes)));
    const uint32 children = sparks::VmValueChildCount(value);
    if (children != 0 || sparks::VmIsEngineValue(value)) {
        Expandable item(allocator_);
        item.value = value;
        bool placed = true;
        if (value.bank == BytecodeBank::Ref) {
            item.object = value.slots[0];
        } else if (parent != nullptr && parent->object != 0) {
            item.object = parent->object;
            placed = JoinPath(parent->path.View(), name, item.path).IsOk();
        }

        if (placed) {
            WriteReference(answer, Move(item), children);
        }
    }

    static_cast<void>(answer.EndObject());
}

void ScriptDebugController::WriteField(JsonWriter& answer, const ScriptDebugField& field,
                                       usize parent) noexcept {
    static_cast<void>(answer.BeginObject());
    static_cast<void>(answer.Key("name"));
    static_cast<void>(answer.String(field.name.View()));
    static_cast<void>(answer.Key("type"));
    static_cast<void>(answer.String(field.type.View()));
    static_cast<void>(answer.Key("value"));
    static_cast<void>(answer.String(Shorten(field.value.View(), MaxValueBytes)));
    if (field.object != 0) {
        Expandable item(allocator_);
        item.value.bank = BytecodeBank::Ref;
        item.value.count = 1;
        item.value.slots[0] = field.object;
        item.object = field.object;
        WriteReference(answer, Move(item), 0);
    } else if (field.expandable) {
        const Expandable& owner = expandables_[parent];
        Expandable item(allocator_);
        item.value = owner.value;
        item.object = owner.object;
        if (JoinPath(owner.within.View(), field.name.View(), item.within) &&
            (item.object == 0 || JoinPath(owner.path.View(), field.name.View(), item.path))) {
            WriteReference(answer, Move(item), 0);
        }
    }

    static_cast<void>(answer.EndObject());
}

Result<void> ScriptDebugController::Locals(const JsonValue& request, JsonWriter& answer) noexcept {
    auto stack = Number(request, "stack");
    auto frame = Number(request, "frame");
    if (!stack || !frame) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<sparks::VmDebugFrame> frames(allocator_);
    Array<sparks::VmDebugLocal> locals(allocator_);
    auto read = debugger_.Frames(stack.Value(), frames);
    if (read) {
        read = debugger_.Locals(stack.Value(), frame.Value(), locals);
    }

    if (!read) {
        return read.Error() == ErrorCode::NotFound ? Refuse(FrameEnded) : Move(read);
    }

    static_cast<void>(answer.Key("variables"));
    static_cast<void>(answer.BeginArray());
    const BytecodeModule& code = frames[frame.Value()].module->Module();
    for (const sparks::VmDebugLocal& local : locals) {
        VmValueView value;
        if (sparks::VmViewLocal(code, local, value)) {
            WriteVariable(answer, local.name, value);
            continue;
        }

        static_cast<void>(answer.BeginObject());
        static_cast<void>(answer.Key("name"));
        static_cast<void>(answer.String(local.name));
        static_cast<void>(answer.Key("type"));
        static_cast<void>(answer.String(local.type));
        static_cast<void>(answer.Key("value"));
        static_cast<void>(answer.String("<not available here>"));
        static_cast<void>(answer.EndObject());
    }

    return answer.EndArray();
}

Result<usize> ScriptDebugController::FindExpandable(const JsonValue& request) noexcept {
    auto ref = Number(request, "ref");
    if (!ref) {
        return Result<usize>::Failure(ref.Error());
    }

    if (ref.Value() == 0 || ref.Value() > expandables_.Size()) {
        return Result<usize>::Failure(Refuse("This value belongs to an earlier stop").Error());
    }

    return Result<usize>::Success(ref.Value() - 1);
}

Result<void> ScriptDebugController::Children(const JsonValue& request,
                                             JsonWriter& answer) noexcept {
    auto first = Number(request, "first");
    auto count = Number(request, "count");
    if (!first || !count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindExpandable(request);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 자식을 쓰는 동안 expandables_가 늘어 자리가 옮겨지므로, 부모는 번호로 다시 찾는다.
    const usize parent = found.Value();
    const VmValueView value = expandables_[parent].value;
    const bool engine = sparks::VmIsEngineValue(value);
    const uint32 most = count.Value() < MaxChildrenAtOnce ? count.Value() : MaxChildrenAtOnce;
    uint32 skipped = first.Value();
    uint32 room = most;
    // 객체는 스크립트 클래스의 필드가 먼저고, 엔진 클래스의 필드가 뒤에 온다.
    Array<sparks::VmValueChild> children(allocator_);
    Result<void> read = Result<void>::Success();
    if (!engine) {
        read = sparks::VmValueChildren(value, *host_, skipped, room, children);
        skipped = 0;
    } else if (value.bank == BytecodeBank::Ref && expandables_[parent].within.IsEmpty()) {
        read = sparks::VmInstanceFields(*session_, value.slots[0], children);
    }

    if (!read) {
        return read;
    }

    static_cast<void>(answer.Key("variables"));
    static_cast<void>(answer.BeginArray());
    Expandable from(allocator_);
    from.object = expandables_[parent].object;
    if (auto copied = from.path.TryAssign(expandables_[parent].path.View()); !copied) {
        return copied;
    }

    for (const sparks::VmValueChild& child : children) {
        if (skipped != 0) {
            --skipped;
        } else if (room != 0) {
            --room;
            WriteVariable(answer, child.name.View(), child.value, &from);
        }
    }

    if (engine && room != 0) {
        Array<ScriptDebugField> fields(allocator_);
        if (auto listed =
                host_->Fields(value, expandables_[parent].within.View(), skipped, room, fields);
            !listed) {
            return listed;
        }

        for (const ScriptDebugField& field : fields) {
            WriteField(answer, field, parent);
        }
    }

    return answer.EndArray();
}

Result<void> ScriptDebugController::Evaluate(const JsonValue& request,
                                             JsonWriter& answer) noexcept {
    auto stack = Number(request, "stack");
    auto frame = Number(request, "frame");
    if (!stack || !frame) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto hash = Text(request, "hash");
    if (!hash) {
        return Result<void>::Failure(hash.Error());
    }

    auto code = Text(request, "code");
    if (!code) {
        return Result<void>::Failure(code.Error());
    }

    Array<sparks::VmDebugFrame> frames(allocator_);
    if (auto read = debugger_.Frames(stack.Value(), frames); !read) {
        return read.Error() == ErrorCode::NotFound ? Refuse(FrameEnded) : Move(read);
    }

    if (frame.Value() >= frames.Size()) {
        return Refuse(FrameEnded);
    }

    // `await`에 멈춰 있던 실행은 reload 앞의 코드를 돌고 있을 수 있다.
    if (hash.Value() != HashText(frames[frame.Value()].module->Module()).View()) {
        return Refuse("This frame runs other code than the source");
    }

    auto made = UniquePtr<ScriptDebugProbe>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    UniquePtr<ScriptDebugProbe> probe = Move(made.Value());
    if (auto read = probe->Read(code.Value(), refusal_); !read) {
        return read;
    }

    VmValueView value;
    if (auto evaluated = probe->Evaluate(debugger_, stack.Value(), frame.Value(), value, refusal_);
        !evaluated) {
        return evaluated;
    }

    if (auto reserved = probes_.TryReserve(probes_.Size() + 1); !reserved) {
        return reserved;
    }

    static_cast<void>(answer.Key("variable"));
    const usize known = expandables_.Size();
    WriteVariable(answer, "result", value);
    if (expandables_.Size() != known) {
        static_cast<void>(probes_.TryPushBack(Move(probe))); // 자리는 위에서 잡았다
    }

    return Result<void>::Success();
}

Result<void> ScriptDebugController::SetLocal(const JsonValue& request,
                                             JsonWriter& answer) noexcept {
    auto stack = Number(request, "stack");
    auto frame = Number(request, "frame");
    if (!stack || !frame) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto name = Text(request, "name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto text = Text(request, "value");
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    // 이름이 겹치면 안쪽 블록의 것이 뒤에 있다.
    Array<sparks::VmDebugFrame> frames(allocator_);
    Array<sparks::VmDebugLocal> locals(allocator_);
    VmValueView value;
    bool found = false;
    if (debugger_.Frames(stack.Value(), frames) &&
        debugger_.Locals(stack.Value(), frame.Value(), locals)) {
        for (const sparks::VmDebugLocal& local : locals) {
            if (local.name == name.Value()) {
                found = sparks::VmViewLocal(frames[frame.Value()].module->Module(), local, value);
            }
        }
    }

    if (!found) {
        return Refuse("This variable has no value here");
    }

    Result<void> changed = Result<void>::Success();
    if (value.type == "string") {
        StringBuilder<256> content(allocator_);
        if (!sparks::VmParseText(text.Value(), content)) {
            return Refuse("The text has a wrong escape or an open quote");
        }

        auto made = session_->Execution().NewString(content.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        value.slots[0] = static_cast<uint64>(reinterpret_cast<uptr>(made.Value()));
        changed =
            debugger_.SetLocalBuffer(stack.Value(), frame.Value(), name.Value(), made.Value());
    } else {
        const auto parsed = sparks::VmParseValue(text.Value(), *host_, value);
        if (!parsed) {
            return Refuse(parsed.Error() == ErrorCode::Unsupported
                              ? StringView("Only bool, number, enum and string variables can be "
                                           "changed")
                              : StringView("The text is not a value of the variable's type"));
        }

        changed = debugger_.SetLocal(stack.Value(), frame.Value(), name.Value(),
                                     Span<const uint64>(value.slots, value.count));
    }

    if (!changed) {
        return changed;
    }

    static_cast<void>(answer.Key("variable"));
    WriteVariable(answer, name.Value(), value);
    return Result<void>::Success();
}

Result<void> ScriptDebugController::SetField(const JsonValue& request, JsonWriter&) noexcept {
    auto found = FindExpandable(request);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    auto name = Text(request, "name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto text = Text(request, "value");
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    const Expandable& owner = expandables_[found.Value()];
    if (owner.object == 0) {
        return Refuse("Only the fields of an object can be changed; change the whole variable "
                      "instead");
    }

    String path(allocator_);
    if (auto joined = JoinPath(owner.path.View(), name.Value(), path); !joined) {
        return joined;
    }

    return host_->SetField(owner.object, path.View(), text.Value(), refusal_)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ScriptDebugController::World(const JsonValue&, JsonWriter& answer) noexcept {
    static_cast<void>(answer.Key("world"));
    static_cast<void>(answer.BeginObject());
    host_->DescribeWorld(answer);
    return answer.EndObject();
}

} // namespace rocks
