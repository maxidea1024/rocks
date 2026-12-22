#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/String.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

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
    // "?start=")과 이름표가 같은 PlayerStart 중 Spawn 순번이 가장 작은 것 → 없으면 PlayerStart 중
    // Spawn 순번이 가장 작은 것 → 없으면 null(원점). 파괴 대기는 빼고, Level 배열 순서와 무관하다.
    // UE는 겹치지 않은 자리 중 무작위다 — 재현성을 위해 첫 번째로 둔다(무작위가 필요하면 재정의).
    // controller는 고르는 대상이다(S12, 기본 규칙은 쓰지 않는다).
    virtual ObjectHandle FindPlayerStart(ObjectHandle controller, StringView incomingName) noexcept;

    // --- 플레이어 흐름(20.8절, UE GameModeBase — 21.2절 8–9단계) ---
    // 각 단계는 virtual이고 기본 흐름은 GameDirector::이름으로 부른다. 대상은
    // handle이다(World::With로 빌린다).

    // PlayerController를 만든다(UE Login): playerControllerType(비면 PlayerController) 지연 Spawn →
    // FinishSpawning(PlayerState·CameraDirector, Spectating) → InitNewPlayer. 실패하면 만든 것을
    // 파괴하고 그 오류다.
    virtual Result<ObjectHandle> Login(ObjectHandle localPlayer) noexcept;

    // 새 플레이어 초기화다(UE InitNewPlayer). 기본은 아무것도 하지 않는다. 실패하면 Login이
    // 실패한다.
    virtual Result<void> InitNewPlayer(ObjectHandle playerController) noexcept;

    // Login·SetPlayer 뒤다(UE PostLogin): HandleStartingNewPlayer.
    virtual void PostLogin(ObjectHandle playerController) noexcept;

    // 새 플레이어를 시작시킨다(UE HandleStartingNewPlayer): RestartPlayer.
    virtual void HandleStartingNewPlayer(ObjectHandle playerController) noexcept;

    // 플레이어에게 Pawn을 준다(UE RestartPlayer): FindPlayerStart → (Pawn이 없으면)
    // SpawnDefaultPawnFor → FinishRestartPlayer. 파괴 대기 Controller는 하지 않고, Pawn이 있으면 그
    // Pawn을 다시 쓴다. Pawn을 만들지 못하면 Controller는 그대로(Spectating)이고, 만든 Pawn을
    // Possess하지 못하면 파괴한다.
    virtual void RestartPlayer(ObjectHandle controller) noexcept;

    // 기본 Pawn을 만든다(UE SpawnDefaultPawnFor): defaultPawnType(비면 Pawn)을 시작 위치(없으면
    // 원점) Transform으로 Spawn한다(Instigator 없음).
    virtual Result<ObjectHandle> SpawnDefaultPawnFor(ObjectHandle controller,
                                                     ObjectHandle start) noexcept;

    // Possess하고 controlRotation을 시작 방향(roll 0)으로 둔다(UE FinishRestartPlayer).
    virtual void FinishRestartPlayer(ObjectHandle controller, ObjectHandle pawn,
                                     const Rotator<double>& startRotation) noexcept;

    // Controller가 파괴될 때 그 EndPlay 전에 불린다(UE Logout). 기본은 아무것도 하지 않는다.
    virtual void Logout(ObjectHandle controller) noexcept;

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
    friend class GameInstance;
    friend class GameState;

    ROCKS_NATIVE() String options_;
    ROCKS_NATIVE() ObjectHandle gameState_;
    ROCKS_NATIVE() int32 nextPlayerId_ = 1;
    // PostAwake까지 마쳤다(아니면 EndPlay가 PreAwake의 GameState를 되돌린다).
    ROCKS_NATIVE() bool postAwake_ = false;
};

} // namespace rocks
