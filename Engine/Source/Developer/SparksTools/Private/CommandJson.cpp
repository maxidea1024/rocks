#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include "CommandInternal.h"
#include "IdManifest.h"

// `--json` 출력(JSON Lines)과 은퇴가 고친 진단 거르기다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md
// 32.112절 f4-D1·f4-D2).
namespace rocks::sparks::tools::detail {

namespace {

// JSON 줄 builder의 inline 크기다(넘치면 allocator에서 늘린다).
constexpr usize JsonLineInlineBytes = 1024;
// "S0412" 표기 builder의 inline 크기다.
constexpr usize CodeTextInlineBytes = 16;

// 객체 한 줄 쓰기다. JsonWriter는 첫 오류를 기억하므로 중간 결과를 버리고 Finish만 본다.
class CommandJsonLine {
public:
    explicit CommandJsonLine(StringBuilderBase& out) noexcept : writer_(out, LineOptions()) {
        Discard(writer_.BeginObject());
    }

    void Text(StringView key, StringView value) noexcept {
        Discard(writer_.Key(key));
        Discard(writer_.String(value));
    }

    void Number(StringView key, uint64 value) noexcept {
        Discard(writer_.Key(key));
        Discard(writer_.UInt64(value));
    }

    JsonWriter& Writer() noexcept {
        return writer_;
    }

    Result<void> Finish() noexcept {
        Discard(writer_.EndObject());
        return writer_.Finish();
    }

    static void Discard(Result<void> result) noexcept {
        static_cast<void>(result);
    }

private:
    static JsonWriterOptions LineOptions() noexcept {
        JsonWriterOptions options;
        options.compact = true;
        options.fixedFrames = true;
        options.detectDuplicateKeys = false; // 키는 이 파일이 정한 고정 이름이다
        return options;
    }

    JsonWriter writer_;
};

// 진단 path 값이다: 작업 폴더 기준 절대 경로, 구분자 `/`(f4-D1). 기준은 프로세스의 작업 폴더다 —
// 명령이 받은 FileSystem이 다른 뿌리를 쓰는 가상 파일 시스템이면 이 경로는 그 기준과
// 어긋난다(도구는 물리 파일 시스템으로만 돈다).
Result<String> JsonPath(Allocator& allocator, StringView path) noexcept {
    auto absolute = BuildAbsolutePath(allocator, path);
    if (!absolute) {
        return absolute;
    }

    return Path::NormalizeFilename(allocator, absolute.Value().View());
}

// 진단 하나의 객체 한 줄을 붙인다.
Result<void> AppendJsonDiagnostic(StringBuilderBase& out, const CommandContext& context,
                                  const Diagnostic& diagnostic) noexcept {
    Allocator& allocator = context.allocator;
    const SourceFile& file = context.sources.Get(diagnostic.Source());
    const uint32 number = static_cast<uint16>(diagnostic.Code());
    StringBuilder<CodeTextInlineBytes> code(allocator);
    if (auto appended = AppendDiagnosticCode(code, number); !appended) {
        return appended;
    }

    const DiagnosticCodeInfo* info = FindDiagnosticCode(number);
    auto path = JsonPath(allocator, file.Path());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    // S1005의 빠른 수정: 진단 범위 시작에 `name` 값이 있는 manifest 항목을 은퇴한다.
    String entryKind(allocator);
    String entryName(allocator);
    bool retire = false;
    if (diagnostic.Code() == DiagnosticCode::DataIdLost && diagnostic.HasSpan()) {
        auto found =
            FindIdEntryAt(allocator, file.Text(), diagnostic.Span().begin, entryKind, entryName);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        // 같은 패키지 모듈에 진단이 있으면 ResolveRetire가 거부하므로 action을 싣지 않는다(32.117절
        // S2).
        retire = found.Value() &&
                 !PackageHasModuleDiagnostics(context, PackageOfIdsFile(context, file.Path()));
    }

    StringBuilder<JsonLineInlineBytes> entry(allocator);
    if (retire) {
        entry.AppendFormat("{}:{}", entryKind.View(), entryName.View());
        if (entry.HasFailed()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    CommandJsonLine line(out);
    line.Text("kind", "diagnostic");
    line.Text("code", code.View());
    line.Text("name", info != nullptr ? info->name : StringView());
    line.Text("path", path.Value().View());
    if (diagnostic.HasSpan()) {
        const SourceLocation begin = file.Locate(diagnostic.Span().begin);
        const SourceLocation end = file.Locate(diagnostic.Span().end);
        line.Number("line", begin.line);
        line.Number("column", begin.column);
        line.Number("endLine", end.line);
        line.Number("endColumn", end.column);
    }

    line.Text("message", diagnostic.Message());
    if (!diagnostic.Explanation().IsEmpty()) {
        line.Text("explanation", diagnostic.Explanation());
    }

    if (!diagnostic.Fix().IsEmpty()) {
        line.Text("fix", diagnostic.Fix());
    }

    if (retire) {
        JsonWriter& writer = line.Writer();
        CommandJsonLine::Discard(writer.Key("actions"));
        CommandJsonLine::Discard(writer.BeginArray());
        CommandJsonLine::Discard(writer.BeginObject());
        CommandJsonLine::Discard(writer.Key("kind"));
        CommandJsonLine::Discard(writer.String("retireId"));
        CommandJsonLine::Discard(writer.Key("entry"));
        CommandJsonLine::Discard(writer.String(entry.View()));
        CommandJsonLine::Discard(writer.EndObject());
        CommandJsonLine::Discard(writer.EndArray());
    }

    return line.Finish();
}

} // namespace

uint32 ModuleCount(const CommandContext& context) noexcept {
    uint32 modules = 0;
    for (const WorkspaceFile& file : context.workspace.Files()) {
        modules += file.kind == WorkspaceFileKind::Module ? 1 : 0;
    }

    return modules;
}

usize OpenDiagnosticCount(const CommandContext& context) noexcept {
    return context.diagnostics.Count() - context.settledCount;
}

bool IsSettled(const CommandContext& context, usize index) noexcept {
    return index < context.settled.Size() && context.settled[index] != 0;
}

Result<void> AppendOpenDiagnostics(StringBuilderBase& out, const CommandContext& context) noexcept {
    if (context.settledCount == 0) {
        return AppendDiagnostics(out, context.sources, context.diagnostics);
    }

    for (usize index = 0; index < context.diagnostics.Count(); ++index) {
        if (IsSettled(context, index)) {
            continue;
        }

        const Diagnostic& diagnostic = context.diagnostics[index];
        StringBuilder<CodeTextInlineBytes> code(context.allocator);
        if (auto appended = AppendDiagnosticCode(code, static_cast<uint16>(diagnostic.Code()));
            !appended) {
            return appended;
        }

        if (auto appended = AppendSourceReport(
                out, context.sources, diagnostic.Source(), diagnostic.HasSpan(), diagnostic.Span(),
                code.View(), diagnostic.Message(), diagnostic.Explanation(), diagnostic.Fix());
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

bool EmitProgress(CommandContext& context, StringView stage, uint32 done, uint32 total) noexcept {
    if (!context.arguments.json) {
        return true;
    }

    StringBuilder<JsonLineInlineBytes> text(context.allocator);
    CommandJsonLine line(text);
    line.Text("kind", "progress");
    line.Text("stage", stage);
    line.Number("done", done);
    line.Number("total", total);
    return line.Finish() && context.output.WriteOutput(text.View());
}

Result<void> AppendJsonDiagnostics(StringBuilderBase& out, const CommandContext& context) noexcept {
    for (usize index = 0; index < context.diagnostics.Count(); ++index) {
        if (IsSettled(context, index)) {
            continue;
        }

        if (auto appended = AppendJsonDiagnostic(out, context, context.diagnostics[index]);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendJsonResult(StringBuilderBase& out, const CommandContext& context,
                              int32 exit) noexcept {
    const CommandReport& report = context.report;
    const StringView command = context.arguments.command;
    CommandJsonLine line(out);
    line.Text("kind", "result");
    line.Text("command", command);
    line.Number("diagnostics", OpenDiagnosticCount(context));
    line.Number("modules", ModuleCount(context));
    line.Number("exit", exit);
    if (command == "build") {
        line.Number("written", report.written);
        if (report.program) {
            line.Text("program",
                      report.programChanged ? StringView("changed") : StringView("unchanged"));
            line.Number("removed", report.removed);
        }
    }

    if (report.issuedIds || command == "ids") {
        line.Number("issued", report.issued);
        line.Number("renamed", report.renamed);
        line.Number("retired", report.retired);
    }

    return line.Finish();
}

} // namespace rocks::sparks::tools::detail
