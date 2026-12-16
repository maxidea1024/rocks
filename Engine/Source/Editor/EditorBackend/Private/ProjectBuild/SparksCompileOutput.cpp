#include <EditorBackend/ProjectBuild/SparksCompileOutput.h>

#include <Base/NumericLimits.h>

namespace rocks::editor {

namespace {

// 구조 출력의 kind 값이다(SparksTools f4-D1, 러너 b-D3).
constexpr StringView DiagnosticKindName = "diagnostic";
constexpr StringView ProgressKindName = "progress";
constexpr StringView ResultKindName = "result";
constexpr StringView LogKindName = "log";
// 빠른 수정 중 편집기가 아는 것이다.
constexpr StringView RetireIdActionName = "retireId";
// 진단 범위 필드 수다(line·column·endLine·endColumn).
constexpr usize SparksSpanFieldCount = 4;
// 요약이 가르는 result 명령이다.
constexpr StringView BuildCommandName = "build";
constexpr StringView IdsCommandName = "ids";

// key의 문자열 값이다. 없으면 빈 값이고 optional이 아니면 실패다. 문자열이 아니면 실패다.
bool SparksOutputText(JsonValue object, StringView key, bool optional, StringView& out) noexcept {
    const JsonValue value = object.Find(key);
    if (!value.IsValid()) {
        out = {};
        return optional;
    }

    if (!value.IsString()) {
        return false;
    }

    out = value.GetString();
    return true;
}

// key의 음이 아닌 정수(uint32 범위)다. 없거나 형·범위가 틀리면 실패다.
bool SparksOutputCount(JsonValue object, StringView key, uint32& out) noexcept {
    const JsonValue value = object.Find(key);
    if (!value.IsValid() || !value.IsNumber()) {
        return false;
    }

    auto number = value.TryGetUInt64();
    if (!number || number.Value() > NumericLimits<uint32>::Max()) {
        return false;
    }

    out = static_cast<uint32>(number.Value());
    return true;
}

bool SparksOutputStage(StringView name, SparksCompileStage& out) noexcept {
    const struct {
        StringView name;
        SparksCompileStage stage;
    } stages[] = {{"load", SparksCompileStage::Load},
                  {"compile", SparksCompileStage::Compile},
                  {"issue", SparksCompileStage::Issue},
                  {"write", SparksCompileStage::Write}};
    for (const auto& known : stages) {
        if (known.name == name) {
            out = known.stage;
            return true;
        }
    }

    return false;
}

bool SparksOutputLevel(StringView name, SparksCompileLogLevel& out) noexcept {
    const struct {
        StringView name;
        SparksCompileLogLevel level;
    } levels[] = {{"info", SparksCompileLogLevel::Info},
                  {"warning", SparksCompileLogLevel::Warning},
                  {"error", SparksCompileLogLevel::Error}};
    for (const auto& known : levels) {
        if (known.name == name) {
            out = known.level;
            return true;
        }
    }

    return false;
}

// 진단 범위다: 넷이 다 없으면 범위 없음, 넷이 다 있으면 그 값(줄·열 1 이상), 일부만이면 실패다.
bool SparksOutputSpan(JsonValue object, SparksCompileSpan& out) noexcept {
    const StringView keys[] = {"line", "column", "endLine", "endColumn"};
    uint32* const slots[] = {&out.line, &out.column, &out.endLine, &out.endColumn};
    usize present = 0;
    for (const StringView key : keys) {
        present += object.Find(key).IsValid() ? 1 : 0;
    }

    out = SparksCompileSpan{};
    if (present == 0) {
        return true;
    }

    if (present != SparksSpanFieldCount) {
        return false;
    }

    for (usize index = 0; index < SparksSpanFieldCount; ++index) {
        if (!SparksOutputCount(object, keys[index], *slots[index]) || *slots[index] == 0) {
            out = SparksCompileSpan{};
            return false;
        }
    }

    return true;
}

// actions에서 retireId 첫 항목의 entry다(없으면 빈 값). actions·항목의 모양이 틀리면 실패다.
bool SparksOutputRetireEntry(JsonValue object, StringView& out) noexcept {
    out = {};
    const JsonValue actions = object.Find("actions");
    if (!actions.IsValid()) {
        return true;
    }

    if (!actions.IsArray()) {
        return false;
    }

    for (usize index = 0; index < actions.Size(); ++index) {
        const JsonValue action = actions.At(index);
        StringView kind;
        if (!action.IsObject() || !SparksOutputText(action, "kind", false, kind)) {
            return false;
        }

        if (kind != RetireIdActionName) {
            continue;
        }

        StringView entry;
        if (!SparksOutputText(action, "entry", false, entry) || entry.IsEmpty()) {
            return false;
        }

        if (out.IsEmpty()) {
            out = entry;
        }
    }

    return true;
}

// text를 칸에 담는다(code point 경계에서 자름).
void StoreSparksOutputText(StringView text, char* storage, usize& bytes) noexcept {
    const StringView fitted = text.LeftBytesAtCodePoint(SparksCompileOutput::ProblemTextBytes);
    for (usize index = 0; index < fitted.ByteCount(); ++index) {
        storage[index] = fitted.Data()[index];
    }

    bytes = fitted.ByteCount();
}

} // namespace

SparksCompileOutput::SparksCompileOutput(Allocator& allocator) noexcept : document_(allocator) {
}

void SparksCompileOutput::BeginCompile() noexcept {
    sawBuild_ = false;
    sawIds_ = false;
    buildDiagnostics_ = 0;
    buildExit_ = 0;
    retired_ = 0;
    errorLogs_ = 0;
    unparsed_ = 0;
    outOfMemory_ = 0;
    lastErrorBytes_ = 0;
    lastProblemBytes_ = 0;
}

SparksCompileLineKind SparksCompileOutput::Parse(StringView line) noexcept {
    diagnostic_ = SparksCompileDiagnosticView{};
    progress_ = SparksCompileProgress{};
    result_ = SparksCompileResultView{};
    log_ = SparksCompileLogView{};
    const JsonError parsed = document_.Parse(line);
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        ++outOfMemory_;
        return Unparsed(line);
    }

    if (!parsed.Succeeded() || !document_.Root().IsObject()) {
        return Unparsed(line);
    }

    const SparksCompileLineKind kind = ParseObject(document_.Root());
    return kind == SparksCompileLineKind::Unparsed ? Unparsed(line) : kind;
}

SparksCompileLineKind SparksCompileOutput::ParseObject(JsonValue root) noexcept {
    StringView kind;
    if (!SparksOutputText(root, "kind", false, kind)) {
        return SparksCompileLineKind::Unparsed;
    }

    if (kind == DiagnosticKindName) {
        SparksCompileDiagnosticView& diagnostic = diagnostic_;
        if (!SparksOutputText(root, "code", false, diagnostic.code) ||
            !SparksOutputText(root, "name", true, diagnostic.name) ||
            !SparksOutputText(root, "path", false, diagnostic.path) ||
            !SparksOutputText(root, "message", false, diagnostic.message) ||
            !SparksOutputText(root, "explanation", true, diagnostic.explanation) ||
            !SparksOutputText(root, "fix", true, diagnostic.fix) ||
            !SparksOutputSpan(root, diagnostic.span) ||
            !SparksOutputRetireEntry(root, diagnostic.retireEntry)) {
            diagnostic_ = SparksCompileDiagnosticView{};
            return SparksCompileLineKind::Unparsed;
        }

        return SparksCompileLineKind::Diagnostic;
    }

    if (kind == ProgressKindName) {
        StringView stage;
        if (!SparksOutputText(root, "stage", false, stage) ||
            !SparksOutputStage(stage, progress_.stage) ||
            !SparksOutputCount(root, "done", progress_.done) ||
            !SparksOutputCount(root, "total", progress_.total)) {
            progress_ = SparksCompileProgress{};
            return SparksCompileLineKind::Unparsed;
        }

        return SparksCompileLineKind::Progress;
    }

    if (kind == ResultKindName) {
        if (!SparksOutputText(root, "command", false, result_.command) ||
            !SparksOutputCount(root, "diagnostics", result_.diagnostics) ||
            !SparksOutputCount(root, "exit", result_.exit)) {
            result_ = SparksCompileResultView{};
            return SparksCompileLineKind::Unparsed;
        }

        if (root.Find("retired").IsValid()) {
            if (!SparksOutputCount(root, "retired", result_.retired)) {
                result_ = SparksCompileResultView{};
                return SparksCompileLineKind::Unparsed;
            }

            result_.hasRetired = true;
        }

        if (result_.command == BuildCommandName) {
            sawBuild_ = true;
            buildDiagnostics_ = result_.diagnostics;
            buildExit_ = result_.exit;
        } else if (result_.command == IdsCommandName) {
            sawIds_ = true;
            retired_ = result_.retired;
        }

        return SparksCompileLineKind::Result;
    }

    if (kind == LogKindName) {
        StringView level;
        if (!SparksOutputText(root, "level", false, level) ||
            !SparksOutputLevel(level, log_.level) ||
            !SparksOutputText(root, "message", false, log_.message)) {
            log_ = SparksCompileLogView{};
            return SparksCompileLineKind::Unparsed;
        }

        if (log_.level == SparksCompileLogLevel::Error) {
            ++errorLogs_;
            StoreSparksOutputText(log_.message, lastError_, lastErrorBytes_);
        }

        return SparksCompileLineKind::Log;
    }

    return SparksCompileLineKind::Unparsed;
}

SparksCompileLineKind SparksCompileOutput::Unparsed(StringView line) noexcept {
    ++unparsed_;
    StoreSparksOutputText(line, lastProblem_, lastProblemBytes_);
    return SparksCompileLineKind::Unparsed;
}

Result<void> AppendSparksDiagnosticText(StringBuilderBase& builder,
                                        const SparksCompileDiagnosticView& diagnostic) noexcept {
    if (diagnostic.span.HasSpan()) {
        return builder.TryAppendFormat("{}:{}:{}: error {}: {}", diagnostic.path,
                                       diagnostic.span.line, diagnostic.span.column,
                                       diagnostic.code, diagnostic.message);
    }

    return builder.TryAppendFormat("{}: error {}: {}", diagnostic.path, diagnostic.code,
                                   diagnostic.message);
}

} // namespace rocks::editor
