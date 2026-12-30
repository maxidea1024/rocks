#pragma once

#include "TryoutPlayer.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>

namespace rocks::editor {

struct ShellTryoutSession;

// 플레이어 여럿을 함께 시작하는 방법이다.
struct TryoutPlayersStart {
    // 첫 플레이어의 방법이다. 나머지는 이것을 따르되 늘 새 창에서 시작한다. sessionId와
    // windowTitle은 TryoutPlayers가 채운다.
    TryoutPlayerStart first{};
    // 새 창을 더할 집합이다. null이면 둘째 플레이어부터 화면 없이 돈다(시험).
    ui::UiWindowSet* windows = nullptr;
    // 플레이어 수다(1–TryoutMaxPlayers로 맞춘다).
    int32 count = 1;
    // 플레이어의 새 창 제목이다. 번호는 0부터다.
    Delegate<Text(int32 index)> title{};
};

// Tryout에서 함께 도는 플레이어들이다(Docs/Design/RocksStrata 57.4절 STD383). 첫 플레이어가 주
// 플레이어다. 조종 놓기, Simulate, 마우스 안내 글, Sparks 디버거는 주 플레이어만 한다(STD386).
// 시작과 끝, 멈춤은 모두 함께 한다. 하나가 끝나면 모두 끝난다.
//
// 사용 예(ShellTryout):
//   if (auto started = players.Start(Move(start), Move(body)); !started) { ... }
//   ... 셸 프레임마다:
//   players.LeaveEndingGames();
//   activity.ticking = true;  players.Step();  activity.ticking = false;
//   players.FollowWorlds();
//
// 플레이어 객체는 한 번 만들면 이 객체가 끝날 때까지 남는다. 닫는 중인 창이 세션보다 오래 살고,
// 새 창의 자리를 번호로 기억하기 때문이다. 자리는 저장하지 않는다.
//
// 수명: 부수기 전에 Finish로 끝낸다. UI 스레드 전용이다.
class TryoutPlayers final {
public:
    TryoutPlayers(Allocator& allocator, const TryoutPlayerServices& services) noexcept;
    ~TryoutPlayers() noexcept;

    TryoutPlayers(const TryoutPlayers&) = delete;
    TryoutPlayers& operator=(const TryoutPlayers&) = delete;

    // 모두 시작한다. 셸 프레임 경계에서 부른다. 하나가 실패하면 앞에 시작한 것에 끝내기를
    // 요청하고 그 오류를 돌려준다. 이어지는 Step이 끝낸다. 오류: 앞 게임이 남음 Busy, 플레이어를
    // 만들지 못함 OutOfMemory, 그 밖은 TryoutPlayer::Start의 오류다.
    Result<void> Start(TryoutPlayersStart&& start, TryoutLevelBody&& body) noexcept;

    void RequestStop() noexcept;

    // 게임 하나가 끝나면 나머지에도 끝내기를 요청하고, 끝나는 World를 편집 화면이 놓게 한다. 게임
    // 프레임 밖에서, Step 바로 앞에 부른다.
    void LeaveEndingGames() noexcept;

    // 플레이어 차례대로 게임 프레임을 하나씩 돈다. activity.ticking을 켠 동안 부른다.
    void Step() noexcept;

    // 그 자리에서 모두 끝낸다(게임 프레임 밖).
    void Finish() noexcept;

    // 모든 게임을 멈추거나 이어 간다. 이어 가면 주 플레이어의 화면이 키보드를 받는다.
    void SetPaused(bool paused) noexcept;
    // 멈춘 게임마다 정확히 한 tick을 돌게 한다.
    void AdvanceFrame() noexcept;

    void FollowWorlds() noexcept;

    // ShellTryoutHost::RunInEverySession이다. 부른 순서는 플레이어 차례다.
    Result<void>
    RunInEverySession(const Delegate<void(Engine&, const ShellTryoutSession&)>& run) noexcept;

    // 하나라도 세션이 있는지다.
    bool HasSession() const noexcept;
    // 하나라도 도는지다.
    bool IsRunning() const noexcept;
    // 도는 게임이 모두 멈춰 있는지다.
    bool IsPaused() const noexcept;
    // 하나라도 그 확장을 쓰는지다.
    bool UsesExtension(uint64 extension) const noexcept;

    // 키보드와 마우스를 쥔 게임이 에디터에 돌려준다.
    void ReleaseInput() noexcept;
    // 스크립트가 디버거에 멈췄다. 모든 게임 화면의 입력을 멈춘다(셸 프레임이 돌지 않는다).
    void SetSuspended(bool suspended) noexcept;

    void DrawUi(ui::UiWindow& window, ui::UiDrawBuffer& buffer, uint64 fontRevision) noexcept;
    void NoteTexturesUploaded(uint64 beforeUpload) noexcept;

    // window를 연 플레이어다(없으면 null).
    TryoutPlayer* FindByWindow(const ui::UiWindow& window) noexcept;
    // 남은 창을 모두 바로 뺀다(창 집합을 떼기 전).
    void DetachWindows() noexcept;

    TryoutPlayer& Primary() noexcept {
        return primary_;
    }

    const TryoutPlayer& Primary() const noexcept {
        return primary_;
    }

    // 이번에 시작한 플레이어 수다. 모두 끝난 뒤에도 다음 시작까지 그대로다.
    int32 Count() const noexcept {
        return count_;
    }

    // index는 0–Count()-1이다. 0이 주 플레이어다.
    TryoutPlayer& At(int32 index) noexcept {
        return index == 0 ? primary_ : *others_[static_cast<usize>(index - 1)];
    }

    const TryoutPlayer& At(int32 index) const noexcept {
        return index == 0 ? primary_ : *others_[static_cast<usize>(index - 1)];
    }

private:
    // others_를 count - 1개까지 늘린다.
    Result<void> Reserve(int32 count) noexcept;
    TryoutPlayerStart StartOf(const TryoutPlayersStart& start, int32 index,
                              const Optional<TryoutWindowPlacement>& previous) noexcept;
    // 게임패드를 받을 게임을 정한다(57.4절 7 — UE UGameViewportClient의 GetNextPIEViewport). 설정을
    // 켰으면 초점이 있는 게임의 다음 게임이다(조종을 놓은 게임은 건너뛴다). 그 밖에는 초점이 있는
    // 게임이다.
    void RouteGamepads() noexcept;
    // 새 창을 모두 보인 다음 마지막 플레이어의 창을 앞으로 가져오고, Game Gets Mouse Control이면 그
    // 게임에 키보드를 준다(UE GiveFocusToLastClientPIEViewport).
    void ActivateLast() noexcept;

    Allocator& allocator_;
    TryoutPlayerServices services_;
    TryoutPlayer primary_;
    // 둘째 플레이어부터다.
    Array<UniquePtr<TryoutPlayer>> others_;
    // 둘째 플레이어부터의 새 창을 사용자가 옮겨 놓은 자리다(플레이어 번호로 센다). 옮기지 않은 창은
    // 다음에도 앞 창 옆에 놓는다.
    Optional<IntVec2> positions_[TryoutMaxPlayers]{};
    int32 count_ = 0;
    uint32 nextSessionId_ = 1;
    // 게임패드를 다음 게임에 준다(TryoutPlaySettings::routeGamepadToSecondPlayer).
    bool routesGamepads_ = false;
    // 마지막 플레이어의 창을 앞으로 가져올 집합이다. 다 했거나 할 일이 없으면 null이다.
    ui::UiWindowSet* activating_ = nullptr;
    // 그 창을 이미 앞으로 가져왔다. 초점은 다음 프레임에 준다.
    bool raisedLast_ = false;
    bool focusesLast_ = false;
};

} // namespace rocks::editor
