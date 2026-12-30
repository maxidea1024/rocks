#pragma once

#include <Core/Text/String.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <World/Actor.h>

namespace rocks {

namespace detail {
struct ReceivedPlayTestAccess;
} // namespace detail

class GameDirector;
class GameplayWorldSubsystem;

// 경기 상태다(UE AGameStateBase, Docs/Design/EngineRuntime 19.4절). GameDirector가 자기
// PreAwake에서 Spawn한다(배치하지 않는다). 모든 참여자에게 복제할 상태를 둘 자리이며
// Director 타입, PlayerState 목록(추가 순서), BeginPlay·경기 시작 여부를 가진다.
//
// 사용 예(파생 — GameDirector 생성자에서 gameStateType으로 지정):
//   class ArenaState final : public GameState {
//       ROCKS_NATIVE_TYPE(ArenaState, GameState, 0x..., 0x...)
//   public:
//       explicit ArenaState(Allocator& allocator) noexcept : GameState(allocator) {}
//   };
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
// 레벨에 직접 놓지 않는다(NotPlaceable — UE AGameStateBase notplaceable, 배치 목록에서 빠진다).
ROCKS_CLASS(WorldOnly, NotPlaceable)
class ROCKS_GAMEPLAY_API GameState : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit GameState(Allocator& allocator) noexcept;
    ~GameState() noexcept override;

    // 이 GameState를 만든 GameDirector의 타입이다(UE GameModeClass — 정보용). 클라이언트에 그
    // 클래스가 없으면 비어 있다.
    TypeId DirectorType() const noexcept {
        return directorType_.Id();
    }

    // PlayerState handle 목록이다(추가 순서, UE PlayerArray). 추가·제거 뒤 다시 얻는다.
    // 클라이언트의 순서는 서버와 다를 수 있다. 같은 순서가 필요하면 PlayerId로 정렬한다.
    Span<const ObjectHandle> PlayerStates() const noexcept {
        return Span<const ObjectHandle>(playerStates_.Data(), playerStates_.Size());
    }

    // HandleBeginPlay가 시작했는지다(UE bReplicatedHasBegunPlay).
    bool HasBegunPlay() const noexcept {
        return hasBegunPlay_;
    }

    // BeginPlay가 끝나 경기가 시작했는지다(UE NotifyMatchStarted 뒤).
    bool HasMatchStarted() const noexcept {
        return matchStarted_;
    }

    // PlayerState를 목록 끝에 더한다. 이미 있으면 아무것도 하지 않는다(UE AddUnique). 오류: 할당
    // 실패.
    Result<void> AddPlayerState(ObjectHandle playerState) noexcept;

    // PlayerState를 뺀다. 없으면 아무것도 하지 않는다(UE Remove). 순서를 지킨다.
    void RemovePlayerState(ObjectHandle playerState) noexcept;

    // World BeginPlay를 시작한다(UE HandleBeginPlay): HasBegunPlay →
    // World::DispatchBeginPlay(BeginPlay 전에 Spawn한 Actor 시작) → HasMatchStarted → 붙은
    // GameStateComponent의 OnGameStarted.
    // GameDirector::StartPlay가 부른다. 파생은 재정의해도 GameState::HandleBeginPlay를 불러야
    // 한다(아니면 World BeginPlay가 NotReady로 실패한다). 실패하면 HasBegunPlay를 되돌리고 그
    // 오류를 돌려준다. 이미 시작했으면 WrongContext다(상태 불변).
    virtual Result<void> HandleBeginPlay() noexcept;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // GameplayWorldSubsystem에 등록하고 이미 있는 PlayerState를 Spawn 순번으로 모은다(UE
    // GameStateBase PostInitializeComponents).
    Result<void> OnFrameworkPostAwake() noexcept final;
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

private:
    friend class GameDirector;
    friend class GameplayWorldSubsystem;
    // 시험이 서버의 번호와 받은 값을 바로 쓴다(Private/ReceivedPlayTestAccess.h — Tests/ 전용).
    friend struct detail::ReceivedPlayTestAccess;

    // 붙은 GameStateComponent에 OnGameStarted를 부른다(Docs/Design/ModularGameplay 2.3절).
    void NotifyGameStarted() noexcept;

    // 살아 있는 PlayerState를 Spawn 순번으로 다시 모은다. 오류: 할당 실패.
    Result<void> CollectPlayerStates() noexcept;
    void SetDirectorType(TypeId type) noexcept;
    // 서버의 게임이 시작했다. 이쪽 World도 시작하게 하고, 이미 시작했으면 경기 시작만 맞춘다.
    void OnHasBegunPlayReplicated() noexcept;

    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, NetCondition = "InitialOnly",
                   Name = "directorType")
    ClassRef<GameDirector> directorType_;
    ROCKS_NATIVE() Array<ObjectHandle> playerStates_;
    // 클라이언트는 이 값을 시작 요청으로만 쓴다. 스스로 쓰지 않는다.
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, OnReplicated = "OnHasBegunPlayReplicated",
                   Name = "hasBegunPlay")
    bool hasBegunPlay_ = false;
    ROCKS_NATIVE() bool matchStarted_ = false;
};

// 참여자 한 명의 상태다(UE APlayerState, 19.6절). Controller가 만들고(S12) Pawn이 바뀌거나 죽어도
// 유지되며 Controller와 함께 파괴된다(접속했던 플레이어의 것은 GameDirector가 잠시 간직할 수 있다 —
// GameDirector::KeepInactivePlayerState). 만들어질 때 GameDirector가 번호(PlayerId, 1부터)를 매기고
// GameState 목록에 들어가며, 파괴될 때 빠진다.
//
// 사용 예:
//   auto name = world.With<PlayerState>(state, [](PlayerState& player) noexcept {
//       return player.PlayerId();
//   });
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
// 레벨에 직접 놓지 않는다(NotPlaceable — UE APlayerState notplaceable, 배치 목록에서 빠진다).
ROCKS_CLASS(WorldOnly, NotPlaceable)
class ROCKS_GAMEPLAY_API PlayerState : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PlayerState(Allocator& allocator) noexcept;
    ~PlayerState() noexcept override;

    // GameDirector가 매긴 번호다(1부터, Director 없는 World에서는 0).
    int32 PlayerId() const noexcept {
        return playerId_;
    }

    // 이름과 계정 ID의 상한이다(byte).
    static constexpr usize MaxNameBytes = 64;
    static constexpr usize MaxAccountIdBytes = 128;

    // 접속한 플레이어의 확인된 계정이다(로컬 플레이어·봇·확인하지 않는 접속이면 비어 있다).
    // 클라이언트에서는 자기 것만 보인다. 남의 것은 비어 있다.
    StringView AccountId() const noexcept {
        return accountId_.View();
    }

    // 플레이어가 나가 GameDirector가 간직하고 있는지다(UE IsInactive). GameState 목록에 없다.
    bool IsInactive() const noexcept {
        return inactive_;
    }

    StringView PlayerName() const noexcept {
        return playerName_.View();
    }

    // 표시 이름을 바꾼다(UE SetPlayerName). 오류: MaxNameBytes보다 길면 InvalidArgument, 할당
    // 실패(이름은 그대로).
    Result<void> SetPlayerName(StringView name) noexcept;

    bool IsSpectator() const noexcept {
        return isSpectator_;
    }

    void SetIsSpectator(bool spectator) noexcept;

    // 구경만 하는 플레이어인지다(UE IsOnlyASpectator). 참이면 GameDirector가 Pawn을 주지 않는다.
    // 맵 options `?SpectatorOnly=1`이 맵을 여는 동안 들어온 로컬 플레이어에 켠다(MapDesc::options).
    bool IsOnlySpectator() const noexcept {
        return isOnlySpectator_;
    }

    void SetIsOnlySpectator(bool spectator) noexcept;

    bool IsBot() const noexcept {
        return isBot_;
    }

    void SetIsBot(bool bot) noexcept;

    // 지금 조종하는 Pawn이다(없으면 null — Possess가 고친다, S12). 클라이언트에서는 받은 Pawn이
    // 스스로 적는다.
    ObjectHandle PawnHandle() const noexcept {
        return pawn_;
    }

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // Director가 있으면 PlayerId를 받고, GameState가 있으면 목록에 들어간다(UE PlayerState
    // PostInitializeComponents).
    Result<void> OnFrameworkPostAwake() noexcept final;
    // GameState 목록에서 빠진다(UE PlayerState Destroyed → RemovePlayerState).
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

private:
    friend class Controller;
    friend class GameDirector;
    friend class GameInstance;
    friend class Pawn;

    Result<void> SetAccountId(StringView accountId) noexcept;
    void SetInactive(bool inactive) noexcept;
    // 간직한 것은 GameState 목록에 없다. 받은 값에 맞춰 빼거나 넣는다.
    void OnInactiveReplicated() noexcept;

    // 비활성으로 바꾼다: Owner·Pawn을 비우고 GameState 목록에서 빠지고 LifeSpan을 건다.
    Result<void> Deactivate(double lifeSpanSeconds) noexcept;
    // 다시 들어온 플레이어의 Controller를 잇는다: LifeSpan을 풀고 GameState 목록에 들어간다.
    Result<void> Reactivate(ObjectHandle controller) noexcept;
    // 재생성으로 끝나는 이 객체의 값을 새 객체가 가져가게 남긴다(41.2절).
    void SaveForRegeneration(GameplayWorldSubsystem& gameplay) noexcept;

    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, NetMaxCount = 64, Name = "playerName")
    String playerName_;
    // 밖의 서비스에서 사람을 찾는 열쇠라 본인에게만 보낸다(GameNetworking 6.63절).
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, NetCondition = "OwnerOnly", NetMaxCount = 128,
                   Name = "accountId")
    String accountId_;
    ROCKS_NATIVE() ObjectHandle pawn_;
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, NetCondition = "InitialOnly", Name = "playerId")
    int32 playerId_ = 0;
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Name = "isSpectator")
    bool isSpectator_ = false;
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Name = "isOnlySpectator")
    bool isOnlySpectator_ = false;
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Name = "isBot")
    bool isBot_ = false;
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, OnReplicated = "OnInactiveReplicated",
                   Name = "inactive")
    bool inactive_ = false;
};

} // namespace rocks
