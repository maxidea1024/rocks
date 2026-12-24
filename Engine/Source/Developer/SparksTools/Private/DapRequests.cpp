#include <Core/Error.h>
#include <Core/Move.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

#include "DapServer.h"

namespace rocks::sparks::tools::detail {

namespace {

constexpr uint32 DapPageSize = 100;       // 게임이 한 번에 주는 원소·frame의 최대 수
constexpr uint32 MaxDapThreads = 200;     // 목록에 두는 정지 실행의 최대 수
constexpr uint32 MaxDapVariables = 1'000; // 구간을 정하지 않은 요청에 주는 최대 수
constexpr uint32 MaxDapSearch = 10'000;   // 이름을 찾을 때 훑는 최대 수
constexpr StringView NotStopped = "The game is running";
constexpr StringView UnknownFrame = "This frame belongs to an earlier stop";
constexpr StringView NamesOnly =
    "The source of this frame is not the running code, so only names, fields and elements can be "
    "evaluated";

bool IsNameByte(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '_';
}

} // namespace

// --- breakpoint ---

const DapServer::GameModule* DapServer::FindGameModule(StringView path) const noexcept {
    for (const GameModule& module : modules_) {
        if (module.path.View() == path) {
            return &module;
        }
    }

    return nullptr;
}

Result<void> DapServer::CompileBreakpoints(Source& source, const DapSourceFile& file,
                                           const GameModule& module,
                                           Array<Outcome>& outcomes) noexcept {
    const auto compiles = [&](usize index) noexcept {
        return source.breakpoints[index].HasExpression() && outcomes[index].problem.IsEmpty();
    };
    bool any = false;
    for (usize index = 0; index < outcomes.Size(); ++index) {
        source.breakpoints[index].places.Clear();
        any = any || compiles(index);
    }

    if (!any) {
        return Result<void>::Success();
    }

    const JsonValue answer = Ask("matchLines", [&](LspOut& out) noexcept {
        out.Key("path").Text(module.path.View()).Key("lines").Array();
        for (const Breakpoint& breakpoint : source.breakpoints) {
            out.Number(breakpoint.line);
        }

        out.EndArray();
    });
    StringView refusal;
    if (!answer.IsValid()) {
        refusal = problem_.View();
    } else if (DapText(answer, "hash") != module.hash.View()) {
        refusal = "The game is loading other code for this module";
    }

    const JsonValue lines = answer.IsValid() ? answer.Find("lines") : JsonValue();
    for (usize index = 0; index < outcomes.Size(); ++index) {
        if (!compiles(index)) {
            continue;
        }

        if (!refusal.IsEmpty()) {
            if (auto copied = outcomes[index].problem.TryAssign(refusal); !copied) {
                return copied;
            }

            continue;
        }

        Breakpoint& breakpoint = source.breakpoints[index];
        const JsonValue places =
            lines.IsValid() && index < lines.Size() ? lines.At(index) : JsonValue();
        for (usize at = 0; places.IsValid() && at < places.Size(); ++at) {
            Place place(allocator_);
            place.location.line = static_cast<uint32>(DapWhole(places.At(at), "line", 0));
            place.location.column = static_cast<uint32>(DapWhole(places.At(at), "column", 0));
            struct Part {
                StringView expression;
                ProbeKind kind;
                String* code;
            };
            const Part parts[] = {
                {breakpoint.condition.View(), ProbeKind::Condition, &place.condition},
                {breakpoint.message.View(), ProbeKind::Text, &place.message}};
            for (const Part& part : parts) {
                if (part.expression.IsEmpty() || !outcomes[index].problem.IsEmpty()) {
                    continue;
                }

                StringBuilder<256> why(allocator_);
                auto compiled = expressions_.Compile(file, place.location, part.expression,
                                                     part.kind, *part.code, why);
                if (!compiled) {
                    return Result<void>::Failure(compiled.Error());
                }

                if (!compiled.Value()) {
                    if (auto copied = outcomes[index].problem.TryAssign(why.View()); !copied) {
                        return copied;
                    }
                }
            }

            if (auto pushed = breakpoint.places.TryPushBack(Move(place)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void DapServer::WriteWanted(LspOut& out, const Breakpoint& breakpoint) noexcept {
    out.Object().Key("line").Number(breakpoint.line);
    if (!breakpoint.hit.test.IsEmpty()) {
        out.Key("hit").Object().Key("test").Text(breakpoint.hit.test);
        out.Key("count").Number(static_cast<int64>(breakpoint.hit.count)).End();
    }

    if (!breakpoint.HasExpression()) {
        out.End();
        return;
    }

    // 식의 글자는 같은 breakpoint인지 알아보는 데 쓴다(세던 횟수를 잇는다).
    out.Key("condition").Text(breakpoint.condition.View());
    out.Key("message").Text(breakpoint.message.View()).Key("places").Array();
    for (const Place& place : breakpoint.places) {
        out.Object().Key("line").Number(place.location.line);
        out.Key("column").Number(place.location.column);
        out.Key("condition").Text(place.condition.View());
        out.Key("message").Text(place.message.View()).End();
    }

    out.EndArray().End();
}

Result<bool> DapServer::TryMatch(Source& source) noexcept {
    StringView problem;
    const DapSourceFile* file = nullptr;
    const GameModule* module = nullptr;
    auto found = sources_.FindPath(source.path.View());
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    file = found.Value();
    if (file == nullptr) {
        problem = "This file is not in a Sparks package of the workspace";
    } else if (!bound_) {
        problem = "No game is running";
    } else if (module = FindGameModule(file->module.View()); module == nullptr) {
        problem = "The game has not loaded this module";
    } else {
        // 편집기의 줄은 지금 파일의 것이다.
        auto edited = sources_.IsEdited(files_, *file);
        if (!edited) {
            return edited;
        }

        if (edited.Value() || !DapIsSameSource(*file, module->hash.View())) {
            problem = "The source is newer than the running module";
        }
    }

    Array<Outcome> outcomes(allocator_);
    for (const Breakpoint& breakpoint : source.breakpoints) {
        Outcome outcome(allocator_);
        if (auto copied = outcome.problem.TryAssign(problem.IsEmpty() ? breakpoint.wrong.View()
                                                                      : problem);
            !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        if (auto pushed = outcomes.TryPushBack(Move(outcome)); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    if (module != nullptr) {
        if (problem.IsEmpty()) {
            if (auto compiled = CompileBreakpoints(source, *file, *module, outcomes); !compiled) {
                return Result<bool>::Failure(compiled.Error());
            }
        }

        // 원문이 다르면 틀린 줄에서 멈추지 않게 지운다.
        const JsonValue answer = Ask("setBreakpoints", [&](LspOut& out) noexcept {
            out.Key("path").Text(module->path.View()).Key("hash").Text(module->hash.View());
            out.Key("breakpoints").Array();
            for (usize index = 0; index < outcomes.Size(); ++index) {
                outcomes[index].sent = outcomes[index].problem.IsEmpty();
                if (outcomes[index].sent) {
                    WriteWanted(out, source.breakpoints[index]);
                }
            }

            out.EndArray();
        });
        const JsonValue lines = answer.IsValid() ? answer.Find("lines") : JsonValue();
        usize next = 0;
        for (Outcome& outcome : outcomes) {
            if (!outcome.sent) {
                continue;
            }

            const auto line = lines.IsValid() && next < lines.Size()
                                  ? lines.At(next).TryGetUInt64()
                                  : Result<uint64>::Failure(ErrorCode::NotFound);
            ++next;
            outcome.matched = line ? static_cast<uint32>(line.Value()) : 0;
            const StringView why = !answer.IsValid()      ? problem_.View()
                                   : outcome.matched == 0 ? StringView("No code runs on this line")
                                                          : StringView();
            if (auto copied = outcome.problem.TryAssign(why); !copied) {
                return Result<bool>::Failure(copied.Error());
            }
        }
    }

    bool changed = false;
    for (usize index = 0; index < outcomes.Size(); ++index) {
        Breakpoint& breakpoint = source.breakpoints[index];
        changed = changed || outcomes[index].matched != breakpoint.matched ||
                  outcomes[index].problem.View() != breakpoint.problem.View();
        breakpoint.matched = outcomes[index].matched;
        breakpoint.problem = Move(outcomes[index].problem);
    }

    return Result<bool>::Success(changed);
}

bool DapServer::Match(Source& source) noexcept {
    auto matched = TryMatch(source);
    if (matched) {
        return matched.Value();
    }

    // 게임에 무엇이 걸렸는지 모른다: 확인되지 않은 것으로 보인다.
    Console("Out of memory: the breakpoints could not be set");
    for (Breakpoint& breakpoint : source.breakpoints) {
        breakpoint.matched = 0;
        breakpoint.problem.Clear();
    }

    return true;
}

void DapServer::MatchAll() noexcept {
    for (Source& source : watched_) {
        if (!Match(source)) {
            continue;
        }

        for (const Breakpoint& breakpoint : source.breakpoints) {
            SendEvent("breakpoint", [&](LspOut& out) noexcept {
                out.Key("reason").Text("changed").Key("breakpoint");
                WriteBreakpoint(out, source, breakpoint);
            });
        }
    }
}

void DapServer::WriteBreakpoint(LspOut& out, const Source& source,
                                const Breakpoint& breakpoint) noexcept {
    const bool verified = breakpoint.matched != 0;
    out.Object().Key("id").Number(breakpoint.id).Key("verified").Flag(verified);
    out.Key("line").Number(ClientLine(verified ? breakpoint.matched : breakpoint.line));
    if (!verified) {
        out.Key("message").Text(breakpoint.problem.View());
    }

    out.Key("source").Object().Key("path").Text(source.path.View()).End().End();
}

void DapServer::SetBreakpoints(JsonValue request, JsonValue arguments) noexcept {
    const JsonValue place = arguments.IsValid() ? arguments.Find("source") : JsonValue();
    const StringView path = DapText(place, "path");
    if (path.IsEmpty()) {
        Fail(request, "The breakpoints need a source file");
        return;
    }

    Source* source = nullptr;
    for (Source& known : watched_) {
        source = known.path.View() == path ? &known : source;
    }

    if (source == nullptr) {
        Source added(allocator_);
        if (!added.path.TryAssign(path) || !watched_.TryPushBack(Move(added))) {
            Fail(request, "out of memory");
            return;
        }

        source = &watched_[watched_.Size() - 1];
    }

    source->breakpoints.Clear();
    const JsonValue wanted = arguments.Find("breakpoints");
    for (usize index = 0; wanted.IsValid() && wanted.IsArray() && index < wanted.Size(); ++index) {
        const JsonValue from = wanted.At(index);
        const uint64 line = DapWhole(from, "line", 0) + (linesFromOne_ ? 0 : 1);
        Breakpoint breakpoint(allocator_);
        breakpoint.id = ++breakpoints_;
        breakpoint.line =
            line == 0 || line > NumericLimits<uint32>::Max() ? 1 : static_cast<uint32>(line);
        StringBuilder<128> wrong(allocator_);
        StringBuilder<256> message(allocator_);
        if (const StringView text = DapText(from, "logMessage"); !text.IsEmpty()) {
            if (!DapReadLogMessage(text, message, wrong)) {
                message.Clear();
            }
        }

        if (const StringView hit = DapText(from, "hitCondition").TrimAscii();
            !hit.IsEmpty() && !DapReadHitCondition(hit, breakpoint.hit) && wrong.View().IsEmpty()) {
            wrong.Append("A hit condition is a positive number, optionally after ==, >, >=, <, <= "
                         "or %");
        }

        if (message.HasFailed() || !breakpoint.message.TryAssign(message.View()) ||
            !breakpoint.condition.TryAssign(DapText(from, "condition").TrimAscii()) ||
            !breakpoint.wrong.TryAssign(wrong.View()) ||
            !source->breakpoints.TryPushBack(Move(breakpoint))) {
            Fail(request, "out of memory");
            return;
        }
    }

    static_cast<void>(Match(*source));
    Respond(request, [&](LspOut& out) noexcept {
        out.Key("breakpoints").Array();
        for (const Breakpoint& breakpoint : source->breakpoints) {
            WriteBreakpoint(out, *source, breakpoint);
        }

        out.EndArray();
    });
}

void DapServer::SetExceptionBreakpoints(JsonValue request, JsonValue arguments) noexcept {
    const JsonValue filters = arguments.IsValid() ? arguments.Find("filters") : JsonValue();
    stopOnFault_ = false;
    for (usize index = 0; filters.IsValid() && filters.IsArray() && index < filters.Size();
         ++index) {
        const JsonValue filter = filters.At(index);
        stopOnFault_ = stopOnFault_ || (filter.IsString() && filter.GetString() == "fault");
    }

    if (bound_) {
        static_cast<void>(Ask("setStopOnFault", [this](LspOut& out) noexcept {
            out.Key("enabled").Flag(stopOnFault_);
        }));
    }

    Respond(request);
}

// --- 멈춘 자리 ---

void DapServer::Threads(JsonValue request, JsonValue) noexcept {
    const JsonValue answer = stopped_ ? Ask("executions") : JsonValue();
    const JsonValue list = answer.IsValid() ? answer.Find("executions") : JsonValue();
    Respond(request, [&](LspOut& out) noexcept {
        out.Key("threads").Array().Object().Key("id").Number(1).Key("name").Text("Game").End();
        for (usize index = 0; list.IsValid() && index < list.Size() && index < MaxDapThreads;
             ++index) {
            StringBuilder<128> name(allocator_);
            name.AppendFormat("await: {}", DapText(list.At(index), "name"));
            out.Object();
            out.Key("id").Number(static_cast<int64>(DapWhole(list.At(index), "stack", 0) + 1));
            out.Key("name").Text(name.View()).End();
        }

        out.EndArray();
    });
}

void DapServer::WriteSource(LspOut& out, StringView module) noexcept {
    const GameModule* const running = FindGameModule(module);
    const StringView hash = running != nullptr ? running->hash.View() : StringView();
    const DapSourceFile* const file = sources_.FindModule(module, hash);
    if (file == nullptr) {
        return;
    }

    const StringView path = file->path.View();
    usize name = path.ByteCount();
    while (name != 0 && path.Data()[name - 1] != '/' && path.Data()[name - 1] != '\\') {
        --name;
    }

    out.Key("source").Object();
    out.Key("name").Text(StringView(path.Data() + name, path.ByteCount() - name));
    out.Key("path").Text(path);
    if (!DapIsSameSource(*file, hash)) {
        out.Key("origin").Text("newer than the running module");
        out.Key("presentationHint").Text("deemphasize");
    }

    out.End();
}

void DapServer::StackTrace(JsonValue request, JsonValue arguments) noexcept {
    const uint64 thread = DapWhole(arguments, "threadId", 0);
    const uint64 first = DapWhole(arguments, "startFrame", 0);
    uint64 levels = DapWhole(arguments, "levels", 0);
    levels = levels == 0 ? NumericLimits<uint32>::Max() : levels;
    if (!stopped_ || thread == 0 || thread > NumericLimits<uint32>::Max()) {
        Fail(request, stopped_ ? StringView("Unknown thread") : NotStopped);
        return;
    }

    StringBuilder<> body(allocator_);
    JsonWriter writer(body, LspOut::Compact());
    LspOut frames(writer);
    frames.Array();
    uint64 total = 0;
    // native 경계 표시도 한 줄이므로 처음부터 센다(실행의 깊이는 VM이 막아 둔다).
    uint64 row = 0;
    const auto wanted = [&row, first, levels]() noexcept {
        const bool take = row >= first && row - first < levels;
        ++row;
        return take;
    };
    for (uint64 start = 0; start == 0 || start < total; start += DapPageSize) {
        const JsonValue answer = Ask("frames", [&](LspOut& out) noexcept {
            out.Key("stack").Number(static_cast<int64>(thread - 1));
            out.Key("first").Number(static_cast<int64>(start)).Key("count").Number(DapPageSize);
        });
        if (!answer.IsValid()) {
            Fail(request, problem_.View());
            return;
        }

        total = DapWhole(answer, "total", 0);
        const JsonValue list = answer.Find("frames");
        if (!list.IsValid() || list.Size() == 0) {
            break;
        }

        for (usize index = 0; index < list.Size(); ++index) {
            const JsonValue frame = list.At(index);
            Frame known(allocator_);
            known.stack = static_cast<uint32>(thread - 1);
            known.frame = static_cast<uint32>(start + index);
            known.location.line = static_cast<uint32>(DapWhole(frame, "line", 1));
            known.location.column = static_cast<uint32>(DapWhole(frame, "column", 1));
            if (wanted() && known.module.TryAssign(DapText(frame, "path")) &&
                frames_.TryPushBack(Move(known))) {
                frames.Object().Key("id").Number(static_cast<int64>(frames_.Size()));
                frames.Key("name").Text(DapText(frame, "function"));
                frames.Key("line").Number(ClientLine(DapWhole(frame, "line", 1)));
                frames.Key("column").Number(static_cast<int64>(DapWhole(frame, "column", 1)));
                WriteSource(frames, DapText(frame, "path"));
                frames.End();
            }

            if (DapFlag(frame, "native", false) && wanted()) {
                frames.Object().Key("id").Number(0).Key("name").Text("[native code]");
                frames.Key("line").Number(0).Key("column").Number(0);
                frames.Key("presentationHint").Text("label").End();
            }
        }
    }

    frames.EndArray();
    JsonDocument document(allocator_);
    if (!writer.Finish() || body.HasFailed() || !document.Parse(body.View()).Succeeded()) {
        Fail(request, "out of memory");
        return;
    }

    Respond(request, [&](LspOut& out) noexcept {
        out.Key("stackFrames").Value(document.Root());
        out.Key("totalFrames").Number(static_cast<int64>(row));
    });
}

const DapServer::Frame* DapServer::FindFrame(JsonValue arguments) const noexcept {
    const uint64 id = DapWhole(arguments, "frameId", 0);
    return stopped_ && id != 0 && id <= frames_.Size() ? &frames_[static_cast<usize>(id - 1)]
                                                       : nullptr;
}

uint32 DapServer::AddHandle(Handle&& handle) noexcept {
    return handles_.TryPushBack(Move(handle)) ? static_cast<uint32>(handles_.Size()) : 0;
}

uint32 DapServer::AddValue(const Variable& variable, StringView expression) noexcept {
    if (variable.ref == 0) {
        return 0;
    }

    Handle handle(allocator_);
    handle.kind = Handle::Kind::Value;
    handle.ref = variable.ref;
    handle.children = variable.children;
    return handle.expression.TryAssign(expression) ? AddHandle(Move(handle)) : 0;
}

const DapServer::Handle* DapServer::FindHandle(JsonValue arguments) const noexcept {
    const uint64 id = DapWhole(arguments, "variablesReference", 0);
    return stopped_ && id != 0 && id <= handles_.Size() ? &handles_[static_cast<usize>(id - 1)]
                                                        : nullptr;
}

void DapServer::Scopes(JsonValue request, JsonValue arguments) noexcept {
    const Frame* const frame = FindFrame(arguments);
    if (frame == nullptr) {
        Fail(request, UnknownFrame);
        return;
    }

    Handle locals(allocator_);
    locals.stack = frame->stack;
    locals.frame = frame->frame;
    Handle world(allocator_);
    world.kind = Handle::Kind::World;
    const uint32 localsId = AddHandle(Move(locals));
    const uint32 worldId = AddHandle(Move(world));
    Respond(request, [&](LspOut& out) noexcept {
        out.Key("scopes").Array();
        out.Object().Key("name").Text("Locals").Key("presentationHint").Text("locals");
        out.Key("variablesReference").Number(localsId).Key("expensive").Flag(false).End();
        out.Object().Key("name").Text("World");
        out.Key("variablesReference").Number(worldId).Key("expensive").Flag(false).End();
        out.EndArray();
    });
}

bool DapServer::Copy(JsonValue from, Variable& to) noexcept {
    to.ref = DapWhole(from, "ref", 0);
    to.children = DapWhole(from, "children", 0);
    if (to.name.TryAssign(DapText(from, "name")) && to.type.TryAssign(DapText(from, "type")) &&
        to.value.TryAssign(DapText(from, "value"))) {
        return true;
    }

    problem_.Clear();
    problem_.Append("out of memory");
    return false;
}

void DapServer::AppendExpression(StringBuilderBase& text, StringView parent,
                                 StringView name) noexcept {
    text.Append(parent);
    if (!parent.IsEmpty() && !name.StartsWith("[", StringComparison::CaseSensitive)) {
        text.Append(".");
    }

    text.Append(name);
}

void DapServer::WriteVariable(LspOut& out, const Variable& variable, StringView parent) noexcept {
    const StringView name = variable.name.View();
    StringBuilder<128> expression(allocator_);
    AppendExpression(expression, parent, name);
    out.Object().Key("name").Text(name).Key("value").Text(variable.value.View());
    out.Key("type").Text(variable.type.View()).Key("evaluateName").Text(expression.View());
    out.Key("variablesReference").Number(AddValue(variable, expression.View()));
    // 원소가 많으면 편집기가 구간으로 나누어 묻는다.
    if (variable.children > DapPageSize) {
        out.Key("indexedVariables").Number(static_cast<int64>(variable.children));
    }

    out.End();
}

void DapServer::Variables(JsonValue request, JsonValue arguments) noexcept {
    const Handle* const found = FindHandle(arguments);
    if (found == nullptr) {
        Fail(request, "This value belongs to an earlier stop");
        return;
    }

    // 원소를 쓰는 동안 handles_가 늘어 자리가 옮겨진다.
    const Handle::Kind kind = found->kind;
    const uint32 stack = found->stack;
    const uint32 frame = found->frame;
    const uint64 ref = found->ref;
    String parent(allocator_);
    if (!parent.TryAssign(found->expression.View())) {
        Fail(request, "out of memory");
        return;
    }

    const uint64 first = DapWhole(arguments, "start", 0);
    uint64 count = DapWhole(arguments, "count", 0);
    count = count == 0 ? MaxDapVariables : count;
    StringBuilder<> body(allocator_);
    JsonWriter writer(body, LspOut::Compact());
    LspOut out(writer);
    out.Array();
    if (kind == Handle::Kind::World) {
        const JsonValue answer = Ask("world");
        const JsonValue world = answer.IsValid() ? answer.Find("world") : JsonValue();
        for (const StringView name :
             {StringView("name"), StringView("kind"), StringView("frame")}) {
            const JsonValue value = world.IsValid() ? world.Find(name) : JsonValue();
            if (!value.IsValid()) {
                continue;
            }

            StringBuilder<64> text(allocator_);
            if (value.IsString()) {
                text.Append(value.GetString());
            } else {
                text.AppendFormat("{}", DapWhole(world, name, 0));
            }

            out.Object().Key("name").Text(name).Key("value").Text(text.View());
            out.Key("variablesReference").Number(0).End();
        }
    } else {
        uint64 written = 0;
        for (;;) {
            const bool locals = kind == Handle::Kind::Locals;
            const uint64 page = count - written < DapPageSize ? count - written : DapPageSize;
            const JsonValue answer =
                locals ? Ask("locals",
                             [&](LspOut& ask) noexcept {
                                 ask.Key("stack").Number(stack).Key("frame").Number(frame);
                             })
                       : Ask("children", [&](LspOut& ask) noexcept {
                             ask.Key("ref").Number(static_cast<int64>(ref));
                             ask.Key("first").Number(static_cast<int64>(first + written));
                             ask.Key("count").Number(static_cast<int64>(page));
                         });
            if (!answer.IsValid()) {
                Fail(request, problem_.View());
                return;
            }

            const JsonValue list = answer.Find("variables");
            const usize size = list.IsValid() ? list.Size() : 0;
            for (usize index = 0; index < size; ++index) {
                Variable variable(allocator_);
                if (!Copy(list.At(index), variable)) {
                    Fail(request, problem_.View());
                    return;
                }

                WriteVariable(out, variable, parent.View());
            }

            written += size;
            if (locals || size < page || written >= count) {
                break;
            }
        }
    }

    out.EndArray();
    JsonDocument document(allocator_);
    if (!writer.Finish() || body.HasFailed() || !document.Parse(body.View()).Succeeded()) {
        Fail(request, "out of memory");
        return;
    }

    Respond(request, [&](LspOut& to) noexcept { to.Key("variables").Value(document.Root()); });
}

bool DapServer::FindLocal(StringView name, const Frame& frame, Variable& found) noexcept {
    const JsonValue answer = Ask("locals", [&](LspOut& out) noexcept {
        out.Key("stack").Number(frame.stack).Key("frame").Number(frame.frame);
    });
    if (!answer.IsValid()) {
        return false;
    }

    // 이름이 겹치면 안쪽 블록의 것이 뒤에 있다.
    const JsonValue list = answer.Find("variables");
    for (usize index = list.IsValid() ? list.Size() : 0; index != 0; --index) {
        if (DapText(list.At(index - 1), "name") == name) {
            return Copy(list.At(index - 1), found);
        }
    }

    problem_.Clear();
    problem_.AppendFormat("There is no variable '{}' here", name);
    return false;
}

bool DapServer::FindChild(uint64 ref, StringView name, Variable& found) noexcept {
    for (uint32 first = 0; ref != 0 && first < MaxDapSearch; first += DapPageSize) {
        const JsonValue answer = Ask("children", [&](LspOut& out) noexcept {
            out.Key("ref").Number(static_cast<int64>(ref));
            out.Key("first").Number(first).Key("count").Number(DapPageSize);
        });
        if (!answer.IsValid()) {
            return false;
        }

        const JsonValue list = answer.Find("variables");
        const usize size = list.IsValid() ? list.Size() : 0;
        for (usize index = 0; index < size; ++index) {
            if (DapText(list.At(index), "name") == name) {
                return Copy(list.At(index), found);
            }
        }

        if (size < DapPageSize) {
            break;
        }
    }

    problem_.Clear();
    problem_.AppendFormat("There is no '{}' in this value", name);
    return false;
}

bool DapServer::Resolve(StringView expression, const Frame& frame, Variable& found) noexcept {
    const auto refuse = [this]() noexcept {
        problem_.Clear();
        problem_.Append(NamesOnly);
        return false;
    };
    const usize size = expression.ByteCount();
    const char* const text = expression.Data();
    usize at = 0;
    while (at < size) {
        usize end = at;
        if (text[at] == '[' && at != 0) {
            // 원소다. 문자열 key 안의 `]`는 닫는 것이 아니다.
            bool quoted = false;
            for (++end; end < size && (quoted || text[end] != ']'); ++end) {
                if (quoted && text[end] == '\\') {
                    ++end;
                } else if (text[end] == '"') {
                    quoted = !quoted;
                }
            }

            if (end >= size) {
                return refuse();
            }

            ++end;
        } else {
            if (at != 0) {
                if (text[at] != '.') {
                    return refuse();
                }

                ++at;
                end = at;
            }

            while (end < size && IsNameByte(text[end])) {
                ++end;
            }

            if (end == at || (text[at] >= '0' && text[at] <= '9')) {
                return refuse();
            }
        }

        const StringView name(text + at, end - at);
        const bool first = found.name.IsEmpty();
        if (first) {
            if (!FindLocal(name, frame, found)) {
                // `Speed`는 `this.Speed`이기도 하다.
                Variable self(allocator_);
                if (!FindLocal("this", frame, self) || !FindChild(self.ref, name, found)) {
                    problem_.Clear();
                    problem_.AppendFormat("There is no variable '{}' here", name);
                    return false;
                }
            }
        } else if (!FindChild(found.ref, name, found)) {
            return false;
        }

        at = end;
    }

    return !found.name.IsEmpty() || refuse();
}

bool DapServer::Compute(StringView expression, const Frame& frame, Variable& found) noexcept {
    const GameModule* const module = FindGameModule(frame.module.View());
    const StringView hash = module != nullptr ? module->hash.View() : StringView();
    const DapSourceFile* const file = sources_.FindModule(frame.module.View(), hash);
    problem_.Clear();
    if (file == nullptr || !DapIsSameSource(*file, hash)) {
        problem_.Append(NamesOnly);
        return false;
    }

    String code(allocator_);
    auto compiled = expressions_.Compile(*file, frame.location, expression, ProbeKind::Value, code,
                                         problem_);
    if (!compiled) {
        problem_.Clear();
        problem_.Append(ErrorCodeName(compiled.Error()));
    }

    if (!compiled || !compiled.Value()) {
        return false;
    }

    const JsonValue answer = Ask("evaluate", [&](LspOut& out) noexcept {
        out.Key("stack").Number(frame.stack).Key("frame").Number(frame.frame);
        out.Key("hash").Text(hash).Key("code").Text(code.View());
    });
    return answer.IsValid() && Copy(answer.Find("variable"), found);
}

void DapServer::Evaluate(JsonValue request, JsonValue arguments) noexcept {
    const StringView expression = DapText(arguments, "expression").TrimAscii();
    const Frame* const frame = FindFrame(arguments);
    if (frame == nullptr) {
        Fail(request, stopped_ ? UnknownFrame : NotStopped);
        return;
    }

    if (expression.IsEmpty()) {
        Fail(request, "Write an expression to evaluate");
        return;
    }

    // 이름과 필드는 변수 창과 같은 값을 읽는다(바꿀 수 있고, 원문이 없어도 된다). 나머지는 계산한다.
    Variable found(allocator_);
    StringBuilder<128> parent(allocator_);
    if (Resolve(expression, *frame, found)) {
        parent.Append(expression);
    } else {
        found = Variable(allocator_);
        // 자식의 식은 `(a ?? b).Name`이다.
        parent.Append("(").Append(expression).Append(")");
        if (!Compute(expression, *frame, found)) {
            Fail(request, problem_.View());
            return;
        }
    }

    const uint32 handle = AddValue(found, parent.View());
    Respond(request, [&](LspOut& out) noexcept {
        out.Key("result").Text(found.value.View()).Key("type").Text(found.type.View());
        out.Key("variablesReference").Number(handle);
        if (found.children > DapPageSize) {
            out.Key("indexedVariables").Number(static_cast<int64>(found.children));
        }
    });
}

void DapServer::SetVariable(JsonValue request, JsonValue arguments) noexcept {
    const Handle* const owner = FindHandle(arguments);
    const StringView name = DapText(arguments, "name");
    const StringView value = DapText(arguments, "value");
    if (owner == nullptr || name.IsEmpty()) {
        Fail(request, "This value belongs to an earlier stop");
        return;
    }

    if (owner->kind == Handle::Kind::World) {
        Fail(request, "The World's values cannot be changed here");
        return;
    }

    Variable changed(allocator_);
    StringBuilder<128> expression(allocator_);
    AppendExpression(expression, owner->expression.View(), name);
    bool done = false;
    if (owner->kind == Handle::Kind::Locals) {
        const JsonValue answer = Ask("setLocal", [&](LspOut& out) noexcept {
            out.Key("stack").Number(owner->stack).Key("frame").Number(owner->frame);
            out.Key("name").Text(name).Key("value").Text(value);
        });
        done = answer.IsValid() && Copy(answer.Find("variable"), changed);
    } else {
        const uint64 ref = owner->ref;
        done = Ask("setField",
                   [&](LspOut& out) noexcept {
                       out.Key("ref").Number(static_cast<int64>(ref));
                       out.Key("name").Text(name).Key("value").Text(value);
                   })
                   .IsValid() &&
               // setter가 값을 다듬었을 수 있으므로 다시 읽는다.
               FindChild(ref, name, changed);
    }

    if (!done) {
        Fail(request, problem_.View().IsEmpty() ? StringView("out of memory") : problem_.View());
        return;
    }

    const uint32 handle = AddValue(changed, expression.View());
    Respond(request, [&](LspOut& out) noexcept {
        out.Key("value").Text(changed.value.View()).Key("type").Text(changed.type.View());
        out.Key("variablesReference").Number(handle);
    });
    // setter와 알림 함수가 다른 값도 바꿨을 수 있다. 편집기가 변수를 다시 묻는다.
    if (refreshes_) {
        SendEvent("invalidated", [](LspOut& out) noexcept {
            out.Key("areas").Array().Text("variables").EndArray();
        });
    }
}

void DapServer::ExceptionInfo(JsonValue request, JsonValue) noexcept {
    if (!stopped_ || fault_.IsEmpty()) {
        Fail(request, "The game did not stop on a fault");
        return;
    }

    Respond(request, [this](LspOut& out) noexcept {
        out.Key("exceptionId").Text(fault_.View()).Key("breakMode").Text("always");
    });
}

void DapServer::Resume(JsonValue request, JsonValue arguments) noexcept {
    const StringView name = DapText(request, "command");
    const bool continues = name == "continue";
    if (!stopped_) {
        Fail(request, NotStopped);
        return;
    }

    if (!continues && DapWhole(arguments, "threadId", 1) != 1) {
        Fail(request, "Only the stopped execution can be stepped; continue the others");
        return;
    }

    if (!Ask(continues          ? StringView("continue")
             : name == "next"   ? StringView("stepOver")
             : name == "stepIn" ? StringView("stepInto")
                                : StringView("stepOut"))
             .IsValid()) {
        Fail(request, problem_.View());
        return;
    }

    ForgetStop();
    Respond(request, [continues](LspOut& out) noexcept {
        if (continues) {
            out.Key("allThreadsContinued").Flag(true);
        }
    });
}

} // namespace rocks::sparks::tools::detail
