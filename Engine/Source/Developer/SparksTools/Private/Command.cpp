#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <SparksCompiler/SyntaxTree.h>
#include <SparksTestHost/TestRunner.h>
#include "CommandInternal.h"

// `sparks` 명령 실행이다(Docs/Design/SparksTools/02-StagesStructure.ko.md 2절·7절·8절·9절 —
// check·dump·build·ids·fmt· test).
namespace rocks::sparks::tools {

namespace detail {

Result<void> ModuleOrder(const Workspace& workspace, bool selectedOnly,
                         Array<usize>& order) noexcept {
    const Span<const WorkspaceFile> files = workspace.Files();
    for (usize at = 0; at < files.Size(); ++at) {
        const WorkspaceFile& file = files[at];
        if (file.kind == WorkspaceFileKind::Module && (!selectedOnly || file.selected)) {
            if (auto pushed = order.TryPushBack(at); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(order.View(), [&](usize left, usize right) noexcept {
        return StringView::CompareBytes(files[left].path.View(), files[right].path.View()) < 0;
    });
    return Result<void>::Success();
}

void AppendSummary(StringBuilderBase& text, const CommandContext& context) noexcept {
    text.AppendFormat("{} errors in {} modules\n", OpenDiagnosticCount(context),
                      ModuleCount(context));
}

int32 ReportProblem(CommandContext& context, StringView path, StringView message,
                    int32 code) noexcept {
    StringBuilder<OutputInlineBytes> text(context.allocator);
    text.AppendFormat("{}: {}\n", path.IsEmpty() ? StringView("sparks") : path, message);
    if (text.HasFailed() || !context.output.WriteError(text.View())) {
        return ExitError;
    }

    return code;
}

int32 LoadContext(CommandContext& context) noexcept {
    // 경로 없는 관리 출력 `build`는 빈 프로그램이다(7.5절 개정 23 — 작업 공간을 읽지 않는다).
    if (context.arguments.paths.IsEmpty()) {
        return ExitSuccess;
    }

    StringBuilder<OutputInlineBytes> problem(context.allocator);
    bool ioFailure = false;
    auto loaded = context.workspace.Load(context.files, context.arguments.paths.View(),
                                         context.arguments.schemas.View(), problem, ioFailure);
    if (!loaded) {
        return ExitError;
    }

    if (!loaded.Value()) {
        problem.Append("\n");
        if (problem.HasFailed() || !context.output.WriteError(problem.View())) {
            return ExitError;
        }

        return ioFailure ? ExitError : ExitFailure;
    }

    for (const String& link : context.workspace.SkippedLinks()) {
        StringBuilder<OutputInlineBytes> note(context.allocator);
        note.AppendFormat("sparks: note: {}: a link outside the Sparks packages is not followed\n",
                          link.View());
        if (note.HasFailed() || !context.output.WriteError(note.View())) {
            return ExitError;
        }
    }

    return ExitSuccess;
}

Result<void> CompileContext(CommandContext& context, CompilationStage stage) noexcept {
    if (auto added = context.workspace.AddTo(context.sources, context.compilation,
                                             context.diagnostics, context.modules, context.packages,
                                             Span<const Workspace::IdsOverride>(), &context.inputs);
        !added) {
        return added;
    }

    if (auto staged = context.compilation.SetLastStage(stage); !staged) {
        return staged;
    }

    if (auto stripped = context.compilation.SetCodeStrip(context.arguments.strip); !stripped) {
        return stripped;
    }

    if (auto kept = context.compilation.SetKeepLocals(context.arguments.keepLocals); !kept) {
        return kept;
    }

    if (auto checked = context.compilation.Check(context.diagnostics); !checked) {
        return checked;
    }

    context.diagnostics.Sort(context.sources);
    return Result<void>::Success();
}

} // namespace detail

namespace {

using detail::CommandArguments;
using detail::CommandContext;
using detail::DumpKind;
using detail::OutputInlineBytes;
using detail::WorkspaceFile;

constexpr StringView Usage = R"(usage: sparks <command> [options] <path>...
commands:
  check    check the packages and print the diagnostics
  dump     print a dump of each module: --ast, --names, --types, --ir or --bytecode
  build    write each module's bytecode to --out <folder>/<package>/<module>.sparkc
           (fails when stable IDs are pending, unless --issue-ids)
  ids      issue the pending stable IDs into each package's .rocksids.json
           (--retire <kind>:<name>: also retire an ID reported as lost; may repeat)
  fmt      rewrite each module in the official format (--check: only list the files that differ)
  test     run the @test functions of the modules on the headless test host
options:
  --schema <folder>   engine binding schemas (*.sparkbind.json, *.sparkbind.json5) and literal dictionaries
                      (*.sparkdict.json); may repeat
  --out <folder>      the output folder of 'build'
  --program <file>    'build' also writes the program list (load order and hashes) and removes
                      the .sparkc files of --out that are not in it
  --strip <side>      'build' and 'dump' leave out the code a target does not run: server (for a
                      Client target) or client (for a Server target)
  --keep-locals       'build' and 'dump' keep local variables until the end of their block, so the
                      debugger can show them after their last use
  --declarations      'build --program' also writes what the game needs to compile statements sent to
                      it while it runs (the declarations without function bodies)
  --issue-ids         'build' first issues the pending stable IDs (like 'ids')
  --check             'fmt' writes nothing and fails when a file is not formatted
  --max-frames <N>    'test' lets a waiting test run N frames (1 to 1000000, default 600)
  --json              'check', 'build' and 'ids' write JSON Lines to the standard output
                      (diagnostic, progress and result objects)
a path is a folder (every package below it, or the package it is in) or a .spark file (its package;
dump, fmt and test use the modules below the path only). 'build --program' without a path writes an
empty program.
)";

// 사용법·오류 문장의 "1 to 1000000"은 이 상한이다.
static_assert(testing::MaxTestFrames == 1000000, "update the --max-frames usage text");

// `--max-frames` 값(10진수 1–MaxTestFrames — 앞의 0은 된다)이다. 틀리면 0.
uint32 ParseFrames(StringView text) noexcept {
    // 10진 자리 하나의 기수다.
    constexpr uint32 DecimalBase = 10;
    if (text.IsEmpty()) {
        return 0;
    }

    uint32 value = 0;
    for (usize at = 0; at < text.ByteCount(); ++at) {
        const char digit = text.Data()[at];
        if (digit < '0' || digit > '9') {
            return 0;
        }

        value = value * DecimalBase + static_cast<uint32>(digit - '0');
        if (value > testing::MaxTestFrames) {
            return 0; // 넘치기 전에 멈춘다
        }
    }

    return value;
}

// `--retire` 값이 `<kind>:<이름>`(kind는 S1005가 나는 넷 — SL 8장 S1005)인지다.
bool IsRetireEntry(StringView entry) noexcept {
    usize colon = 0;
    while (colon < entry.ByteCount() && entry.Data()[colon] != ':') {
        ++colon;
    }

    if (colon + 1 >= entry.ByteCount()) {
        return false;
    }

    const StringView kind(entry.Data(), colon);
    return kind == "type" || kind == "field" || kind == "subobject" || kind == "enumCase";
}

// 사용법 오류: 문장과 사용법을 오류 스트림에 쓴다.
int32 UsageError(CommandOutput& output, Allocator& allocator, StringView message) noexcept {
    StringBuilder<OutputInlineBytes> text(allocator);
    text.AppendFormat("sparks: {}\n", message);
    text.Append(Usage);
    if (text.HasFailed()) {
        return ExitError;
    }

    return output.WriteError(text.View()) ? ExitUsage : ExitError;
}

// 인자를 나눈다. 값 false는 사용법 오류(message에 이유).
bool Parse(Span<const StringView> input, CommandArguments& out, StringView& message,
           bool& outOfMemory) noexcept {
    outOfMemory = false;
    out.command = input[0];
    // 명령 이름을 먼저 본다(옵션 오류보다 앞 — `sparks frob --out o`는 알 수 없는 명령).
    if (out.command != "check" && out.command != "dump" && out.command != "build" &&
        out.command != "ids" && out.command != "fmt" && out.command != "test") {
        message = "unknown command";
        return false;
    }

    for (usize at = 1; at < input.Size(); ++at) {
        const StringView argument = input[at];
        if (argument == "--schema") {
            if (at + 1 == input.Size()) {
                message = "'--schema' needs a folder";
                return false;
            }

            outOfMemory = !out.schemas.TryPushBack(input[++at]);
            if (outOfMemory) {
                return false;
            }

            continue;
        }

        if (argument == "--check") {
            if (out.command != "fmt" || out.check) {
                message = out.command != "fmt" ? "'--check' is only for 'fmt'"
                                               : "'--check' is given twice";
                return false;
            }

            out.check = true;
            continue;
        }

        if (argument == "--max-frames") {
            if (out.command != "test" || out.maxFrames != 0) {
                message = out.command != "test" ? "'--max-frames' is only for 'test'"
                                                : "'test' takes one --max-frames";
                return false;
            }

            out.maxFrames = at + 1 < input.Size() ? ParseFrames(input[++at]) : 0;
            if (out.maxFrames == 0) {
                message = "'--max-frames' needs a number from 1 to 1000000";
                return false;
            }

            continue;
        }

        if (argument == "--program") {
            if (out.command != "build" || out.hasProgram || at + 1 == input.Size()) {
                message = out.command != "build" ? "'--program' is only for 'build'"
                          : out.hasProgram       ? "'build' takes one --program"
                                                 : "'--program' needs a file";
                return false;
            }

            out.program = input[++at];
            out.hasProgram = true;
            continue;
        }

        if (argument == "--strip") {
            const bool allowed = out.command == "build" || out.command == "dump";
            if (!allowed || out.strip != CodeStrip::None) {
                message = !allowed ? "'--strip' is only for 'build' and 'dump'"
                                   : "'--strip' is given twice";
                return false;
            }

            if (at + 1 == input.Size() || !ParseCodeStrip(input[++at], out.strip)) {
                message = "'--strip' needs 'server' or 'client'";
                return false;
            }

            continue;
        }

        if (argument == "--keep-locals") {
            const bool allowed = out.command == "build" || out.command == "dump";
            if (!allowed || out.keepLocals) {
                message = !allowed ? "'--keep-locals' is only for 'build' and 'dump'"
                                   : "'--keep-locals' is given twice";
                return false;
            }

            out.keepLocals = true;
            continue;
        }

        if (argument == "--declarations") {
            if (out.command != "build" || out.declarations) {
                message = out.command != "build" ? "'--declarations' is only for 'build'"
                                                 : "'--declarations' is given twice";
                return false;
            }

            out.declarations = true;
            continue;
        }

        if (argument == "--issue-ids") {
            if (out.command != "build" || out.issueIds) {
                message = out.command != "build" ? "'--issue-ids' is only for 'build'"
                                                 : "'--issue-ids' is given twice";
                return false;
            }

            out.issueIds = true;
            continue;
        }

        if (argument == "--json") {
            const bool allowed =
                out.command == "check" || out.command == "build" || out.command == "ids";
            if (!allowed || out.json) {
                message = !allowed ? "'--json' is only for 'check', 'build' and 'ids'"
                                   : "'--json' is given twice";
                return false;
            }

            out.json = true;
            continue;
        }

        if (argument == "--retire") {
            if (out.command != "ids" || at + 1 == input.Size()) {
                message = out.command != "ids" ? "'--retire' is only for 'ids'"
                                               : "'--retire' needs <kind>:<name>";
                return false;
            }

            const StringView entry = input[++at];
            if (!IsRetireEntry(entry)) {
                message = "'--retire' needs <kind>:<name> (kind is type, field, subobject or "
                          "enumCase)";
                return false;
            }

            for (const StringView given : out.retire) {
                if (given == entry) {
                    message = "'--retire' names one ID twice";
                    return false;
                }
            }

            outOfMemory = !out.retire.TryPushBack(entry);
            if (outOfMemory) {
                return false;
            }

            continue;
        }

        if (argument == "--out") {
            if (out.command != "build" || out.hasOut || at + 1 == input.Size()) {
                message = out.command != "build" ? "'--out' is only for 'build'"
                          : out.hasOut           ? "'build' takes one --out"
                                                 : "'--out' needs a folder";
                return false;
            }

            out.out = input[++at];
            out.hasOut = true;
            continue;
        }

        const DumpKind kind = argument == "--ast"        ? DumpKind::Syntax
                              : argument == "--names"    ? DumpKind::Names
                              : argument == "--types"    ? DumpKind::Types
                              : argument == "--ir"       ? DumpKind::Ir
                              : argument == "--bytecode" ? DumpKind::Bytecode
                                                         : DumpKind::None;
        if (kind != DumpKind::None) {
            if (out.command != "dump" || out.dump != DumpKind::None) {
                message = out.command != "dump" ? "a dump option is only for 'dump'"
                                                : "'dump' takes one dump option";
                return false;
            }

            out.dump = kind;
            continue;
        }

        if (argument.StartsWith("--")) {
            message = "unknown option";
            return false;
        }

        outOfMemory = !out.paths.TryPushBack(argument);
        if (outOfMemory) {
            return false;
        }
    }

    if (out.command == "build" && !out.hasOut) {
        message = "'build' needs --out <folder>";
        return false;
    }

    if (out.declarations && !out.hasProgram) {
        message = "'--declarations' needs --program <file>";
        return false;
    }

    if (out.command == "dump" && out.dump == DumpKind::None) {
        message = "'dump' needs --ast, --names, --types, --ir or --bytecode";
        return false;
    }

    // 관리 출력 `build`만 경로 없이 돈다(빈 프로그램 — 패키지를 모두 지운 프로젝트, 7.5절).
    if (out.paths.IsEmpty() && !(out.command == "build" && out.hasProgram)) {
        message = "no path given";
        return false;
    }

    return true;
}

CompilationStage StageOf(DumpKind kind) noexcept {
    switch (kind) {
    case DumpKind::Syntax:
        return CompilationStage::Syntax;
    case DumpKind::Names:
        return CompilationStage::Names;
    case DumpKind::Types:
        return CompilationStage::Types;
    default:
        return CompilationStage::All;
    }
}

// 모듈 하나의 덤프를 붙인다. 값 false는 그 모듈의 덤프가 없다(그 단계 전에 멈춤·진단).
Result<bool> AppendDump(StringBuilderBase& out, DumpKind kind, const SourceSet& sources,
                        const Compilation& compilation, uint32 module) noexcept {
    switch (kind) {
    case DumpKind::Syntax: {
        const SyntaxTree* tree = compilation.ModuleTree(module);
        if (tree == nullptr) {
            return Result<bool>::Success(false);
        }

        if (auto appended = AppendSyntaxDump(out, sources, *tree); !appended) {
            return Result<bool>::Failure(appended.Error());
        }

        return Result<bool>::Success(true);
    }
    case DumpKind::Names:
    case DumpKind::Types:
    case DumpKind::Ir:
    case DumpKind::Bytecode: {
        auto appended = kind == DumpKind::Names   ? compilation.AppendNameDump(out, module)
                        : kind == DumpKind::Types ? compilation.AppendTypeDump(out, module)
                        : kind == DumpKind::Ir    ? compilation.AppendIrDump(out, module)
                                                  : compilation.AppendBytecodeDump(out, module);
        if (!appended) {
            if (appended.Error() == ErrorCode::InvalidArgument) {
                return Result<bool>::Success(false);
            }

            return Result<bool>::Failure(appended.Error());
        }

        return Result<bool>::Success(true);
    }
    default:
        return Result<bool>::Success(false);
    }
}

} // namespace

int32 RunCommand(Allocator& allocator, platform::FileSystem& files,
                 Span<const StringView> arguments, CommandOutput& output) noexcept {
    if (arguments.IsEmpty()) {
        return UsageError(output, allocator, "no command given");
    }

    CommandArguments parsed(allocator);
    StringView message;
    bool outOfMemory = false;
    if (!Parse(arguments, parsed, message, outOfMemory)) {
        return outOfMemory ? ExitError : UsageError(output, allocator, message);
    }

    // 관리 출력 모듈 폴더는 목록 폴더 안이다(7.5절 개정 24 — 목록의 file이 목록 폴더 기준이다).
    String moduleFolder(allocator);
    if (parsed.hasProgram) {
        auto inside =
            detail::ProgramModuleFolder(allocator, parsed.out, parsed.program, moduleFolder);
        if (!inside) {
            if (inside.Error() == ErrorCode::OutOfMemory) {
                return ExitError;
            }

            StringBuilder<OutputInlineBytes> text(allocator);
            text.AppendFormat("sparks: the '--out' and '--program' paths could not be compared "
                              "({})\n",
                              ErrorCodeName(inside.Error()));
            if (!text.HasFailed()) {
                static_cast<void>(output.WriteError(text.View()));
            }

            return ExitError;
        }

        if (!inside.Value()) {
            return UsageError(output, allocator,
                              "'--out' must be the folder of the --program file or a folder "
                              "below it");
        }
    }

    // 작업 공간(T3).
    CommandContext context(allocator, files, parsed, output);
    context.moduleFolder = Move(moduleFolder);
    if (!detail::EmitProgress(context, "load", 0, 0)) {
        return ExitError;
    }

    if (const int32 code = detail::LoadContext(context); code != ExitSuccess) {
        return code;
    }

    // fmt는 컴파일하지 않는다(파일마다 구문만 — 8.3절).
    if (parsed.command == "fmt") {
        StringBuilder<OutputInlineBytes> text(allocator);
        const int32 code = detail::RunFmt(context, text);
        if (code == ExitError || text.HasFailed() || !output.WriteOutput(text.View())) {
            return ExitError;
        }

        return code;
    }

    const uint32 moduleCount = detail::ModuleCount(context);
    if (!detail::EmitProgress(context, "compile", 0, moduleCount) ||
        !detail::CompileContext(context, StageOf(parsed.dump)) ||
        !detail::EmitProgress(context, "compile", moduleCount, moduleCount)) {
        return ExitError;
    }

    // 은퇴할 항목을 이 컴파일의 S1005와 맞춘다(고친 진단은 출력·수에서 빠진다 — f4-D2).
    if (parsed.command == "ids") {
        if (const int32 resolved = detail::ResolveRetire(context); resolved != ExitSuccess) {
            return resolved;
        }
    }

    // 진단은 본문 뒤에 만든다: 은퇴를 쓰지 못한 ids는 그 S1005를 다시 연다(32.115절). `--json`이면
    // 본문 글은 버리고 진단·result 객체를 쓴다(32.112절 f4-D1).
    StringBuilder<OutputInlineBytes> text(allocator);
    int32 code = detail::OpenDiagnosticCount(context) == 0 ? ExitSuccess : ExitFailure;
    if (parsed.command == "dump") {
        // 모듈 목록(진단 경로 byte 순 — 파일 인자는 고른 모듈만).
        Array<usize> order(allocator);
        if (!detail::ModuleOrder(context.workspace, true, order)) {
            return ExitError;
        }

        const Span<const WorkspaceFile> loadedFiles = context.workspace.Files();
        for (const usize at : order) {
            text.AppendFormat("== {}\n", loadedFiles[at].path.View());
            auto dumped = AppendDump(text, parsed.dump, context.sources, context.compilation,
                                     context.modules[at]);
            if (!dumped) {
                return ExitError;
            }

            if (!dumped.Value()) {
                text.Append("(no dump: the module stopped before this stage)\n");
            }
        }
    } else if (parsed.command == "build") {
        code = detail::RunBuild(context, text);
    } else if (parsed.command == "ids") {
        code = detail::RunIds(context, text);
    } else if (parsed.command == "test") {
        code = detail::RunTest(context, text);
    } else {
        detail::AppendSummary(text, context);
    }

    if (parsed.json) {
        StringBuilder<OutputInlineBytes> json(allocator);
        if (!detail::AppendJsonDiagnostics(json, context) ||
            !detail::AppendJsonResult(json, context, code) || !output.WriteOutput(json.View())) {
            return ExitError;
        }

        return code;
    }

    StringBuilder<OutputInlineBytes> diagnostics(allocator);
    if (!detail::AppendOpenDiagnostics(diagnostics, context) || text.HasFailed() ||
        !output.WriteOutput(diagnostics.View()) || !output.WriteOutput(text.View())) {
        return ExitError;
    }

    return code;
}

} // namespace rocks::sparks::tools
