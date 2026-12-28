#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildState.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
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
// 밖에서 OnSessionStarted·ReloadGame을 부르고, 셸 Tick에서 Flush를 부른다.
//
// 플레이어가 여럿이면 게임마다 반영하고 알림은 하나만 띄운다(Docs/Design/RocksStrata 57.4절 9):
// 하나라도 실패하면 실패, 하나라도 재시작이 필요하면 재시작, 그 밖에는 적용한 것을 더한 요약이다.
//
// 사용 예(ShellTryout):
//   ShellSparksReload reload(allocator, &NotifyFunction, this);
//   reload.OnSessionStarted(0, session, scripts);      // 게임마다, 시작 뒤(lane 안)
//   if (reload.OnCompileFinished(save.LastResult())) { // compile 수가 늘면
//       reload.ReloadGame(0, session);                 // 게임마다(lane 안)
//   }
//   reload.Flush();                                    // 셸 Tick
//   reload.OnSessionEnded();                           // 모두 끝났을 때(남은 결과 알림)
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

    // player번 게임이 시작했다(c-D3). 번호는 0–TryoutMaxPlayers-1이다. scripts면 ScriptGame
    // session에 reload 관찰자를 건다(찾지 못하면 Warning — 적용 결과를 알리지 못한다).
    void OnSessionStarted(int32 player, TryoutSession& session, bool scripts) noexcept;

    // 게임이 모두 끝나 세션을 놓는다: 칸에 남은 적용 결과를 알리고(같은 Step에서 끝난 세션
    // — 32.101절 N1) 칸· 스크립트 여부를 비운다. 재시작 알림(Unsupported)은 띄우지 않는다 — 세션이
    // 끝났고 다음 Play가 새 목록을 읽는다(32.102절 리뷰 nit).
    void OnSessionEnded() noexcept;

    // 저장 compile 하나가 끝났다(c-D2). 실패는 바로 알린다. 참이면 게임마다 ReloadGame을 부른다.
    // 앞 compile의 남은 결과는 여기서 먼저 알린다.
    [[nodiscard]] bool OnCompileFinished(ProjectRebuildState result) noexcept;

    // 새 프로그램을 그 게임에 반영하게 한다. Running이 아니면 할 일이 없다. 바로 알 수 있는
    // 결과(재시작 필요, 읽기 실패)와 다음 게임 프레임 끝의 적용 결과는 그 게임의 칸에 들어가고
    // Flush가 알린다.
    void ReloadGame(int32 player, TryoutSession& session) noexcept;

    // 게임들의 칸에 든 결과를 알림 하나로 알린다(셸 Tick — c-D3). 바뀐 모듈이 없는 적용은 알림 없이
    // Info 한 줄이다(32.101절 N4).
    void Flush() noexcept;

    // 적용 결과를 그 게임의 한 칸에 넣는다(마지막 결과가 이긴다). 관찰자가 부르고 시험이 직접
    // 부른다.
    void NoteReload(int32 player, const ScriptSessionReload& result) noexcept;

    // 칸에 알릴 결과가 있는지다(시험).
    bool HasPendingResult() const noexcept;

private:
    // 한 게임의 결과다. 뒤의 것이 앞의 것을 이긴다(알림 하나로 줄일 때).
    enum class Outcome : uint8 {
        None,
        Reloaded,
        // 다시 시작해야 새 프로그램이 돈다.
        Restart,
        // 프로그램을 적용하지 못했다. 앞 프로그램이 돈다.
        Rejected,
        // 프로그램을 읽지 못했다.
        Failed
    };

    // 게임 하나의 칸이다. ScriptSession의 관찰자가 가리키므로 자리를 옮기지 않는다.
    struct Game {
        ShellSparksReload* owner = nullptr;
        Outcome outcome = Outcome::None;
        ScriptReloadReport report{};
        // 부제다. 쥐지 못하면 비어 있다.
        Optional<String> reason{};
        // 그 게임이 스크립트로 시작했는지다.
        bool scripts = false;
    };

    // ScriptSession::SetReloadObserver의 함수다. context는 Game이다.
    static void ObserveReload(void* context, const ScriptSessionReload& result) noexcept;
    void NoteReload(Game& game, const ScriptSessionReload& result) noexcept;
    void Note(Game& game, Outcome outcome, StringView reason) noexcept;
    void Notify(const TextLiteral& text, StringView detail, bool failure,
                bool restart) const noexcept;

    Allocator& allocator_;
    NotifyFunction notify_ = nullptr;
    void* notifyState_ = nullptr;
    Game games_[TryoutMaxPlayers]{};
};

} // namespace rocks::editor
