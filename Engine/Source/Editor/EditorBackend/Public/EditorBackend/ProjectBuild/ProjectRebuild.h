#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildListener.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildRequest.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildState.h>

namespace rocks::editor {

// 프로젝트 Editor 타깃에 SDK 빌드 도구 명령 하나를 돌린다(Docs/Design/RocksStrata 30.4절 7 ST7d2
// — STD124, Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2). 인자는 `<game|sparks> --sdk
// <SDK> --project <폴더> --target <이름>Editor --configuration <구성>`이다(request.command). 새
// 프로젝트 만들기는 `new-project`다(ProjectToolCommand::NewProject). 셸
// Tick이 Pump를 불러 출력을 줄로 나눠 listener와 로그(request.log — 기본 LogProjectBuild)로
// 보내고, 끝나면 OnFinished다. 어느 호출도 기다리지 않는다. 할당하지 않는다(고정 칸). 다시 빌드와
// 저장 compile은 각자 객체(자기 process·listener)를 쓴다.
//
// 스레드: 한 스레드(셸 UI 스레드)에서만 쓴다. process는 이 객체보다 오래 산다.
//
// 크기: 고정 칸이라 약 120 KiB다(줄 칸 64 KiB·마지막 줄 고리 32 KiB·인자 글). 힙이나 셸 멤버로
// 둔다 — 작은 스택의 worker 함수 지역으로 두지 않는다(ScriptRuntime 32.121절 N3).
//
// 사용 예(셸):
//   PlatformProjectBuildProcess process;
//   ProjectRebuild rebuild(process);
//   if (auto started = rebuild.Start(request); !started) {
//       // rebuild.FailureText()를 보인다
//   }
//   // 매 Tick: rebuild.Pump(listener);
class ROCKS_EDITORBACKEND_API ProjectRebuild final {
public:
    // 출력 한 줄의 byte 상한(넘으면 잘라 보낸다 — 구조 출력은 MaxStructuredLineBytes, 32.120절
    // S1)과 결과에 남기는 마지막 줄 수다. 마지막 줄 고리는 줄마다 앞 MaxLineBytes만 담는다.
    static constexpr usize MaxLineBytes = 4096;
    static constexpr usize MaxStructuredLineBytes = 64 * 1024;
    static constexpr usize LastLineCapacity = 8;
    // `game`·`sparks`가 늘 넘기는 인자 수(정상 취소 신호 `--cancel-signal stdin` 포함 — 32.122절
    // M1)와, 구조 출력(`--format json`)·은퇴(`--retire-ids <목록>`) 쌍 둘을 더한 인자 칸
    // 수다(32.119절 c1-D1). `new-project`(13개)와 `projectfiles`(7개)도 이 칸에 든다.
    static constexpr usize CommandArgumentCount = 11;
    static constexpr usize OptionalArgumentCount = 4;
    static constexpr usize ArgumentCapacity = CommandArgumentCount + OptionalArgumentCount;
    // 인자 글 저장소 크기다(경로 넷과 은퇴 항목 상한만큼).
    static constexpr usize ArgumentTextBytes =
        4 * 4096 + MaxRetireIdsPerCompile * (MaxRetireIdBytes + 1);
    // 한 Pump가 읽는 byte 상한이다(빠르게 쏟는 도구가 UI 스레드를 붙잡지 않게 — 남은 것은 다음
    // Pump).
    static constexpr usize MaxReadBytesPerPump = 64 * 1024;
    static constexpr usize FailureTextBytes = 512;
    // WaitToFinish가 한 번에 기다리는 시간이다(그 사이마다 출력을 읽는다).
    static constexpr uint32 WaitSliceMilliseconds = 50;

    explicit ProjectRebuild(ProjectBuildProcess& process) noexcept;

    ProjectRebuild(const ProjectRebuild&) = delete;
    ProjectRebuild& operator=(const ProjectRebuild&) = delete;

    // 빌드를 시작한다. 결과·마지막 줄을 비우고 Running이 된다. 오류: 이미 Running이면 Busy
    // (상태 그대로), 입력이 비었거나 은퇴 항목이 틀리면(빈 항목·쉼표·`:` 없음·Game 명령)
    // InvalidArgument, 인자가 칸보다 길거나 은퇴 항목이 상한(MaxRetireIdsPerCompile
    // 개·MaxRetireIdBytes byte)을 넘으면 CapacityExceeded(둘 다 상태 그대로), 도구를 시작하지
    // 못하면 그 원인(FileErrorCode — 상태 Failed, FailureText에 경로와 OS 원인).
    Result<void> Start(const ProjectRebuildRequest& request) noexcept;

    // Running이면 끝났는지 먼저 보고, 읽을 수 있는 출력을 MaxReadBytesPerPump까지 읽어 줄마다
    // listener.OnOutputLine과 로그(Info — 구조 출력이면 로그 없음)를 보낸다(잘못된 UTF-8 byte는
    // '?'로 바꾼다). 끝남을 이 호출 앞에서 보았고 출력을 다 읽었으면(끝난 자식의 출력은 이미 pipe에
    // 있다) 남은 조각을 한 줄로 보내고 상태를 정한 뒤 listener.OnFinished다. 출력을 읽지 못하면(OS
    // 오류) 도구를 끝내고 Failed로 간다. Running이 아니면 할 일이 없다.
    void Pump(ProjectRebuildListener& listener) noexcept;

    // Running이면 러너에 정상 취소를 알린다(입력 닫기 — 32.122절 M1). 도구를 죽이지 않으므로 러너가
    // 끝날 때까지 Running이고, 끝나면 Pump가 남은 출력과 OnFinished를 보낸다. 끝은 Cancelled이고,
    // 러너가 일을 마친 뒤 신호를 봐 종료 0이면 Succeeded다(완료가 늦은 취소를 이긴다 — 32.123절
    // N1). 두 번째 호출은 할 일이 없다.
    void Cancel() noexcept;

    // Running인 동안 Pump와 WaitSliceMilliseconds 기다림을 되풀이한다(최대 maxMilliseconds —
    // 조각 수로 센다, 시계를 보지 않는다). 조각마다 출력을 읽으므로 pipe가 차서 자식이 멈추지
    // 않는다. 끝나면 OnFinished까지 보낸다. 그래도 돌면 Running 그대로 돌아온다. 셸이 닫힐 때
    // 쓴다(UI 스레드를 막는다).
    void WaitToFinish(ProjectRebuildListener& listener, uint32 maxMilliseconds) noexcept;

    // Cancel을 받은 실행인지다(남은 줄을 취소한 실행의 것으로 다룬다).
    bool CancelRequested() const noexcept {
        return cancelRequested_;
    }

    ProjectRebuildState State() const noexcept {
        return state_;
    }

    // 마지막 Start의 명령이다(Start 전에는 Game).
    ProjectToolCommand Command() const noexcept {
        return command_;
    }

    // 마지막 Start가 넘긴 인자다(Start 전에는 비었다). 시험·로그용이다.
    usize ArgumentCountUsed() const noexcept {
        return argumentCount_;
    }

    StringView Argument(usize index) const noexcept;

    // 끝난 도구의 종료 코드다(Succeeded·Failed 중 스스로 끝난 경우, 아니면 0).
    uint32 ExitCode() const noexcept {
        return exitCode_;
    }

    // 마지막 출력 줄(오래된 것부터, 최대 LastLineCapacity)이다.
    usize LastLineCount() const noexcept {
        return lastLineCount_;
    }

    StringView LastLine(usize index) const noexcept;

    // Failed의 까닭(영어 한 문장)이다. 아니면 빈 값이다.
    StringView FailureText() const noexcept {
        return StringView(failure_, failureBytes_);
    }

private:
    // 읽을 수 있는 출력을 읽어 줄로 보낸다. 더 읽을 것이 없으면(NoProgress·EndOfFile) true다.
    bool ReadAvailable(ProjectRebuildListener& listener) noexcept;
    void AppendByte(ProjectRebuildListener& listener, char value) noexcept;
    void EmitLine(ProjectRebuildListener& listener) noexcept;
    void Finish(ProjectRebuildListener& listener) noexcept;
    void SetFailure(StringView text) noexcept;

    ProjectBuildProcess& process_;
    ProjectRebuildState state_ = ProjectRebuildState::Idle;
    ProjectToolCommand command_ = ProjectToolCommand::Game;
    const LogCategory* log_ = nullptr;
    bool structured_ = false;
    // 이번 실행의 줄 상한이다(MaxLineBytes 또는 MaxStructuredLineBytes).
    usize lineLimit_ = MaxLineBytes;
    bool cancelRequested_ = false;
    bool readFailed_ = false;
    ProjectBuildExit exit_{};
    uint32 exitCode_ = 0;
    // 인자 저장소(Start가 채움)와 그 view다.
    char argumentText_[ArgumentTextBytes]{};
    usize argumentStarts_[ArgumentCapacity]{};
    usize argumentBytes_[ArgumentCapacity]{};
    usize argumentCount_ = 0;
    // 줄 조각(끝 LF를 아직 못 본 것)과 잘림 표시다.
    char line_[MaxStructuredLineBytes]{};
    usize lineBytes_ = 0;
    bool lineTruncated_ = false;
    bool pendingCarriageReturn_ = false;
    // 마지막 줄 고리다.
    char lastLines_[LastLineCapacity][MaxLineBytes]{};
    usize lastLineBytes_[LastLineCapacity]{};
    usize lastLineStart_ = 0;
    usize lastLineCount_ = 0;
    char failure_[FailureTextBytes]{};
    usize failureBytes_ = 0;
};

} // namespace rocks::editor
