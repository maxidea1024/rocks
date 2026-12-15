#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildState.h>
#include <ScriptRuntime/ScriptRuntime.h>

namespace rocks {

struct ScriptSessionReload;
class TextLiteral;

} // namespace rocks

namespace rocks::editor {

class TryoutSession;

// 셸 Sparks 반영 알림 하나다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.98절 c-D1). text는 정적
// Loc 문구, detail은 부제(실행 메시지 — 알림 함수 호출 동안만 유효)다.
struct SparksReloadNotice {
    const TextLiteral* text = nullptr;
    StringView detail;
    // 실패 표시(아이콘·Show Log)다.
    bool failure = false;
    // "Restart Tryout" 단추를 단다(사람이 닫을 때까지 남는다 — c-D4).
    bool restart = false;
};

// Sparks 저장 compile 결과를 Tryout에 반영하고 결과를 알리는 셸 판단이다(Docs/Design/
// ScriptRuntime/35-EI6f.ko.md 32.93절 f-D4·f-D5, 32.98절 c-D2·c-D3 — UE가 Blueprint 컴파일 뒤
// PIE 인스턴스를 재인스턴스하고 결과를 알리는 자리). ShellTryout이 Tryout 설정 lane 안·RunFrame
// 밖에서 OnSessionStarted·OnCompileFinished를 부르고, 셸 Tick에서 Flush를 부른다.
//
// 사용 예(ShellTryout):
//   ShellSparksReload reload(allocator, &NotifyFunction, this);
//   reload.OnSessionStarted(session, sparks.Scripts());     // 세션 시작 뒤(lane 안)
//   reload.OnCompileFinished(save.LastResult(), &session);  // compile 수가 늘면(lane 안)
//   reload.Flush();                                         // 셸 Tick
//   reload.OnSessionEnded();                                // 세션을 놓을 때(남은 결과 알림)
//
// 수명: 알림 상태는 이 객체보다 오래 산다. 세션 ScriptSession에 건 관찰자는 이 객체를 가리키므로
// 이 객체는 세션 Engine보다 오래 산다. UI 스레드 전용이다(관찰자는 같은 스레드의 Tryout 프레임
// 끝에서 불린다).
class ShellSparksReload final {
public:
    using NotifyFunction = void (*)(const SparksReloadNotice& notice, void* state) noexcept;

    ShellSparksReload(Allocator& allocator, NotifyFunction notify, void* notifyState) noexcept;

    ShellSparksReload(const ShellSparksReload&) = delete;
    ShellSparksReload& operator=(const ShellSparksReload&) = delete;

    // 세션 시작이 성공했다(c-D3). scripts면 ScriptGame session에 reload 관찰자를 건다(찾지 못하면
    // Warning — 적용 결과를 알리지 못한다).
    void OnSessionStarted(TryoutSession& session, bool scripts) noexcept;

    // 세션을 놓는다: 칸에 남은 적용 결과를 알리고(같은 Step에서 끝난 세션 — 32.101절 N1) 칸·
    // 스크립트 여부를 비운다. 재시작 알림(Unsupported)은 띄우지 않는다 — 세션이 끝났고 다음
    // Play가 새 목록을 읽는다(32.102절 리뷰 nit).
    void OnSessionEnded() noexcept;

    // 저장 compile 하나가 끝났다(c-D2). session은 셸의 Tryout 세션이다(없으면 null — Running이
    // 아니면 할 일이 없다).
    void OnCompileFinished(ProjectRebuildState result, TryoutSession* session) noexcept;

    // 칸에 든 적용 결과를 알린다(셸 Tick — c-D3). 바뀐 모듈이 없는 적용은 알림 없이 Info 한
    // 줄이다(32.101절 N4).
    void Flush() noexcept;

    // 적용 결과 관찰자다(ScriptSession::SetReloadObserver — context는 이 객체). 결과를 한 칸에만
    // 넣는다(마지막 결과가 이긴다). 시험이 직접 부른다.
    static void ObserveReload(void* context, const ScriptSessionReload& result) noexcept;

    // 칸에 알릴 결과가 있는지다(시험).
    bool HasPendingResult() const noexcept {
        return pending_;
    }

private:
    void Notify(const TextLiteral& text, StringView detail, bool failure,
                bool restart) const noexcept;

    Allocator& allocator_;
    NotifyFunction notify_ = nullptr;
    void* notifyState_ = nullptr;
    // 지금 세션이 스크립트로 시작했는지다.
    bool sessionScripts_ = false;
    // 한 칸 적용 결과다(오류·요약·원인 사본).
    bool pending_ = false;
    ErrorCode pendingError_ = ErrorCode::None;
    ScriptReloadReport pendingReport_{};
    String pendingReason_;
};

} // namespace rocks::editor
