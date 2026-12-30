#pragma once

#include "DebuggerChoices.h"
#include "DebuggerInput.h"
#include "DebuggerKeys.h"
#include "DebuggerPlayer.h"
#include "DebuggerSelection.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Gameplay/PlayerInputInterceptor.h>
#include <Object/ObjectHandle.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>

namespace rocks {

class GameInstance;
class GameplayDebuggerCatalog;
struct GameplayDebuggerCategoryState;
class World;

namespace detail {

// GameplayDebuggerSubsystem의 속이다(Docs/Design/GameplayDebugger 3.2절). 이은 동안만 플레이어를
// 가진다. 입력은 모으기만 하고 일은 OnTick에서 한다. 입력을 받는 동안에는 PlayerController를
// 빌려 쓰고 있어 읽을 수 없기 때문이다.
class GameplayDebuggerCore final : public PlayerInputInterceptor,
                                   public DebugTextSource,
                                   public DebugDrawSource {
public:
    GameplayDebuggerCore(Allocator& allocator, World& world) noexcept;
    ~GameplayDebuggerCore() = default;

    // 그리기 공급자로 더하고 뺀다. 디버그 그리기 Subsystem이 없는 World면 건너뛴다.
    Result<void> AddSources() noexcept;
    void RemoveSources() noexcept;

    Result<void> Connect(GameInstance& game, const GameplayDebuggerCatalog& catalog) noexcept;
    void Disconnect() noexcept;
    void OnTick(double unscaledDeltaSeconds) noexcept;

    Result<void> SetActive(uint32 player, bool isActive) noexcept;
    Result<void> SetTarget(uint32 player, ObjectHandle actor) noexcept;
    Result<ObjectHandle> SelectViewedPawn(uint32 player) noexcept;
    Result<ObjectHandle> SelectOwnPawn(uint32 player) noexcept;
    Result<void> SetCategoryEnabled(uint32 player, StringView category, bool isEnabled) noexcept;
    Result<void> Categories(uint32 player, Array<GameplayDebuggerCategoryState>& out) noexcept;
    Result<void> SetCameraEnabled(uint32 player, bool isEnabled) noexcept;
    Result<void> SetGameUiHidden(uint32 player, bool isHidden) noexcept;
    bool IsGameUiHidden(uint32 player) const noexcept;
    // 없으면 null이다.
    const DebuggerPlayer* FindPlayer(uint32 player) const noexcept;

    void OnPlayerInput(PlayerController& player, input::InputState& input) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;
    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;

private:
    // 고칠 수 있는 player번째 플레이어다. 오류는 GameplayDebuggerSubsystem의 것이다.
    Result<DebuggerPlayer*> EditPlayer(uint32 player) noexcept;
    // 플레이어의 목록과 PlayerController를 GameInstance에 맞춘다.
    void SyncPlayers() noexcept;
    void SyncController(DebuggerPlayer& player) noexcept;
    void RemoveInterceptor(ObjectHandle controller) noexcept;
    void ReadViewPoint(DebuggerPlayer& player) noexcept;
    // 카메라와 게임 UI를 되돌린다.
    void RestoreScreen(DebuggerPlayer& player) noexcept;
    void Deactivate(DebuggerPlayer& player) noexcept;

    // 꺼져 있으면 켜고 selection의 대상을 고른다.
    Result<void> Activate(DebuggerPlayer& player, DebuggerSelection selection) noexcept;
    ObjectHandle PickViewedPawn(DebuggerPlayer& player) noexcept;
    ObjectHandle PickOwnPawn(DebuggerPlayer& player) noexcept;
    ObjectHandle OwnPawn(const DebuggerPlayer& player) noexcept;
    Result<void> EnableCategory(DebuggerPlayer& player, usize category, bool isEnabled) noexcept;
    Result<void> EnableCamera(DebuggerPlayer& player, bool isEnabled) noexcept;
    void HideGameUi(DebuggerPlayer& player, bool isHidden) noexcept;
    void Run(DebuggerPlayer& player, const DebuggerRequest& request) noexcept;

    Allocator& allocator_;
    World& world_;
    GameInstance* game_ = nullptr;
    const GameplayDebuggerCatalog* catalog_ = nullptr;
    Array<UniquePtr<DebuggerPlayer>> players_;
    DebuggerChoices choices_;
    // 이을 때 설정에서 읽은 값이다.
    DebuggerKeys keys_;
    double holdSeconds_ = 0.0;
    double maxSelectDistance_ = 0.0;
    double maxSelectAngle_ = 0.0;
    // 항목의 함수가 불릴 수 있는 구간이다(DebuggerRunScope). 항목이 디버거를 고치지 못하게 한다.
    bool isRunning_ = false;
};

} // namespace detail
} // namespace rocks
