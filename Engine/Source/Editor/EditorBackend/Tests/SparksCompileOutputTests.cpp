#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksCompileOutput.h>
#include <EditorBackend/ProjectBuild/SparksDiagnosticList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Sparks compile 구조 출력 파서와 진단 목록 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md
// 32.119절 c1-D3·c1-D4): 사건마다 양성·음성, 요약·판정, 진단 글, 목록의 Begin·Commit·Abandon·
// Version·할당 실패.
namespace sparks_compile_output_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView FullDiagnostic =
    R"({"kind":"diagnostic","code":"S1005","name":"data-id-lost","path":"C:/P/Pkg/Game.rocksids.json","line":3,"column":5,"endLine":3,"endColumn":20,"message":"stable ID is lost","explanation":"why","fix":"how","actions":[{"kind":"insertFormerly"},{"kind":"retireId","entry":"field:Game/Hero.Health"},{"kind":"retireId","entry":"field:Game/Other"}]})";
constexpr StringView BareDiagnostic =
    R"({"kind":"diagnostic","code":"S1108","path":"C:/P/Pkg/lower.spark","message":"module path is lower case"})";
constexpr StringView BuildResult =
    R"({"kind":"result","command":"build","diagnostics":2,"modules":3,"exit":1,"written":0})";
constexpr StringView CleanBuildResult =
    R"({"kind":"result","command":"build","diagnostics":0,"modules":3,"exit":0,"written":3})";
// 출력 폴더 잠금처럼 진단 없이 본문에서 끝난 build다(32.120절 M1).
constexpr StringView LockedBuildResult =
    R"({"kind":"result","command":"build","diagnostics":0,"modules":3,"exit":1,"written":0})";
constexpr StringView IdsResult =
    R"({"kind":"result","command":"ids","diagnostics":0,"modules":3,"exit":0,"issued":0,"renamed":0,"retired":2})";
// 해석 상한을 넘는 log 글 바이트 수다("가" 3 byte × 200).
constexpr usize LongMessageRepeats = 200;
constexpr usize HangulBytes = 3;

} // namespace

TEST(SparksCompileOutput_DiagnosticWithSpanAndActions) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    output.BeginCompile();
    REQUIRE(output.Parse(FullDiagnostic) == SparksCompileLineKind::Diagnostic);
    const SparksCompileDiagnosticView& diagnostic = output.Diagnostic();
    CHECK(diagnostic.code == "S1005");
    CHECK(diagnostic.name == "data-id-lost");
    CHECK(diagnostic.path == "C:/P/Pkg/Game.rocksids.json");
    CHECK(diagnostic.message == "stable ID is lost");
    CHECK(diagnostic.explanation == "why");
    CHECK(diagnostic.fix == "how");
    CHECK(diagnostic.span.HasSpan());
    CHECK(diagnostic.span.line == 3);
    CHECK(diagnostic.span.column == 5);
    CHECK(diagnostic.span.endLine == 3);
    CHECK(diagnostic.span.endColumn == 20);
    // 모르는 action kind는 건너뛰고 retireId 첫 항목을 든다.
    CHECK(diagnostic.retireEntry == "field:Game/Hero.Health");

    char text[256];
    FixedStringBuilder builder{Span<char>(text)};
    REQUIRE(AppendSparksDiagnosticText(builder, diagnostic));
    CHECK(builder.View() == "C:/P/Pkg/Game.rocksids.json:3:5: error S1005: stable ID is lost");
    CHECK(output.UnparsedCount() == 0);
}

TEST(SparksCompileOutput_DiagnosticWithoutSpan) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    REQUIRE(output.Parse(BareDiagnostic) == SparksCompileLineKind::Diagnostic);
    const SparksCompileDiagnosticView& diagnostic = output.Diagnostic();
    CHECK(diagnostic.code == "S1108");
    CHECK(diagnostic.name.IsEmpty());
    CHECK(diagnostic.explanation.IsEmpty());
    CHECK(diagnostic.fix.IsEmpty());
    CHECK(diagnostic.retireEntry.IsEmpty());
    CHECK(!diagnostic.span.HasSpan());

    char text[256];
    FixedStringBuilder builder{Span<char>(text)};
    REQUIRE(AppendSparksDiagnosticText(builder, diagnostic));
    CHECK(builder.View() == "C:/P/Pkg/lower.spark: error S1108: module path is lower case");

    // 다음 Parse는 앞 사건을 지운다.
    REQUIRE(output.Parse(R"({"kind":"log","level":"info","message":"ok"})") ==
            SparksCompileLineKind::Log);
    CHECK(output.Diagnostic().code.IsEmpty());
}

TEST(SparksCompileOutput_ProgressStages) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    const struct {
        StringView line;
        SparksCompileStage stage;
        uint32 done;
        uint32 total;
    } cases[] = {
        {R"({"kind":"progress","stage":"load","done":0,"total":0})", SparksCompileStage::Load, 0,
         0},
        {R"({"kind":"progress","stage":"compile","done":2,"total":2})", SparksCompileStage::Compile,
         2, 2},
        {R"({"kind":"progress","stage":"issue","done":0,"total":1})", SparksCompileStage::Issue, 0,
         1},
        {R"({"kind":"progress","stage":"write","done":1,"total":3})", SparksCompileStage::Write, 1,
         3},
    };
    for (const auto& item : cases) {
        REQUIRE(output.Parse(item.line) == SparksCompileLineKind::Progress);
        CHECK(output.Progress().stage == item.stage);
        CHECK(output.Progress().done == item.done);
        CHECK(output.Progress().total == item.total);
    }
}

TEST(SparksCompileOutput_ResultsLogsAndVerdicts) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    output.BeginCompile();
    // result가 없으면 종료 코드로 판정한다.
    CHECK(output.CompileSucceeded(0));
    CHECK(!output.CompileSucceeded(1));
    CHECK(!output.RetireSucceeded(2));

    REQUIRE(output.Parse(IdsResult) == SparksCompileLineKind::Result);
    CHECK(output.ResultEvent().command == "ids");
    CHECK(output.ResultEvent().hasRetired);
    CHECK(output.ResultEvent().retired == 2);
    CHECK(output.SawIdsResult());
    CHECK(output.RetireSucceeded(2));
    CHECK(!output.RetireSucceeded(3));
    CHECK(!output.SawBuildResult());

    REQUIRE(output.Parse(BuildResult) == SparksCompileLineKind::Result);
    CHECK(output.ResultEvent().command == "build");
    CHECK(!output.ResultEvent().hasRetired);
    CHECK(output.SawBuildResult());
    CHECK(output.BuildDiagnostics() == 2);
    CHECK(output.BuildExit() == 1);
    // build result가 있으면 러너 종료 코드보다 그 exit다(은퇴만 실패한 러너는 1이다).
    CHECK(!output.CompileSucceeded(0));
    REQUIRE(output.Parse(CleanBuildResult) == SparksCompileLineKind::Result);
    CHECK(output.ResultEvent().exit == 0);
    CHECK(output.CompileSucceeded(1));
    // 진단 0이어도 exit 1이면 실패다(출력 폴더 잠금).
    REQUIRE(output.Parse(LockedBuildResult) == SparksCompileLineKind::Result);
    CHECK(output.BuildDiagnostics() == 0);
    CHECK(!output.CompileSucceeded(0));

    const struct {
        StringView line;
        SparksCompileLogLevel level;
    } logs[] = {
        {R"({"kind":"log","level":"info","message":"Sparks: wrote 3 of 3 modules"})",
         SparksCompileLogLevel::Info},
        {R"({"kind":"log","level":"warning","message":"careful"})", SparksCompileLogLevel::Warning},
        {R"({"kind":"log","level":"error","message":"first failure"})",
         SparksCompileLogLevel::Error},
        {R"({"kind":"log","level":"error","message":"second failure"})",
         SparksCompileLogLevel::Error},
    };
    for (const auto& item : logs) {
        REQUIRE(output.Parse(item.line) == SparksCompileLineKind::Log);
        CHECK(output.LogEvent().level == item.level);
    }

    CHECK(output.ErrorLogCount() == 2);
    CHECK(output.LastErrorLog() == "second failure");

    // BeginCompile이 요약을 비운다.
    output.BeginCompile();
    CHECK(!output.SawBuildResult());
    CHECK(!output.SawIdsResult());
    CHECK(output.ErrorLogCount() == 0);
    CHECK(output.LastErrorLog().IsEmpty());
}

TEST(SparksCompileOutput_UnparsedLinesKeepTheOriginal) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    output.BeginCompile();
    const StringView broken[] = {
        "Sparks: compile failed (exit 1)",
        "{\"kind\":\"log\",",
        "[1,2]",
        R"({"code":"S0101"})",
        R"({"kind":"mystery"})",
        R"({"kind":7})",
        R"({"kind":"diagnostic","code":"S0101","message":"no path"})",
        R"({"kind":"diagnostic","code":101,"path":"a.spark","message":"m"})",
        R"({"kind":"diagnostic","code":"S0101","path":"a.spark","message":"m","line":1,"column":2})",
        R"({"kind":"diagnostic","code":"S0101","path":"a.spark","message":"m","line":0,"column":1,"endLine":1,"endColumn":2})",
        R"({"kind":"diagnostic","code":"S1005","path":"a.json","message":"m","actions":[{"kind":"retireId"}]})",
        R"({"kind":"diagnostic","code":"S1005","path":"a.json","message":"m","actions":{"kind":"retireId"}})",
        R"({"kind":"progress","stage":"link","done":0,"total":0})",
        R"({"kind":"progress","stage":"load","done":-1,"total":0})",
        R"({"kind":"progress","stage":"load","done":0,"total":4294967296})",
        R"({"kind":"progress","stage":"load","done":1.5,"total":2})",
        R"({"kind":"result","diagnostics":0,"exit":0})",
        R"({"kind":"result","command":"build","diagnostics":0})",
        R"({"kind":"result","command":"ids","diagnostics":0,"exit":0,"retired":"two"})",
        R"({"kind":"log","level":"fatal","message":"m"})",
        R"({"kind":"log","level":"info"})",
    };
    uint32 count = 0;
    for (const StringView line : broken) {
        CHECK(output.Parse(line) == SparksCompileLineKind::Unparsed);
        ++count;
        CHECK(output.UnparsedCount() == count);
        CHECK(output.LastProblem() == line);
    }

    // 거부한 result는 요약에 들지 않는다.
    CHECK(!output.SawIdsResult());
    CHECK(!output.SawBuildResult());
    CHECK(output.ErrorLogCount() == 0);
    output.BeginCompile();
    CHECK(output.UnparsedCount() == 0);
    CHECK(output.LastProblem().IsEmpty());
}

// JSON 문서 할당 실패는 Unparsed이되 따로 센다(32.120절 N1).
TEST(SparksCompileOutput_OutOfMemoryIsCountedApart) {
    SystemAllocator system;
    test::NFailAllocator failing{system};
    SparksCompileOutput output(failing);
    output.BeginCompile();
    failing.FailFromAttempt(1);
    const SparksCompileLineKind kind = output.Parse(CleanBuildResult);
    failing.DisableFailure();
    CHECK(kind == SparksCompileLineKind::Unparsed);
    CHECK(output.OutOfMemoryCount() == 1);
    CHECK(output.UnparsedCount() == 1);
    CHECK(output.LastProblem() == CleanBuildResult);
    REQUIRE(output.Parse(CleanBuildResult) == SparksCompileLineKind::Result);
    CHECK(output.OutOfMemoryCount() == 1);
    REQUIRE(output.Parse("not json") == SparksCompileLineKind::Unparsed);
    CHECK(output.OutOfMemoryCount() == 1);
    output.BeginCompile();
    CHECK(output.OutOfMemoryCount() == 0);
}

TEST(SparksCompileOutput_LongTextIsCutAtCodePoint) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    StringBuilder<4096> line(allocator);
    REQUIRE(line.TryAppend(R"({"kind":"log","level":"error","message":")"));
    for (usize index = 0; index < LongMessageRepeats; ++index) {
        REQUIRE(line.TryAppend("가"));
    }

    REQUIRE(line.TryAppend("\"}"));
    REQUIRE(output.Parse(line.View()) == SparksCompileLineKind::Log);
    const StringView kept = output.LastErrorLog();
    CHECK(kept.ByteCount() <= SparksCompileOutput::ProblemTextBytes);
    CHECK(kept.ByteCount() % HangulBytes == 0);
    CHECK(kept.ByteCount() + HangulBytes > SparksCompileOutput::ProblemTextBytes);
    CHECK(kept.FindInvalidUtf8() == IndexNone);
}

TEST(SparksDiagnosticList_KeepsTheShownListWhileCompiling) {
    SystemAllocator allocator;
    SparksCompileOutput output(allocator);
    SparksDiagnosticList list(allocator);
    CHECK(list.Diagnostics().IsEmpty());
    CHECK(!list.IsCompiling());
    // compile 밖의 Add는 거부다.
    REQUIRE(output.Parse(FullDiagnostic) == SparksCompileLineKind::Diagnostic);
    CHECK(list.Add(output.Diagnostic()).Error() == ErrorCode::InvalidArgument);

    uint64 version = list.Version();
    list.BeginCompile();
    CHECK(list.IsCompiling());
    CHECK(list.Version() > version);
    REQUIRE(output.Parse(FullDiagnostic) == SparksCompileLineKind::Diagnostic);
    REQUIRE(list.Add(output.Diagnostic()));
    REQUIRE(output.Parse(BareDiagnostic) == SparksCompileLineKind::Diagnostic);
    REQUIRE(list.Add(output.Diagnostic()));
    CHECK(list.Diagnostics().IsEmpty());

    version = list.Version();
    list.Commit();
    CHECK(!list.IsCompiling());
    CHECK(list.Version() > version);
    REQUIRE(list.Diagnostics().Size() == 2);
    const SparksCompileDiagnosticView first = list.Diagnostics()[0].View();
    CHECK(first.code == "S1005");
    CHECK(first.retireEntry == "field:Game/Hero.Health");
    CHECK(first.span.endColumn == 20);
    CHECK(list.Diagnostics()[1].View().path == "C:/P/Pkg/lower.spark");
    CHECK(!list.IsIncomplete());

    // 취소한 compile은 앞 목록을 둔다.
    list.BeginCompile();
    REQUIRE(output.Parse(BareDiagnostic) == SparksCompileLineKind::Diagnostic);
    REQUIRE(list.Add(output.Diagnostic()));
    CHECK(list.Diagnostics().Size() == 2);
    version = list.Version();
    list.Abandon();
    CHECK(!list.IsCompiling());
    CHECK(list.Version() > version);
    CHECK(list.Diagnostics().Size() == 2);

    // 진단 없는 compile은 목록을 비운다.
    list.BeginCompile();
    list.Commit();
    CHECK(list.Diagnostics().IsEmpty());

    // compile 밖의 Commit·Abandon은 할 일이 없다.
    version = list.Version();
    list.Commit();
    list.Abandon();
    CHECK(list.Version() == version);
}

TEST(SparksDiagnosticList_AllocationFailureMarksIncomplete) {
    SystemAllocator system;
    test::NFailAllocator failing{system};
    SparksCompileOutput output(system);
    SparksDiagnosticList list(failing);
    list.BeginCompile();
    REQUIRE(output.Parse(FullDiagnostic) == SparksCompileLineKind::Diagnostic);
    failing.FailFromAttempt(1);
    auto added = list.Add(output.Diagnostic());
    failing.DisableFailure();
    REQUIRE(!added);
    CHECK(added.Error() == ErrorCode::OutOfMemory);
    REQUIRE(output.Parse(BareDiagnostic) == SparksCompileLineKind::Diagnostic);
    REQUIRE(list.Add(output.Diagnostic()));
    list.Commit();
    REQUIRE(list.Diagnostics().Size() == 1);
    CHECK(list.Diagnostics()[0].View().code == "S1108");
    CHECK(list.IsIncomplete());

    // 다음 compile은 표시를 새로 정한다.
    list.BeginCompile();
    list.Commit();
    CHECK(!list.IsIncomplete());

    // 해석하지 못한 줄·수 불일치는 MarkIncomplete로 표시한다(32.120절 S2). compile 밖은 할 일이
    // 없다.
    list.MarkIncomplete();
    list.BeginCompile();
    list.MarkIncomplete();
    list.Commit();
    CHECK(list.IsIncomplete());
    CHECK(list.Diagnostics().IsEmpty());
}

} // namespace sparks_compile_output_tests_file
