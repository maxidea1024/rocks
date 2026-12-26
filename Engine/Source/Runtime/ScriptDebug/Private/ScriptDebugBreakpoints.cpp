#include <ScriptDebug/ScriptDebugBreakpoints.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <SparksVm/VmBuffer.h>

namespace rocks {

namespace {

StringView TextField(const JsonValue& value, StringView name) noexcept {
    const JsonValue field = value.Find(name);
    return field.IsValid() && field.IsString() ? field.GetString() : StringView();
}

// 1 이상의 정수 칸이다. 없거나 범위 밖이면 0이다.
uint64 PositiveField(const JsonValue& value, StringView name, uint64 most) noexcept {
    const JsonValue field = value.Find(name);
    const auto number =
        field.IsValid() ? field.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
    return number && number.Value() <= most ? number.Value() : 0;
}

Result<void> Wrong(StringView text, StringBuilderBase& reason) noexcept {
    reason.Append(text);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

bool ScriptDebugBreakpoints::File::CompiledFor(
    const sparks::BytecodeModule& module) const noexcept {
    bool same = hashed;
    for (usize at = 0; same && at < sparks::BytecodeHashBytes; ++at) {
        same = hash[at] == module.contentHash[at];
    }

    return same;
}

ScriptDebugBreakpoints::File* ScriptDebugBreakpoints::FindFile(StringView path) noexcept {
    for (File& file : files_) {
        if (file.path.View() == path) {
            return &file;
        }
    }

    return nullptr;
}

Result<void> ScriptDebugBreakpoints::ReadPlace(const JsonValue& from, const Entry& entry,
                                               Place& out, StringBuilderBase& reason) noexcept {
    if (!from.IsObject()) {
        return Wrong("Every place must be an object", reason);
    }

    constexpr uint64 Most = NumericLimits<uint32>::Max();
    out.line = static_cast<uint32>(PositiveField(from, "line", Most));
    out.column = static_cast<uint32>(PositiveField(from, "column", Most));
    if (out.line == 0 || out.column == 0) {
        return Wrong("Every place needs a line and a column", reason);
    }

    struct Part {
        StringView source;
        StringView name;
        UniquePtr<ScriptDebugProbe>* probe;
    };
    const Part parts[] = {{entry.condition.View(), "condition", &out.condition},
                          {entry.message.View(), "message", &out.message}};
    for (const Part& part : parts) {
        if (part.source.IsEmpty()) {
            continue;
        }

        auto made = UniquePtr<ScriptDebugProbe>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *part.probe = Move(made.Value());
        if (auto read = (*part.probe)->Read(TextField(from, part.name), reason); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptDebugBreakpoints::ReadEntry(const JsonValue& from, Entry& out,
                                               StringBuilderBase& reason) noexcept {
    if (!from.IsObject()) {
        return Wrong("Every breakpoint must be an object", reason);
    }

    out.line = static_cast<uint32>(PositiveField(from, "line", NumericLimits<uint32>::Max()));
    if (out.line == 0) {
        return Wrong("Every line must be a positive integer", reason);
    }

    if (auto copied = out.condition.TryAssign(TextField(from, "condition")); !copied) {
        return copied;
    }

    if (auto copied = out.message.TryAssign(TextField(from, "message")); !copied) {
        return copied;
    }

    if (const JsonValue hit = from.Find("hit"); hit.IsValid()) {
        struct Named {
            StringView name;
            HitTest test;
        };
        static constexpr Named Tests[] = {
            {"==", HitTest::Equal}, {">", HitTest::Greater},      {">=", HitTest::GreaterOrEqual},
            {"<", HitTest::Less},   {"<=", HitTest::LessOrEqual}, {"%", HitTest::Multiple}};
        const StringView test = hit.IsObject() ? TextField(hit, "test") : StringView();
        for (const Named& named : Tests) {
            out.hit = named.name == test ? named.test : out.hit;
        }

        out.count = hit.IsObject() ? PositiveField(hit, "count", NumericLimits<uint64>::Max()) : 0;
        if (out.hit == HitTest::Always || out.count == 0) {
            return Wrong("The hit condition of a breakpoint is wrong", reason);
        }
    }

    const JsonValue places = from.Find("places");
    if (!out.HasCode()) {
        return Result<void>::Success();
    }

    if (!places.IsValid() || !places.IsArray()) {
        return Wrong("A breakpoint with an expression needs its places", reason);
    }

    for (usize index = 0; index < places.Size(); ++index) {
        Place place;
        if (auto read = ReadPlace(places.At(index), out, place, reason); !read) {
            return read;
        }

        if (auto pushed = out.places.TryPushBack(Move(place)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptDebugBreakpoints::Set(sparks::VmDebugger& debugger,
                                         const sparks::BytecodeModule* module, StringView path,
                                         const JsonValue& list, Array<uint32>& matched,
                                         StringBuilderBase& reason) noexcept {
    // 다 읽은 뒤에 바꾼다.
    File file(allocator_);
    if (auto copied = file.path.TryAssign(path); !copied) {
        return copied;
    }

    file.hashed = module != nullptr;
    for (usize at = 0; module != nullptr && at < sparks::BytecodeHashBytes; ++at) {
        file.hash[at] = module->contentHash[at];
    }

    Array<uint32> lines(allocator_);
    const File* const before = FindFile(path);
    for (usize index = 0; index < list.Size(); ++index) {
        Entry entry(allocator_);
        if (auto read = ReadEntry(list.At(index), entry, reason); !read) {
            return read;
        }

        entry.revision = debugger.Revision();
        for (usize at = 0; before != nullptr && at < before->entries.Size(); ++at) {
            const Entry& old = before->entries[at];
            if (old.line == entry.line && old.hit == entry.hit && old.count == entry.count &&
                old.condition.View() == entry.condition.View() &&
                old.message.View() == entry.message.View()) {
                entry.hits = old.hits;
            }
        }

        if (auto pushed = lines.TryPushBack(entry.line); !pushed) {
            return pushed;
        }

        if (auto pushed = file.entries.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    if (auto resized = matched.TryResize(lines.Size()); !resized) {
        return resized;
    }

    if (auto reserved = files_.TryReserve(files_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto set = debugger.SetBreakpoints(path, lines.View(),
                                           Span<uint32>(matched.Data(), matched.Size()));
        !set) {
        return set;
    }

    if (File* const known = FindFile(path); known != nullptr) {
        *known = Move(file);
    } else {
        static_cast<void>(files_.TryPushBack(Move(file))); // 자리는 위에서 잡았다
    }

    return Result<void>::Success();
}

void ScriptDebugBreakpoints::Clear(sparks::VmDebugger& debugger) noexcept {
    files_.Clear();
    debugger.ClearBreakpoints();
}

bool ScriptDebugBreakpoints::Reaches(const Entry& entry) noexcept {
    switch (entry.hit) {
    case HitTest::Always:
        return true;
    case HitTest::Equal:
        return entry.hits == entry.count;
    case HitTest::Greater:
        return entry.hits > entry.count;
    case HitTest::GreaterOrEqual:
        return entry.hits >= entry.count;
    case HitTest::Less:
        return entry.hits < entry.count;
    case HitTest::LessOrEqual:
        return entry.hits <= entry.count;
    case HitTest::Multiple:
        return entry.hits % entry.count == 0;
    }

    return true;
}

Result<void> ScriptDebugBreakpoints::Problem(StringView what, const Result<void>& failed,
                                             const StringBuilderBase& why,
                                             ScriptDebugVerdict& out) noexcept {
    StringBuilder<256> text(allocator_);
    text.AppendFormat("The {} of this breakpoint could not be evaluated: {}", what,
                      why.View().IsEmpty() ? StringView(ErrorCodeName(failed.Error()))
                                           : why.View());
    out.stops = true;
    String line(allocator_);
    if (auto copied = line.TryAssign(text.View()); !copied) {
        return copied;
    }

    return out.problems.TryPushBack(Move(line));
}

Result<const ScriptDebugBreakpoints::Place*>
ScriptDebugBreakpoints::FindPlace(sparks::VmDebugger& debugger, const sparks::VmStop& stop,
                                  const sparks::BytecodeModule* live, const File& file,
                                  const Entry& entry, ScriptDebugVerdict& out) noexcept {
    using Found = Result<const Place*>;
    const auto refuse = [&](StringView text) noexcept {
        StringBuilder<128> why(allocator_);
        why.Append(text);
        const auto told = Problem("expression", Result<void>::Success(), why, out);
        return told ? Found::Success(nullptr) : Found::Failure(told.Error());
    };
    if (!file.CompiledFor(stop.module->Module())) {
        // 실행이 reload 앞의 코드를 돌고 식은 새 코드의 것이다. 조건을 모르는 채 지나치지 않는다.
        if (live != nullptr && file.CompiledFor(*live)) {
            return refuse("this execution still runs the code from before the last reload");
        }

        // 코드가 바뀌었다. adapter가 다시 컴파일해 보낼 때까지 쉰다(DB-D15).
        return Found::Success(nullptr);
    }

    const Place* place = nullptr;
    for (const Place& known : entry.places) {
        if (known.line == stop.location.line && known.column == stop.location.column) {
            place = &known;
        }
    }

    if (place == nullptr) {
        return refuse("it was not compiled for this statement");
    }

    for (ScriptDebugProbe* const probe : {place->condition.Get(), place->message.Get()}) {
        if (probe == nullptr) {
            continue;
        }

        StringBuilder<256> why(allocator_);
        const auto linked = probe->Link(debugger, 0, 0, why);
        if (linked) {
            continue;
        }

        // 식이 쓰는 다른 모듈이 바뀌었으면 adapter가 곧 다시 보낸다.
        if (entry.revision != debugger.Revision()) {
            return Found::Success(nullptr);
        }

        const auto told = Problem("expression", linked, why, out);
        return told ? Found::Success(nullptr) : Found::Failure(told.Error());
    }

    return Found::Success(place);
}

Result<void> ScriptDebugBreakpoints::JudgeEntry(sparks::VmDebugger& debugger,
                                                const sparks::VmStop& stop,
                                                const sparks::BytecodeModule* live,
                                                const File& file, Entry& entry,
                                                ScriptDebugVerdict& out) noexcept {
    const Place* place = nullptr;
    if (entry.HasCode()) {
        const auto found = FindPlace(debugger, stop, live, file, entry, out);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value() == nullptr) {
            return Result<void>::Success();
        }

        place = found.Value();
    }

    if (!entry.condition.IsEmpty()) {
        StringBuilder<128> why(allocator_);
        sparks::VmValueView value;
        auto evaluated = place->condition->Evaluate(debugger, 0, 0, value, why);
        if (!evaluated) {
            return Problem("condition", evaluated, why, out);
        }

        if (value.type != "bool") {
            why.Append("it is not a bool");
            return Problem("condition", evaluated, why, out);
        }

        if (value.slots[0] == 0) {
            return Result<void>::Success();
        }
    }

    ++entry.hits;
    if (!Reaches(entry)) {
        return Result<void>::Success();
    }

    if (entry.message.IsEmpty()) {
        out.stops = true;
        return Result<void>::Success();
    }

    StringBuilder<128> why(allocator_);
    sparks::VmValueView value;
    auto evaluated = place->message->Evaluate(debugger, 0, 0, value, why);
    if (evaluated && value.type != "string") {
        why.Append("it is not a string");
        return Problem("message", evaluated, why, out);
    }

    if (!evaluated) {
        return Problem("message", evaluated, why, out);
    }

    String text(allocator_);
    if (auto copied = text.TryAssign(sparks::VmStringOf(value.Buffer())); !copied) {
        return copied;
    }

    return out.messages.TryPushBack(Move(text));
}

Result<void> ScriptDebugBreakpoints::Judge(sparks::VmDebugger& debugger, const sparks::VmStop& stop,
                                           const sparks::BytecodeModule* live,
                                           ScriptDebugVerdict& out) noexcept {
    const sparks::BytecodeModule& code = stop.module->Module();
    File* const file =
        code.path == sparks::NoBytecodeIndex ? nullptr : FindFile(code.String(code.path));
    if (file == nullptr) {
        out.stops = true; // 모르는 breakpoint를 조용히 지나치지 않는다
        return Result<void>::Success();
    }

    for (Entry& entry : file->entries) {
        // 멈춘 모듈의 코드로 맞춘다(VmDebugger와 같은 규칙). 정지했던 실행은 옛 코드일 수 있다.
        if (sparks::VmBreakpointLine(code, entry.line) != stop.location.line) {
            continue;
        }

        if (auto judged = JudgeEntry(debugger, stop, live, *file, entry, out); !judged) {
            return judged;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
