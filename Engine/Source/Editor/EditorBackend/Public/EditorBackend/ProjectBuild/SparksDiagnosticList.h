#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/ProjectBuild/SparksCompileOutput.h>

namespace rocks::editor {

// 목록이 쥐는 진단 하나다(SparksCompileDiagnosticView의 사본). 빈 글은 그 필드가 없다는 뜻이다.
struct SparksDiagnostic {
    explicit SparksDiagnostic(Allocator& allocator) noexcept
        : code(allocator), name(allocator), path(allocator), message(allocator),
          explanation(allocator), fix(allocator), retireEntry(allocator) {
    }

    // 사본의 view다(Copy·Output Log 글을 지을 때).
    SparksCompileDiagnosticView View() const noexcept {
        return SparksCompileDiagnosticView{.code = code.View(),
                                           .name = name.View(),
                                           .path = path.View(),
                                           .message = message.View(),
                                           .explanation = explanation.View(),
                                           .fix = fix.View(),
                                           .span = span,
                                           .retireEntry = retireEntry.View()};
    }

    String code;
    String name;
    String path;
    String message;
    String explanation;
    String fix;
    String retireEntry;
    SparksCompileSpan span;
};

// 마지막 Sparks compile의 진단 목록이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.119절 c1-D4 —
// Message Log `Sparks` listing의 모델, 수명은 셸). compile 동안은 앞 목록을 보이고 새 목록을 따로
// 모은다. 끝나면 Commit이 바꾼다. 취소했거나 build result 없이 실패한 compile(인자 오류·러너
// 예외·도구 충돌 — 32.115절 N4)은 Abandon으로 앞 목록을 둔다. 성공했는데 build result가
// 없으면(패키지 없음 — 러너가 도구를 돌지 않았다) 빈 목록을 Commit한다(32.121절 N1).
//
// 사용 예(셸 저장 compile):
//   list.BeginCompile();
//   ... 진단 줄마다: if (!list.Add(output.Diagnostic())) { /* 원인 로그 */ }
//   ... Unparsed 줄·build result 수 불일치: list.MarkIncomplete();
//   ... 끝: cancelled || (!output.SawBuildResult() && !succeeded) ? list.Abandon() : list.Commit();
//   ... 패널: if (list.Version() != seen) { /* 다시 그림 */ }
//
// 스레드: 한 스레드(셸 UI 스레드)에서 쓴다.
class ROCKS_EDITORBACKEND_API SparksDiagnosticList final {
public:
    explicit SparksDiagnosticList(Allocator& allocator) noexcept;

    SparksDiagnosticList(const SparksDiagnosticList&) = delete;
    SparksDiagnosticList& operator=(const SparksDiagnosticList&) = delete;

    // compile이 시작했다: compiling을 세우고 새 목록을 비운다. 보이는 목록은 그대로다.
    void BeginCompile() noexcept;

    // 진단 하나를 새 목록에 더한다. 오류: BeginCompile 밖이면 InvalidArgument, 할당이 실패하면
    // OutOfMemory이고 새 목록은 incomplete다(그 진단은 빠진다).
    Result<void> Add(const SparksCompileDiagnosticView& diagnostic) noexcept;

    // 새 목록에서 진단이 빠졌다(해석하지 못한 줄, result 수 불일치 — 32.120절 S2). BeginCompile
    // 밖이면 할 일이 없다.
    void MarkIncomplete() noexcept;

    // 새 목록이 보이는 목록이 된다(compiling을 내린다). BeginCompile 밖이면 할 일이 없다.
    void Commit() noexcept;

    // 새 목록을 버리고 앞 목록을 둔다(취소한 compile — compiling을 내린다).
    void Abandon() noexcept;

    // 보이는 목록이다.
    Span<const SparksDiagnostic> Diagnostics() const noexcept {
        return shown_.View();
    }

    // compile이 도는지다(패널의 "compiling" 표시).
    bool IsCompiling() const noexcept {
        return compiling_;
    }

    // 보이는 목록에서 빠진 진단이 있었는지다(할당 실패·MarkIncomplete).
    bool IsIncomplete() const noexcept {
        return shownIncomplete_;
    }

    // 보이는 목록·compiling·incomplete가 바뀔 때마다 오른다.
    uint64 Version() const noexcept {
        return version_;
    }

private:
    Allocator& allocator_;
    Array<SparksDiagnostic> shown_;
    Array<SparksDiagnostic> pending_;
    bool compiling_ = false;
    bool shownIncomplete_ = false;
    bool pendingIncomplete_ = false;
    uint64 version_ = 0;
};

} // namespace rocks::editor
