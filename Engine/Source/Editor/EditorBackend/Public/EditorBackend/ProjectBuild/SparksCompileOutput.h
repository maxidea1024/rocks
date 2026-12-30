#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 구조 출력 줄 하나의 종류다(32.119절 c1-D3).
enum class SparksCompileLineKind : uint8 {
    // 진단 하나(`kind: "diagnostic"`)다.
    Diagnostic,
    // 단계 진행(`progress`)이다.
    Progress,
    // 명령 결과(`result` — `build`·`ids`)다.
    Result,
    // 러너 줄(`log`)이다.
    Log,
    // 해석할 수 없는 줄이다(원문 그대로 — 소비자는 Error로 남긴다).
    Unparsed,
};

// progress 단계다(SparksTools f4-D1).
enum class SparksCompileStage : uint8 {
    Load,
    Compile,
    Issue,
    Write,
};

// log 줄의 수준이다.
enum class SparksCompileLogLevel : uint8 {
    Info,
    Warning,
    Error,
};

// 진단 범위다(1부터, 열은 Unicode code point). HasSpan이 거짓이면 파일 전체 진단이다.
struct SparksCompileSpan {
    uint32 line = 0;
    uint32 column = 0;
    uint32 endLine = 0;
    uint32 endColumn = 0;

    bool HasSpan() const noexcept {
        return line != 0;
    }
};

// 진단 사건이다. 글은 view이고 다음 SparksCompileOutput::Parse까지 유효하다. explanation·fix·
// retireEntry는 없으면 빈 값이다. retireEntry는 `retireId` 빠른 수정의 `<kind>:<manifest 키>`다.
struct SparksCompileDiagnosticView {
    StringView code;
    StringView name;
    StringView path;
    StringView message;
    StringView explanation;
    StringView fix;
    SparksCompileSpan span;
    StringView retireEntry;
};

// progress 사건이다(total 0은 모름).
struct SparksCompileProgress {
    SparksCompileStage stage = SparksCompileStage::Load;
    uint32 done = 0;
    uint32 total = 0;
};

// result 사건이다. exit는 그 명령의 종료 코드다(32.120절 M1). retired는 `ids` result에만
// 있다(hasRetired).
struct SparksCompileResultView {
    StringView command;
    uint32 diagnostics = 0;
    uint32 exit = 0;
    uint32 retired = 0;
    bool hasRetired = false;
};

// log 사건이다.
struct SparksCompileLogView {
    SparksCompileLogLevel level = SparksCompileLogLevel::Info;
    StringView message;
};

// Sparks compile 구조 출력(`rocks sparks --format json` — JSON Lines) 파서다
// (Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.119절 c1-D3). 줄 하나씩 Parse하고, 종류에 맞는
// 사건 접근자로 읽는다. 한 compile 동안 요약(build·ids result, error log, 마지막 문제 줄)을 모은다.
// 할당은 JSON 문서뿐이다(allocator).
//
// 사용 예(셸 저장 compile listener):
//   output.BeginCompile();
//   ... 줄마다:
//   switch (output.Parse(line)) {
//   case SparksCompileLineKind::Diagnostic: list.Add(output.Diagnostic()); break;
//   case SparksCompileLineKind::Unparsed: Log::Error(LogSparksSave, "{Line}", line); break;
//   ...
//   }
//   ... 끝나면: output.CompileSucceeded(rebuild.ExitCode())
//
// 스레드: 한 스레드에서 쓴다.
class ROCKS_EDITORBACKEND_API SparksCompileOutput final {
public:
    // LastProblem·LastErrorLog 글의 byte 상한이다(넘으면 code point 경계에서 자른다).
    static constexpr usize ProblemTextBytes = 512;

    explicit SparksCompileOutput(Allocator& allocator) noexcept;

    SparksCompileOutput(const SparksCompileOutput&) = delete;
    SparksCompileOutput& operator=(const SparksCompileOutput&) = delete;

    // 요약을 비운다(compile 시작 때).
    void BeginCompile() noexcept;

    // 줄 하나(줄 끝 없음)를 해석하고 요약에 더한다. 앞 사건의 view는 무효가 된다.
    SparksCompileLineKind Parse(StringView line) noexcept;

    // 마지막 Parse의 사건이다(그 종류일 때만 뜻이 있다).
    const SparksCompileDiagnosticView& Diagnostic() const noexcept {
        return diagnostic_;
    }

    const SparksCompileProgress& Progress() const noexcept {
        return progress_;
    }

    const SparksCompileResultView& ResultEvent() const noexcept {
        return result_;
    }

    const SparksCompileLogView& LogEvent() const noexcept {
        return log_;
    }

    // build result를 보았는지와 그 진단 수·종료 코드다.
    bool SawBuildResult() const noexcept {
        return sawBuild_;
    }

    uint32 BuildDiagnostics() const noexcept {
        return buildDiagnostics_;
    }

    uint32 BuildExit() const noexcept {
        return buildExit_;
    }

    // ids result를 보았는지와 그 retired다.
    bool SawIdsResult() const noexcept {
        return sawIds_;
    }

    uint32 Retired() const noexcept {
        return retired_;
    }

    // 이 compile의 error log 수와 마지막 error log 글이다.
    uint32 ErrorLogCount() const noexcept {
        return errorLogs_;
    }

    StringView LastErrorLog() const noexcept {
        return StringView(lastError_, lastErrorBytes_);
    }

    // 이 compile의 Unparsed 줄 수와 마지막 원문이다(실패 알림의 원인).
    uint32 UnparsedCount() const noexcept {
        return unparsed_;
    }

    StringView LastProblem() const noexcept {
        return StringView(lastProblem_, lastProblemBytes_);
    }

    // Unparsed 가운데 JSON 문서 할당 실패로 읽지 못한 줄 수다(32.120절 N1 — 형식 오류와 가른다).
    uint32 OutOfMemoryCount() const noexcept {
        return outOfMemory_;
    }

    // compile 판정이다: build result가 있으면 그 exit가 0인지(진단 없는 본문 실패 — 출력 폴더
    // 잠금 — 를 가른다, 32.120절 M1), 없으면 러너 종료 코드가 0인지다.
    bool CompileSucceeded(uint32 exitCode) const noexcept {
        return sawBuild_ ? buildExit_ == 0 : exitCode == 0;
    }

    // 은퇴 판정이다: ids result의 retired가 요청 수와 같은지다(러너 b-D4).
    bool RetireSucceeded(usize requested) const noexcept {
        return sawIds_ && retired_ == requested;
    }

private:
    SparksCompileLineKind ParseObject(JsonValue root) noexcept;
    SparksCompileLineKind Unparsed(StringView line) noexcept;

    JsonDocument document_;
    SparksCompileDiagnosticView diagnostic_{};
    SparksCompileProgress progress_{};
    SparksCompileResultView result_{};
    SparksCompileLogView log_{};
    bool sawBuild_ = false;
    bool sawIds_ = false;
    uint32 buildDiagnostics_ = 0;
    uint32 buildExit_ = 0;
    uint32 retired_ = 0;
    uint32 errorLogs_ = 0;
    uint32 unparsed_ = 0;
    uint32 outOfMemory_ = 0;
    char lastError_[ProblemTextBytes]{};
    usize lastErrorBytes_ = 0;
    char lastProblem_[ProblemTextBytes]{};
    usize lastProblemBytes_ = 0;
};

// 진단 한 줄 글을 덧붙인다(SparksTools 글 출력과 같은 모양): `path:line:column: error CODE:
// message`, 범위가 없으면 `path: error CODE: message`다. Output Log 줄과 Message Log Copy가 쓴다.
// 등급은 `error` 고정이다 — 지금 Sparks 진단은 모두 오류이고 JSON에 severity가 없다(경고가 생기면
// f4-D1과 이 함수가 함께 바뀐다, 32.120절 N2).
// 실패는 builder 계약대로다(FixedStringBuilder는 잘라 담고 성공한다).
ROCKS_EDITORBACKEND_API Result<void>
AppendSparksDiagnosticText(StringBuilderBase& builder,
                           const SparksCompileDiagnosticView& diagnostic) noexcept;

} // namespace rocks::editor
