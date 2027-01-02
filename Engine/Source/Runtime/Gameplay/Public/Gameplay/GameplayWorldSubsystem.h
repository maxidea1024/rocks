#pragma once

#include <Object/AssetId.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Core/TypeKey.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/HapticAttachOptions.h>
#include <Gameplay/WorldHapticOptions.h>
#include <Gameplay/WorldHapticPlayer.h>

namespace rocks {

class AssetManager;
class ScreenHitTarget;
class ServerCommandHandler;

// 네트워크 클라이언트 World의 시작 상태다(Docs/Design/EngineRuntime 44.6절).
enum class ReplicatedBeginPlayState : uint8 {
    None,      // 서버의 시작을 기다린다
    Requested, // 다음 OnEngineTick이 시작한다
    Started,
    Failed, // BeginPlay가 실패했다. 다시 시도하지 않는다
};

namespace detail {

// 재생성으로 끝난 PlayerState의 값이다. 새 PlayerState가 옛 handle로 찾아 가져간다.
struct PlayerStateRecord {
    explicit PlayerStateRecord(Allocator& allocator) noexcept
        : playerName(allocator), accountId(allocator) {
    }

    ObjectHandle object;
    String playerName;
    String accountId;
    int32 playerId = 0;
    bool isSpectator = false;
    bool isOnlySpectator = false;
    bool isBot = false;
    bool inactive = false;
};

// 재생성으로 끝난 GameState의 값이다. 새 GameState가 옛 handle로 찾아 가져간다.
struct GameStateRecord {
    ObjectHandle object;
    TypeId directorType;
    bool hasBegunPlay = false;
    bool matchStarted = false;
};

// 재생성으로 끝난 PlayerController가 셀을 읽던 자리다. 새것이 옛 handle로 찾아 가져간다.
struct PlayerControllerRecord {
    ObjectHandle object;
    Vec3d streamingOrigin;
    uint32 streamingOriginCount = 0;
};

} // namespace detail

// 게임 World와 게임플레이 프레임워크를 잇는 WorldSubsystem이다(Docs/Design/EngineRuntime 19.5절).
// GameInstance OpenWorld가 만드는 World에만 생긴다(World 종류만으로 기본 생성하지 않는다 —
// GameInstance 없이 만든 World에는 없다, 21.4절). GameDirector·GameState handle을 들고 World
// BeginPlay의 시작을 위임받는다: Director가 있으면 GameDirector::StartPlay(→ GameState
// HandleBeginPlay → World::DispatchBeginPlay), 없으면(Client·편집) 바로 DispatchBeginPlay다.
//
// 사용 예(Actor에서 GameState 찾기):
//   auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
//   if (gameplay != nullptr && !gameplay->GameStateHandle().IsNull()) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API GameplayWorldSubsystem final : public WorldSubsystem,
                                                        public BeginPlayDispatcher {
public:
    // allocator는 Controller·PlayerStart 목록용이다(묶음 allocator — Type()이 넘긴다).
    explicit GameplayWorldSubsystem(Allocator& allocator) noexcept
        : controllers_(allocator), playerStarts_(allocator), regeneratedStates_(allocator),
          regeneratedControllers_(allocator), worldHaptics_(allocator) {
    }

    // World Subsystem 목록에 넣을 생성 정보다(GameInstance OpenWorld가 더한다). 묶음 allocator를
    // 생성자에 넘긴다.
    static WorldSubsystemType Type() noexcept;

    // BeginPlay dispatcher와 엔진 단계 CameraUpdate(PlayerController 등록 순서로 CameraDirector
    // 갱신 — 20.6절)를 건다.
    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;
    // 월드의 진동을 갱신할 Tick 함수를 등록한다.
    void PostInitialize(World& world) noexcept override;
    void OnTickFunction(World& world, uint8 function, const TickContext& context) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    Result<void> StartPlay(World& world) noexcept override;

    // 권한이 있는지다(NetMode가 Client가 아니면 참 — Possess·AI 자동 Possess 판정, 20.8절).
    // World::HasAuthority의 값이다(OpenWorld가 정한다). 이 프로세스가 서버 쪽인지를 묻는 것이고,
    // 객체를 두고 물을 때는 Actor::HasAuthority를 쓴다(44.9절).
    bool HasAuthority() const noexcept;

    // 서버의 게임이 시작했으니 이 클라이언트 World도 시작해 달라고 남긴다. BeginPlay는 World Tick
    // 안에서 부를 수 없어 다음 OnEngineTick이 부른다. 되풀이해도 한 번이고, 서버의 시작을
    // 기다리는 클라이언트의 게임 World가 아니면 무시한다.
    void RequestReplicatedBeginPlay() noexcept {
        if (waitsForServer_ && replicatedBeginPlay_ == ReplicatedBeginPlayState::None) {
            replicatedBeginPlay_ = ReplicatedBeginPlayState::Requested;
        }
    }

    ReplicatedBeginPlayState ReplicatedBeginPlay() const noexcept {
        return replicatedBeginPlay_;
    }

    // OpenWorld가 맵 배치(populate)를 실행하는 중인지다(Pawn 배치 판정 — 20.8절).
    bool IsPopulating() const noexcept;

    // 이 World의 Controller·PlayerController·Pawn·PlayerState 수다(파괴 대기 제외 — 22.1절 통계).
    GameplayStats Stats(World& world) const noexcept;

    // 등록된 Controller다(PostAwake 순서, 파괴되면 빠진다).
    Span<const ObjectHandle> Controllers() const noexcept {
        return Span<const ObjectHandle>(controllers_.Data(), controllers_.Size());
    }

    // 이 World의 PlayerStart다. GameDirector::FindPlayerStart를 재정의해 자리를 직접 고를 때
    // World의 Actor를 모두 돌지 않고 이 목록만 본다. 순서는 정해져 있지 않으므로 처음 놓인 것이
    // 필요하면 World::GetSpawnOrder로 견준다. 파괴를 요청한 것은 정리될 때까지 남아 있다
    // (World::GetActorState로 거른다). 게임 hook이 돌지 않는 편집 World에서는 비어 있다. 돌려준
    // Span은 다음 Spawn·파괴 전까지만 쓴다.
    //
    // 사용 예(무작위로 고르기):
    //   const auto starts = gameplay->PlayerStarts();
    //   const uint32 index = random.NextUInt32Below(uint32(starts.Size())); // 비어 있지 않을 때
    //   return starts[index];
    Span<const ObjectHandle> PlayerStarts() const noexcept {
        return Span<const ObjectHandle>(playerStarts_.Data(), playerStarts_.Size());
    }

    // 이 World의 GameDirector다(없으면 null — Client·편집 World, 아직 Spawn 전).
    ObjectHandle Director() const noexcept {
        return director_;
    }

    // asset 컨텍스트를 쥔 모든 PlayerController가 다시 모으게 한다(UE
    // UEnhancedInputLibrary::RequestRebuildControlMappingsUsingContext — Docs/Design/InputActions
    // 5.4절). 에셋 데이터(키 바꾸기 등)를 고친 뒤 부른다. 등록 순서로 모두 시도하고 첫 실패를
    // 돌려준다(오류는 PlayerController::RefreshInputContext와 같다). 쥔 플레이어가 없으면 성공이다.
    // 게임 스레드 전용이다.
    //
    // 사용 예:
    //   (void)gameplay->RefreshInputContext(world, assets, contextAsset);
    Result<void> RefreshInputContext(World& world, AssetManager& assets, AssetId asset,
                                     bool forceImmediately = false) noexcept;

    // 서버에서 받은 이 연결의 PlayerController다(클라이언트 — 아직 오지 않았으면 null). 재생성
    // 동안 둘이 함께 있으면 새것이다.
    ObjectHandle ReceivedPlayerController() const noexcept {
        return receivedController_;
    }

    // 접속한 사람이 보낸 콘솔 줄을 받을 곳이다. 서버의 네트워크가 건다. null이면 버린다. handler는
    // 이 World보다 오래 살거나 먼저 뗀다.
    void SetServerCommandHandler(ServerCommandHandler* handler) noexcept {
        serverCommands_ = handler;
    }

    ServerCommandHandler* GetServerCommandHandler() const noexcept {
        return serverCommands_;
    }

    // 위젯 없이 화면에 그린 것을 누르게 하는 쪽을 건다(Gameplay/ScreenHitTarget.h). World에
    // 하나이고, PlayerController가 포인터로 World의 Actor를 찾기 전에 묻는다. null이면 뗀다.
    // target은 뗄 때까지 살아 있어야 한다. target이 부르는 게임 코드 안에서 떼도 된다. 오류: 다른
    // 것이 걸려 있음(Busy).
    Result<void> SetScreenHitTarget(ScreenHitTarget* target) noexcept;

    ScreenHitTarget* GetScreenHitTarget() const noexcept {
        return screenHitTarget_;
    }

    // 이 World에서 재생 중인 월드의 진동이다(Docs/Design/InputActions 10.4절).
    WorldHapticPlayer& WorldHaptics() noexcept {
        return worldHaptics_;
    }

    // place에서 진동을 낸다. 가까이 있는 이 컴퓨터의 플레이어가 모두 느낀다(UE
    // SpawnForceFeedbackAtLocation — Docs/Design/InputActions 10.6절). effect는 사본을 쓴다. 에셋은
    // input::CopyHapticEffect로 읽어 준다. 오류: id가 0이거나 커브 에셋 slot이 남은 효과, 잘못된
    // options와 자리는 InvalidArgument, 시작하지 않았거나 끝나는 World는 NotReady, 할당 실패.
    //
    // 사용 예(폭발):
    //   (void)gameplay->PlayHapticAt(blast, explosionPlace, {.attenuation = &wide});
    Result<WorldHapticId> PlayHapticAt(const input::HapticEffect& effect, const Transform& place,
                                       const WorldHapticOptions& options = {}) noexcept;

    // PlayHapticAt이 준 번호의 진동을 멈춘다. 이미 끝났으면 거짓이다.
    bool StopWorldHaptic(WorldHapticId id) noexcept;

    // attachTo의 Actor에 HapticComponent를 붙여 바로 재생하고 그 handle을 돌려준다(UE
    // SpawnForceFeedbackAttached). 끝나거나 멈추면 컴포넌트가 사라진다. 오류: attachTo가
    // SceneComponent가 아니면 InvalidArgument, 그 밖은 PlayHapticAt과 SceneComponent::AttachTo와
    // 같다. 실패하면 컴포넌트를 남기지 않는다.
    Result<ObjectHandle> SpawnHapticAttached(ObjectHandle attachTo,
                                             const input::HapticEffect& effect,
                                             const HapticAttachOptions& options = {}) noexcept;

    // 이 World의 GameState다(없으면 null).
    ObjectHandle GameStateHandle() const noexcept {
        return gameState_;
    }

private:
    friend class Controller;
    friend class GameDirector;
    friend class GameInstance;
    friend class GameState;
    friend class PlayerController;
    friend class PlayerStart;
    friend class PlayerState;

    // 받은 것 중 번호가 가장 큰 PlayerController를 고르고, 바뀌었으면 옛것의 연결을 푼다. 한번 고른
    // 번호보다 작은 것으로 돌아가지 않는다.
    void ChooseReceivedController() noexcept;
    // 쓰던 GameState(ending)가 없어졌다. 받은 것이 더 있으면 그것을 쓴다.
    void ChooseReceivedGameState(ObjectHandle ending) noexcept;

    // 엔진 단계 CameraUpdate 콜백이다.
    static Result<void> UpdateCameras(World& world, const TickContext& context,
                                      void* user) noexcept;

    Array<ObjectHandle> controllers_;
    // PostAwake를 지난 PlayerStart다. EndPlay에서 빠진다.
    Array<ObjectHandle> playerStarts_;
    // 재생성 한 묶음 동안만 찬다(GameInstance의 재생성 listener가 비운다).
    Array<detail::PlayerStateRecord> regeneratedStates_;
    detail::GameStateRecord regeneratedGameState_;
    Array<detail::PlayerControllerRecord> regeneratedControllers_;
    WorldHapticPlayer worldHaptics_;
    ObjectHandle director_;
    ObjectHandle gameState_;
    ObjectHandle receivedController_;
    uint32 receivedSerial_ = 0;
    // 받은 플레이어의 참가를 여기 앞의 GameInstanceSubsystem까지 알렸다. 이 World에서 다시 이을
    // 때는 남은 것에만 알린다.
    uint32 nextJoinedSubsystem_ = 0;
    // Initialize부터 Deinitialize까지 이 Subsystem이 붙은 World다.
    World* world_ = nullptr;
    ServerCommandHandler* serverCommands_ = nullptr;
    ScreenHitTarget* screenHitTarget_ = nullptr;
    // 클라이언트의 게임 World라 서버의 시작을 기다린다.
    bool waitsForServer_ = false;
    // GameInstance가 World를 끝내려고 플레이어를 정리하는 중이다. 나가는 PlayerState를 간직하지
    // 않는다.
    bool closing_ = false;
    ReplicatedBeginPlayState replicatedBeginPlay_ = ReplicatedBeginPlayState::None;
};

} // namespace rocks

// 다른 모듈(게임)이 GetSubsystem<GameplayWorldSubsystem>()으로 찾으므로 모듈 사이에 같은 키를
// 쓴다(World/Subsystem.h SubsystemKey 설명).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameplayWorldSubsystem, ROCKS_GAMEPLAY_API)
