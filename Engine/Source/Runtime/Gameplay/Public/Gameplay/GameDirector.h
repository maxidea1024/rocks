#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

namespace detail {
struct PlayerLogin;
} // namespace detail

class StringBuilderBase;
struct PlayerJoinInfo;

// 플레이어 시작 위치 표지다(UE APlayerStart, Docs/Design/EngineRuntime 19.2절). 맵에 배치하고 root
// SceneComponent의 Transform만 가진다(선언 subobject sceneRoot — SpawnActor가 만들고 Spawn
// Transform이 여기에 붙는다, 레벨 로드는 저장된 root를 되살린다 — Docs/Design/Prefab 10.7절).
// GameDirector::FindPlayerStart가 고른다.
//
// 사용 예(populate):
//   auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(transform));
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API PlayerStart : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PlayerStart(Allocator& allocator) noexcept;
    ~PlayerStart() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 방향 화살표 색이다(UE PlayerStart.cpp:57).
    static constexpr Color EditorArrowDefaultColor = Color(150, 200, 255, 255);

    // 뷰포트 아이콘과 방향 화살표다(Docs/Design/RocksStrata 45.3절).
    AssetId RootEditorSprite() const noexcept override;
    Optional<Color> RootEditorArrowColor() const noexcept override;
#endif

    // 이름표다(UE PlayerStartTag). FindPlayerStart의 이름 일치에 쓴다.
    StringView PlayerStartTag() const noexcept {
        return tag_.View();
    }

    // 오류: 할당 실패(이름표는 그대로).
    Result<void> SetPlayerStartTag(StringView tag) noexcept {
        return tag_.TryAssign(tag);
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;

    // GameplayWorldSubsystem::PlayerStarts에 들고 난다.
    Result<void> OnFrameworkPostAwake() noexcept final;
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

private:
    ROCKS_NATIVE() String tag_;
};

// 게임 규칙을 정하는 서버·standalone 전용 Actor다(UE AGameModeBase 범위, 19.2절). GameInstance
// OpenWorld가 배치 Actor보다 먼저 Spawn하고(배치하지 않는다), 자기 PreAwake에서 GameState를 만들며,
// World BeginPlay를 StartPlay로 시작한다. 만들 클래스(gameStateType·playerStateType)는 파생
// 생성자에서 정한다(비면 기본 클래스 — playerControllerType·defaultPawnType·aiControllerType도
// 같다).
//
// 사용 예:
//   class ArenaDirector final : public GameDirector {
//       ROCKS_NATIVE_TYPE(ArenaDirector, GameDirector, 0x..., 0x...)
//   public:
//       explicit ArenaDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
//           gameStateType = ObjectTypeIdOf<ArenaState>();
//       }
//       Result<void> InitGame(StringView map, StringView options) noexcept override {
//           StringView rounds;
//           if (FindMapOption(options, "rounds", rounds)) { ... }
//           return Result<void>::Success();
//       }
//   };
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
// 레벨에 직접 놓지 않는다(NotPlaceable — UE AGameModeBase notplaceable, 배치 목록에서 빠진다).
ROCKS_CLASS(WorldOnly, NotPlaceable)
class ROCKS_GAMEPLAY_API GameDirector : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 나간 플레이어의 PlayerState를 간직하는 시간(초)과 수다(UE InactivePlayerStateLifeSpan·
    // MaxInactivePlayers).
    static constexpr double InactivePlayerStateLifeSpan = 300.0;
    static constexpr uint32 MaxInactivePlayerStates = 16;

    explicit GameDirector(Allocator& allocator) noexcept;
    ~GameDirector() noexcept override;

    // OpenWorld가 넘긴 맵 options다("?key=value" 형식 — FindMapOption). InitGame 전에 보관된다.
    StringView Options() const noexcept {
        return options_.View();
    }

    // 이 Director가 만든 GameState다(PreAwake 뒤, 없으면 null).
    ObjectHandle GameStateHandle() const noexcept {
        return gameState_;
    }

    // 만들 GameState·PlayerState 클래스다(비면 기본 클래스).
    TypeId GameStateType() const noexcept {
        return gameStateType;
    }

    TypeId PlayerStateType() const noexcept {
        return playerStateType;
    }

    // 다음 PlayerId를 준다(이 World에서 1부터 1씩).
    int32 AllocatePlayerId() noexcept {
        return nextPlayerId_++;
    }

    // FinishSpawning 전에 부른다(UE InitGame — GameState는 아직 없다). mapName은 연 맵 이름,
    // options는 Options()와 같다. 실패하면 OpenWorld가 실패한다. 기본은 아무것도 하지 않는다.
    virtual Result<void> InitGame(StringView mapName, StringView options) noexcept;

    // World BeginPlay의 시작이다(UE StartPlay — GameplayWorldSubsystem이 부른다). 기본은 GameState
    // HandleBeginPlay(→ World::DispatchBeginPlay)다. 파생은 재정의해도 GameDirector::StartPlay를
    // 불러야 한다(아니면 World BeginPlay가 NotReady로 실패한다).
    virtual Result<void> StartPlay() noexcept;

    // 시작 위치를 고른다(UE FindPlayerStart·ChoosePlayerStart): incomingName(비면 options의
    // "?start=")과 이름표가 같은 PlayerStart가 있으면 그것들, 없으면 모두가 후보다. 후보 가운데
    // defaultPawnType이 막히지 않는 것, 가까이 옮겨서 놓을 수 있는 것, 아무것이나의 차례로 Spawn
    // 순번이 가장 작은 것을 고른다. 후보가 없으면 null(원점)이다. 파괴 대기는 빼고, Level 배열
    // 순서와 무관하다. UE는 겹치지 않은 자리 중 무작위다. 재현성을 위해 첫 번째로 둔다(무작위가
    // 필요하면 재정의). controller는 고르는 대상이다. 이미 Pawn이 있거나 구경만 하면 새로 놓을 것이
    // 없으므로 겹침을 보지 않는다.
    virtual ObjectHandle FindPlayerStart(ObjectHandle controller, StringView incomingName) noexcept;

    // --- 플레이어 흐름(20.8절, UE GameModeBase — 21.2절 8–9단계) ---
    // 각 단계는 virtual이고 기본 흐름은 GameDirector::이름으로 부른다. 대상은
    // handle이다(World::With로 빌린다).

    // 접속을 게임 규칙으로 허락할지다(UE PreLogin — Docs/Design/EngineRuntime 44.5절). 서버가
    // 정원과 신원을 확인한 뒤 부른다. 실패하면 접속을 거절하고 reason에 쓴 글을 그 사람에게 보낸다.
    // 기본은 허락이다. info의 글은 호출 동안만 유효하다.
    //
    // 사용 예:
    //   Result<void> ApproveJoin(const PlayerJoinInfo& info,
    //                            StringBuilderBase& reason) noexcept override {
    //       if (!IsBanned(info.accountId)) { return Result<void>::Success(); }
    //       (void)reason.TryAppend("You are banned from this server");
    //       return Result<void>::Failure(ErrorCode::PermissionDenied);
    //   }
    virtual Result<void> ApproveJoin(const PlayerJoinInfo& info,
                                     StringBuilderBase& reason) noexcept;

    // PlayerController를 만든다(UE Login): playerControllerType(비면 PlayerController) 지연 Spawn →
    // FinishSpawning(PlayerState·CameraDirector, Spectating) → InitNewPlayer. 실패하면 만든 것을
    // 파괴하고 그 오류다. player는 엔진 Registry의 Player다(LocalPlayer 또는 접속한 사람).
    // 재정의가 PlayerController를 스스로 만들려면 SpawnPlayerController를 쓴다.
    virtual Result<ObjectHandle> Login(ObjectHandle player) noexcept;

    // 새 플레이어 초기화다(UE InitNewPlayer). 기본은 아무것도 하지 않는다. 실패하면 Login이
    // 실패한다.
    virtual Result<void> InitNewPlayer(ObjectHandle playerController) noexcept;

    // Login·SetPlayer 뒤다(UE PostLogin): HandleStartingNewPlayer.
    virtual void PostLogin(ObjectHandle playerController) noexcept;

    // Pawn 없이 구경만 할 플레이어인지다(UE MustSpectate). 참이면 RestartPlayer가 아무 일도 하지
    // 않는다. 기본은 PlayerState::IsOnlySpectator다.
    virtual bool MustSpectate(ObjectHandle controller) noexcept;

    // 구경만 하던 플레이어를 게임에 들인다(UE SpawnPlayerFromSimulate): 구경 표시를 지우고
    // RestartPlayer를 부른다. PlayerStart가 없으면 새 Pawn을 보던 자리(location, rotation — Roll은
    // 버린다)로 옮긴다. World가 시작한 뒤에 GameInstance::JoinSpectator가 부른다. 이 안에서 부른
    // OpenWorld를 미루려면 그 함수를 거쳐야 한다.
    //
    // 사용 예(파생 — 들어올 때 처음 장비를 준다):
    //   void StartSpectatorAt(ObjectHandle controller, const Vec3d& location,
    //                         const Rotator<double>& rotation) noexcept override {
    //       GameDirector::StartSpectatorAt(controller, location, rotation);
    //       GiveStartingItems(controller);
    //   }
    virtual void StartSpectatorAt(ObjectHandle controller, const Vec3d& location,
                                  const Rotator<double>& rotation) noexcept;

    // 플레이어가 화면을 보기 시작한다. 접속한 사람이면 레벨을 읽고 처음 상태를 모두 받은
    // 때다(Docs/Design/GameNetworking 6.68절). PostLogin은 그보다 먼저라 Pawn은 로딩하는 동안
    // 이미 World에 있다. 그동안 Pawn을 지키려면 PostLogin에서 켜고 여기서 끈다. 상대가 시한
    // (net.session.start_timeout_ms)까지 이 때를 늦출 수 있으므로 지키는 동안 이득을 주지 않는다.
    // 이 기기의 플레이어면 PostLogin 바로 뒤다. 맵을 여는 중이면 World가 시작하기 전이다. 로그인
    // 한 번에 한 번이고, 그 전에 나간 플레이어에는 부르지 않는다. 기본은 아무것도 하지 않는다.
    //
    // 사용 예:
    //   void PostLogin(ObjectHandle controller) noexcept override {
    //       GameDirector::PostLogin(controller);
    //       SetShielded(controller, true);
    //   }
    //   void OnPlayerStarted(ObjectHandle controller) noexcept override {
    //       SetShielded(controller, false);
    //   }
    virtual void OnPlayerStarted(ObjectHandle playerController) noexcept;

    // 새 플레이어를 시작시킨다(UE HandleStartingNewPlayer): RestartPlayer. 구경만 할
    // 플레이어(MustSpectate)면 Pawn 없이 FindPlayerStart의 자리만
    // PlayerController::StreamingOrigin에 적는다. 그 둘레의 셀을 읽고 객체를 받는다.
    virtual void HandleStartingNewPlayer(ObjectHandle playerController) noexcept;

    // 플레이어에게 Pawn을 준다(UE RestartPlayer): FindPlayerStart → (Pawn이 없으면)
    // SpawnDefaultPawnFor → FinishRestartPlayer. 파괴 대기 Controller와 구경만 할
    // 플레이어(MustSpectate)는 하지 않고, Pawn이 있으면 그 Pawn을 다시 쓴다. Pawn을 만들지 못하면
    // Controller는 그대로(Spectating)이고, 만든 Pawn을 Possess하지 못하면 파괴한다.
    virtual void RestartPlayer(ObjectHandle controller) noexcept;

    // 기본 Pawn을 만든다(UE SpawnDefaultPawnFor): defaultPawnType(비면 Pawn)을 시작 위치(없으면
    // 원점) Transform으로 Spawn한다(Instigator 없음). 시작 위치가 막혔을 때는 Pawn의
    // SpawnCollision을 따른다(기본은 가까이 옮기고, 못 옮기면 NotFound). 원점이면 막혀도 만든다.
    // RestartPlayer는 못 만들면 Controller를 구경하는 채로 둔다. 자리가 난 뒤 다시 부르면 된다.
    virtual Result<ObjectHandle> SpawnDefaultPawnFor(ObjectHandle controller,
                                                     ObjectHandle start) noexcept;

    // Possess하고 controlRotation을 시작 방향(roll 0)으로 둔다(UE FinishRestartPlayer).
    virtual void FinishRestartPlayer(ObjectHandle controller, ObjectHandle pawn,
                                     const Rotator<double>& startRotation) noexcept;

    // Controller가 파괴될 때 그 EndPlay 전에 불린다(UE Logout). 기본은 아무것도 하지 않는다.
    virtual void Logout(ObjectHandle controller) noexcept;

    // 접속했던 플레이어가 나간 뒤 그 PlayerState를 간직할지다(Logout 다음에 묻는다). 간직하면 같은
    // 계정이 InactivePlayerStateLifeSpan 안에 다시 들어올 때 그 PlayerState(점수 등)를 잇는다.
    // 계정을 모르는 플레이어와 World가 끝날 때는 묻지 않는다.
    virtual bool KeepInactivePlayerState(ObjectHandle controller) noexcept;

    // 간직하고 있는 PlayerState다(나간 순서). 다음 로그인·로그아웃까지 유효하다.
    Span<const ObjectHandle> InactivePlayerStates() const noexcept {
        return Span<const ObjectHandle>(inactivePlayerStates_.Data(), inactivePlayerStates_.Size());
    }

    TypeId PlayerControllerType() const noexcept {
        return playerControllerType;
    }

    TypeId DefaultPawnType() const noexcept {
        return defaultPawnType;
    }

    TypeId AiControllerType() const noexcept {
        return aiControllerType;
    }

protected:
    // Login하는 player의 PlayerController를 만든다(UE SpawnPlayerController). 맵 options에
    // `SpectatorOnly=1`이 있으면 맵을 여는 동안 들어온 로컬 플레이어를 구경만 하게 한다. type이
    // 비면 playerControllerType이고 그것도 비면 PlayerController다. 접속한 사람의 것이면 hook이
    // 돌기 전부터 IsLocalController가 거짓이고, 같은 계정이 간직해 둔 PlayerState가 있으면 새로
    // 만들지 않고 잇는다. 오류: PlayerController가 아닌 타입이면 InvalidArgument, 그 밖은 Spawn의
    // 오류.
    //
    // 사용 예:
    //   Result<ObjectHandle> Login(ObjectHandle player) noexcept override {
    //       return SpawnPlayerController(player, ObjectTypeIdOf<SpectatorController>());
    //   }
    Result<ObjectHandle> SpawnPlayerController(ObjectHandle player, TypeId type = {}) noexcept;

    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // GameState를 Spawn하고 InitGameState(Director 타입 기록)한다(UE PreInitializeComponents).
    Result<void> OnFrameworkPreAwake() noexcept final;
    // GameplayWorldSubsystem에 등록한다.
    Result<void> OnFrameworkPostAwake() noexcept final;
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

    ROCKS_NATIVE() TypeId gameStateType;
    ROCKS_NATIVE() TypeId playerStateType;
    ROCKS_NATIVE() TypeId playerControllerType;
    ROCKS_NATIVE() TypeId defaultPawnType;
    ROCKS_NATIVE() TypeId aiControllerType;

private:
    friend class Controller;
    friend class GameInstance;
    friend class GameState;
    friend class PlayerState;

    // accountId의 비활성 PlayerState를 목록에서 꺼낸다(없으면 null).
    ObjectHandle TakeInactivePlayerState(StringView accountId) noexcept;
    // 끝나지 못한 로그인을 되돌린다: 이은 PlayerState는 묻지 않고 목록으로 돌려보내고, 새로 만든
    // 것은 파괴한다. Logout은 부르지 않는다.
    void AbandonLogin(const detail::PlayerLogin& login) noexcept;
    // 나가는 controller의 PlayerState를 간직할지 묻고 목록에 넣는다. 거짓이면 부른 쪽이 파괴한다.
    bool TryKeepPlayerState(ObjectHandle controller, ObjectHandle playerState) noexcept;
    // 비활성 목록에 넣는다(같은 계정의 옛것과 상한을 넘은 것은 파괴한다).
    Result<void> StoreInactivePlayerState(ObjectHandle playerState) noexcept;
    void RemoveInactivePlayerState(ObjectHandle playerState) noexcept;

    ROCKS_NATIVE() String options_;
    ROCKS_NATIVE() Array<ObjectHandle> inactivePlayerStates_;
    // 지금 부르고 있는 Login의 값이다(없으면 null).
    ROCKS_NATIVE() detail::PlayerLogin* login_ = nullptr;
    ROCKS_NATIVE() ObjectHandle gameState_;
    ROCKS_NATIVE() int32 nextPlayerId_ = 1;
    // PostAwake까지 마쳤다(아니면 EndPlay가 PreAwake의 GameState를 되돌린다).
    ROCKS_NATIVE() bool postAwake_ = false;
};

} // namespace rocks
