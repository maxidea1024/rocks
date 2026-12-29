#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Platform/File.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksTools/SparksCommand.h>
#include "Workspace.h"

// `sparks` 명령들이 함께 쓰는 인자·작업 공간
// 상태다(Docs/Design/SparksTools/02-StagesStructure.ko.md 2절·7절).
namespace rocks::sparks::tools::detail {

// 출력 builder의 inline 크기다(넘치면 allocator에서 늘린다).
inline constexpr usize OutputInlineBytes = 4096;

enum class DumpKind : uint8 {
    None,
    Syntax,
    Names,
    Types,
    Ir,
    Bytecode
};

// 명령 인자 분해 결과다(T5).
struct CommandArguments {
    explicit CommandArguments(Allocator& allocator) noexcept
        : schemas(allocator), paths(allocator), retire(allocator) {
    }

    StringView command;
    Array<StringView> schemas;
    Array<StringView> paths;
    DumpKind dump = DumpKind::None;
    StringView out; // build의 `--out`
    bool hasOut = false;
    StringView program; // build의 `--program`(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.83절)
    bool hasProgram = false;
    // build의 `--declarations`(실행 중 컴파일의 선언 묶음 — SparksRelease 8.1절)
    bool declarations = false;
    bool issueIds = false; // build의 `--issue-ids`(발급 대기를 먼저 발급한다)
    bool check = false;    // fmt의 `--check`
    // build·dump의 `--strip <server|client>`(SparksLanguage 14.7절, 없으면 None)
    CodeStrip strip = CodeStrip::None;
    bool keepLocals = false; // build·dump의 `--keep-locals`(SparksDebugger 3절)
    uint32 maxFrames = 0;    // test의 `--max-frames`(없으면 0 — 실행기 기본값)
    // check·build·ids의 `--json`(JSON Lines 출력 — Docs/Design/ScriptRuntime/36-EI6f4.ko.md
    // 32.112절 f4-D1)
    bool json = false;
    // ids의 `--retire <kind>:<키>`(f4-D2 — 인자 순서)
    Array<StringView> retire;
};

// 은퇴할 manifest 항목 하나다(`ids --retire` — 32.112절 f4-D2).
struct RetireTarget {
    explicit RetireTarget(Allocator& allocator) noexcept : kind(allocator), name(allocator) {
    }

    uint32 package = 0;   // 작업 공간 패키지 번호
    usize diagnostic = 0; // 맞춘 S1005 진단 번호(settled 색인)
    bool written = false; // 그 패키지 manifest를 썼다(쓰기 실패 때 안 쓴 것만 다시 연다)
    String kind;
    String name;
};

// 명령 결과 수다(`--json`의 result 객체 — 32.112절 f4-D1). 글 출력과 같은 값을 모은다.
struct CommandReport {
    uint32 written = 0;   // build가 쓴(바뀐) 모듈 수
    bool program = false; // build가 프로그램 목록까지 갔다(`--program`)
    bool programChanged = false;
    uint32 removed = 0;     // build가 지운 목록 밖 모듈 수
    bool issuedIds = false; // 발급(ids·`build --issue-ids`)까지 갔다
    uint32 issued = 0;
    uint32 renamed = 0;
    uint32 retired = 0;
};

// 명령 하나의 작업 공간과 그 컴파일이다.
struct CommandContext {
    CommandContext(Allocator& allocator, platform::FileSystem& files,
                   const CommandArguments& arguments, CommandOutput& output) noexcept
        : allocator(allocator), files(files), arguments(arguments), output(output),
          workspace(allocator), sources(allocator), diagnostics(allocator),
          compilation(allocator, sources), modules(allocator), packages(allocator),
          inputs(allocator), moduleFolder(allocator), startedTicks(DateTime::UtcNow().Ticks()),
          retireTargets(allocator), settled(allocator) {
    }

    Allocator& allocator;
    platform::FileSystem& files;
    const CommandArguments& arguments;
    CommandOutput& output;
    Workspace workspace;
    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    Array<uint32> modules;        // 작업 공간 파일마다 모듈 번호(모듈이 아니면 NoModule)
    Array<uint32> packages;       // 작업 공간 패키지마다 compilation 패키지 번호
    Array<WorkspaceInput> inputs; // compilation에 넣은 원문(넣은 순서)
    // `--out`의 목록 폴더 기준 상대 경로(`/` 구분, 같으면 빈 값 — `--program`일 때만, 7.5절 개정
    // 24)
    String moduleFolder;
    // 명령을 시작한 시각이다(작업 공간을 읽기 전 — 관리 출력 목록의 수정 시각, 7.5절 개정 26).
    int64 startedTicks = 0;
    // `ids --retire`가 은퇴할 항목(인자 순서)과, 그 은퇴가 고치는 진단(diagnostics 색인마다 0·1 —
    // 출력·수에서 빠진다, 비면 없음)이다(32.112절 f4-D2).
    Array<RetireTarget> retireTargets;
    Array<uint8> settled;
    usize settledCount = 0;
    CommandReport report;
};

// 발급한 manifest로 한 확인 컴파일이다(`build --issue-ids`가 다시 컴파일하지 않고 그 결과로 쓴다).
// modules·packages는 CommandContext와 같은 뜻이다(작업 공간은 원래 context의 것).
struct VerifiedCompile {
    explicit VerifiedCompile(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources),
          modules(allocator), packages(allocator), inputs(allocator) {
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    Array<uint32> modules;
    Array<uint32> packages;
    Array<WorkspaceInput> inputs;
};

// `--out`(out)의 목록 파일(program) 폴더 기준 상대 경로를 folder에 쓴다(`/` 구분, 같은 폴더면 빈
// 값 — 7.5절 개정 24). 두 경로는 작업 폴더 기준 절대 경로로 만든 뒤 구간 단위로 비교한다(Windows는
// ASCII 대소문자를 가리지 않는다 — folder는 out의 표기다). 값 false는 out이 목록 폴더 밖(다른 루트
// 포함)이다. 실패: 경로로 쓸 수 없는 값은 그 원인(InvalidArgument·Unsupported), 작업 폴더를 읽지
// 못함 NotFound, 할당 실패 OutOfMemory.
//
//   String folder(allocator);
//   auto inside = ProgramModuleFolder(allocator, "Out/Sparks/Modules",
//                                     "Out/Sparks/P.json", folder);
//   // inside.Value() == true, folder == "Modules"
Result<bool> ProgramModuleFolder(Allocator& allocator, StringView out, StringView program,
                                 String& folder) noexcept;

// path를 작업 폴더 기준 절대 경로로 만든다(절대 경로는 정규화만 한다). 실패: 경로로 쓸 수 없는
// 값은 그 원인, 작업 폴더를 읽지 못함 NotFound, 할당 실패 OutOfMemory.
Result<String> BuildAbsolutePath(Allocator& allocator, StringView path) noexcept;

// 모듈 파일 번호(Workspace::Files 색인)를 진단 경로 byte 순으로 모은다. selectedOnly면 인자로 고른
// 모듈(파일 인자 그 자신, 폴더 인자 아래)만. 실패: 할당 실패.
Result<void> ModuleOrder(const Workspace& workspace, bool selectedOnly,
                         Array<usize>& order) noexcept;

// 요약 줄 `N errors in M modules`를 붙인다(N은 은퇴가 고친 진단을 뺀 수).
void AppendSummary(StringBuilderBase& text, const CommandContext& context) noexcept;

// 작업 공간의 모듈 파일 수다.
uint32 ModuleCount(const CommandContext& context) noexcept;

// 은퇴가 고친 진단을 뺀 진단 수다.
usize OpenDiagnosticCount(const CommandContext& context) noexcept;

// 진단 index가 은퇴로 고쳐졌는지다.
bool IsSettled(const CommandContext& context, usize index) noexcept;

// 고쳐지지 않은 진단을 8.1절 글 형식으로 붙인다. 실패: 할당 실패.
Result<void> AppendOpenDiagnostics(StringBuilderBase& out, const CommandContext& context) noexcept;

// `--json`이면 progress 객체 한 줄을 바로 쓴다(32.112절 f4-D1 — stage는 load·compile·issue·
// write). 아니면 아무것도 하지 않는다. 값 false는 할당·쓰기 실패(명령은 ExitError).
bool EmitProgress(CommandContext& context, StringView stage, uint32 done, uint32 total) noexcept;

// 고쳐지지 않은 진단마다 diagnostic 객체 한 줄을 붙인다(S1005에는 은퇴할 수 있을 때만 retireId
// action — 같은 패키지 모듈에 진단이 있으면 은퇴가 거부되므로 싣지 않는다, 32.117절 S2). 실패: 할당
// 실패, 잘못된 UTF-8(InvalidArgument).
Result<void> AppendJsonDiagnostics(StringBuilderBase& out, const CommandContext& context) noexcept;

// result 객체 한 줄을 붙인다(exit는 그 실행의 종료 코드 — ScriptRuntime 36장 32.120절 M1). 실패:
// 할당 실패.
Result<void> AppendJsonResult(StringBuilderBase& out, const CommandContext& context,
                              int32 exit) noexcept;

// 진단 경로가 path인 ID manifest의 작업 공간 패키지 번호다. 없으면 NoPackage.
uint32 PackageOfIdsFile(const CommandContext& context, StringView path) noexcept;

// 패키지의 모듈 원문에 진단이 있는가다(은퇴 거부 — ScriptRuntime 36장 32.116절 M1).
// CheckStableIds의 unstable(그 단계까지의 진단)보다 넓을 수 있다: 뒤 단계 진단도 본다(보수적 —
// 거부가 늘 뿐이다).
bool PackageHasModuleDiagnostics(const CommandContext& context, uint32 package) noexcept;

// `ids --retire` 인자를 이 컴파일의 S1005 진단과 맞춰 retireTargets·settled를 채운다. 값은
// 계속하면 ExitSuccess, 아니면 종료 코드(맞지 않는 항목은 사유를 표준 오류에 쓴다 — f4-D2).
int32 ResolveRetire(CommandContext& context) noexcept;

// 표준 오류에 `<path>: <message>` 한 줄을 쓰고 code를 돌려준다(path가 비면 `sparks: <message>`,
// 쓰기·할당 실패면 ExitError).
int32 ReportProblem(CommandContext& context, StringView path, StringView message,
                    int32 code) noexcept;

// context의 작업 공간을 인자로 읽는다(T3). 값은 계속하면 ExitSuccess, 아니면 종료 코드(배치 오류·
// 읽기 실패는 이유를 표준 오류에 쓴다).
int32 LoadContext(CommandContext& context) noexcept;

// 읽은 작업 공간을 stage까지 컴파일하고 진단을 정렬한다. 실패: 할당 실패.
Result<void> CompileContext(CommandContext& context, CompilationStage stage) noexcept;

// 진단 없는 컴파일의 발급 대기와 은퇴(retireTargets)를 manifest에 적용하고 확인 컴파일 뒤 쓴다
// (`ids` 본문 — 7.2절). text에 manifest마다 `<경로>: N new, R renamed` 줄(은퇴가 있으면
// `, T retired`)을 붙인다. verified가 있으면 확인 컴파일을
// 거기에 남긴다. 종료 코드를 돌려준다.
// issuePending이 거짓이면(남은 진단이 있는 ids) 은퇴만 쓰고 확인 컴파일을 하지 않는다(32.115절).
int32 IssueIds(CommandContext& context, StringBuilderBase& text, VerifiedCompile* verified,
               bool issuePending = true) noexcept;

// 명령 본문이다. text에는 진단이 붙어 있고 본문이 표준 출력 내용을 더 붙인다. 종료 코드를
// 돌려준다.
int32 RunBuild(CommandContext& context, StringBuilderBase& text) noexcept;
int32 RunIds(CommandContext& context, StringBuilderBase& text) noexcept;
int32 RunFmt(CommandContext& context, StringBuilderBase& text) noexcept;
int32 RunTest(CommandContext& context, StringBuilderBase& text) noexcept;

} // namespace rocks::sparks::tools::detail
