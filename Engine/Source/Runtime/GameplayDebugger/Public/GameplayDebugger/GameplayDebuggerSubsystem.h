#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerCategoryState.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

class GameInstance;
class GameplayDebuggerCatalog;
class GameplayDebuggerReport;

namespace detail {
class GameplayDebuggerCore;
} // namespace detail

// 게임플레이 디버거의 본체다(Docs/Design/GameplayDebugger 3.2절, UE
// AGameplayDebuggerCategoryReplicator 와 UGameplayDebuggerLocalController). Game과 Tryout World에
// 생기고, 로컬 플레이어마다 디버거 하나를 가진다. 플레이어의 키로 켜고 끄며 아래 함수로도 다룰 수
// 있다. player는 GameInstance의 LocalPlayer 번호다.
//
// 켜지 않은 플레이어는 키 하나를 보는 비용만 든다. 항목 객체는 처음 켤 때 만든다. 출시 빌드에서는
// 생기지 않는다(ROCKS_DEBUG_DRAWING).
//
// 사용 예:
//   auto* debugger = world.GetSubsystem<GameplayDebuggerSubsystem>();
//   (void)debugger->SetActive(0, true);
//   (void)debugger->SetTarget(0, guard);
//   (void)debugger->SetCategoryEnabled(0, "AI", true);
//
// 스레드: World의 게임 스레드 전용이다. 고치는 함수는 항목이 불리는 동안 WrongContext다.
class ROCKS_GAMEPLAYDEBUGGER_API GameplayDebuggerSubsystem final : public WorldSubsystem {
public:
    explicit GameplayDebuggerSubsystem(Allocator& allocator) noexcept;
    ~GameplayDebuggerSubsystem() noexcept override;

    // 이름 "GameplayDebugger"다.
    static WorldSubsystemType Type() noexcept;

    // 플레이어와 항목을 읽을 곳을 정한다. 엔진에서는 모듈이 World를 열 때 부르므로, 게임 없이 만든
    // World에서만 직접 부른다. game과 catalog는 Disconnect까지 살아 있어야 한다. 오류: Initialize
    // 전(NotReady), 이미 이음(AlreadyExists), 할당 실패(OutOfMemory).
    Result<void> Connect(GameInstance& game, const GameplayDebuggerCatalog& catalog) noexcept;
    // 모든 플레이어의 디버거를 버린다. 남은 사용자 설정을 저장한다. 항목이 불리는 동안 부르면
    // Fatal이다.
    void Disconnect() noexcept;

    // 아래 함수의 오류: Connect 전(NotReady), 그 번호의 플레이어가 없음(NotFound), 항목이 불리는
    // 중(WrongContext), 할당 실패(OutOfMemory).

    // 켜거나 끈다. 꺼져 있던 것을 켜면 보고 있는 Pawn을, 없으면 플레이어의 Pawn을 대상으로 한다.
    // 정한 Actor를 보려면 켠 뒤에 SetTarget을 부른다.
    Result<void> SetActive(uint32 player, bool isActive) noexcept;
    // 대상을 바꾼다. null이면 비운다. 오류: 살아 있지 않은
    // Actor(InvalidArgument).
    Result<void> SetTarget(uint32 player, ObjectHandle actor) noexcept;
    // 보고 있는 Pawn을 대상으로 한다. 고른 대상이다. 후보가 없으면 앞의 대상을 그대로 두고
    // null이다.
    Result<ObjectHandle> SelectViewedPawn(uint32 player) noexcept;
    // 플레이어의 Pawn을 대상으로 한다. 조종하는 Pawn이 없으면 PlayerController다. 고른 대상이다.
    // 오류: PlayerController가 아직 없음(NotFound).
    Result<ObjectHandle> SelectOwnPawn(uint32 player) noexcept;
    // category를 켜거나 끈다. 이름은 대소문자를 가리지 않는다. 바뀐 상태는 사용자 설정에 남는다.
    // 오류: 그 항목이 없음(NotFound).
    Result<void> SetCategoryEnabled(uint32 player, StringView category, bool isEnabled) noexcept;
    // 자유 카메라를 켜거나 끈다. 켜져 있는 동안 화면만 날아다니는 카메라로 보고, 그 플레이어의
    // 입력은 카메라가 받는다. 게임 카메라와 조종하는 Pawn은 그대로다. 디버거를 끄면 꺼진다. 오류:
    // 디버거가 꺼져 있거나 게임 카메라가 아직 없음(NotReady).
    Result<void> SetCameraEnabled(uint32 player, bool isEnabled) noexcept;
    // 게임 UI를 숨기거나 보인다(PlayerController::SetGameUiHidden). 디버거를 끄면 앞의 값으로
    // 되돌린다. 오류: 디버거가 꺼져 있음(NotReady).
    Result<void> SetGameUiHidden(uint32 player, bool isHidden) noexcept;
    // 항목의 상태를 자리의 차례로 out 끝에 붙인다.
    Result<void> Categories(uint32 player, Array<GameplayDebuggerCategoryState>& out) noexcept;

    bool IsActive(uint32 player) const noexcept;
    bool IsCameraEnabled(uint32 player) const noexcept;
    // 그 플레이어의 게임 UI가 숨어 있다. 디버거가 숨기지 않았어도 참일 수 있다.
    bool IsGameUiHidden(uint32 player) const noexcept;
    // 없거나 사라졌으면 null이다.
    ObjectHandle Target(uint32 player) const noexcept;
    // 그 항목이 마지막으로 채운 보고서다. 켜져 있지 않으면 null이다. 다음 World Tick까지 유효하다.
    const GameplayDebuggerReport* FindReport(uint32 player, StringView category) const noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 멈춘 World에서도 대상을 바꿔 볼 수 있다.
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

private:
    Allocator& allocator_;
    UniquePtr<detail::GameplayDebuggerCore> core_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameplayDebuggerSubsystem, ROCKS_GAMEPLAYDEBUGGER_API)
