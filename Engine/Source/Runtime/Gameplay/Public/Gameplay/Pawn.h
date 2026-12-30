#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks {

class InputComponent;
class PawnMovementComponent;
class PlayerState;

// AI Controller를 자동으로 붙일 때다(UE EAutoPossessAI, Docs/Design/EngineRuntime 20.4절).
enum class AutoPossessAi : uint8 {
    Disabled,
    // 맵 배치(OpenWorld populate 중 Spawn)일 때만.
    PlacedInWorld,
    // 게임 중 Spawn일 때만.
    Spawned,
    PlacedInWorldOrSpawned
};

// Controller가 조종하는 Actor다(UE APawn, 20.4절). Controller가 Possess하면 PossessedBy로 연결되고
// UnPossess·파괴로 풀린다. 파괴되면 Controller에 알려(PawnPendingDestroy) Controller는 Inactive가
// 되고 PlayerState는 남는다. autoPossessAi가 맞으면 OnFrameworkPostAwake에서 AiController를 만들어
// 스스로 Possess된다(UE SpawnDefaultController — Game·Tryout World의 권한 있는 쪽만).
//
// 사용 예:
//   class Runner final : public Pawn {
//       ROCKS_NATIVE_TYPE(Runner, Pawn, 0x..., 0x...)
//   public:
//       explicit Runner(Allocator& allocator) noexcept : Pawn(allocator) {
//           autoPossessAi = AutoPossessAi::Disabled;
//       }
//       void OnRestart() noexcept override { /* 다시 태어난 상태로 */ }
//   };
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API Pawn : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // UE APawn 생성자 BaseEyeHeight(cm — Pawn.cpp:90)다.
    static constexpr float DefaultBaseEyeHeight = 64.0f;

    explicit Pawn(Allocator& allocator) noexcept;
    ~Pawn() noexcept override;

    // 조종하는 Controller다(없으면 null).
    ObjectHandle ControllerHandle() const noexcept {
        return controller_;
    }

    // 조종하는 Controller가 이 World의 PlayerController인지다.
    bool HasPlayerController() const noexcept override;

    // 조종하는 Controller의 PlayerState다(없으면 null).
    ObjectHandle PlayerStateHandle() const noexcept {
        return playerState_.Handle();
    }

    // 입력이 켜져 있는지다(UE bInputEnabled — 기본 참).
    // PlayerController::EnableInput·DisableInput이 바꾼다. 꺼지면 이 Pawn의 InputComponent들은 입력
    // 스택에 들지 않는다(InputActions 5.5절).
    bool IsInputEnabled() const noexcept {
        return inputEnabled_;
    }

    // PlayerController가 Possess할 때 만든 플레이어 입력 컴포넌트다(없으면 null — UnPossess가
    // 파괴).
    ObjectHandle PlayerInputComponent() const noexcept {
        return playerInputComponent_;
    }

    // 맵 배치(OpenWorld populate 중 Spawn)였는지다. 전환 정리는 배치한 Pawn을 지우지
    // 않는다(21.3절).
    bool IsPlacedInWorld() const noexcept {
        return placedInWorld_;
    }

    // 바라보는 회전이다: Controller가 있으면 그 controlRotation(UE도 위임), 없으면 root 회전(root도
    // 없으면 0).
    Rotator<double> GetControlRotation() noexcept;

    // UE APawn::GetViewRotation: control rotation이다(관전 분기는 없다 — 26.2절).
    bool TryGetViewRotation(Rotator<double>& out) noexcept override {
        out = GetControlRotation();
        return true;
    }

    // root Primitive의 canCharacterStepUpOn이 Owner가 아니면 그 값, 아니면 참이다(UE
    // APawn::CanBeBaseForCharacter — Pawn.cpp:241, Docs/Design/EngineRuntime 35.2절).
    bool CanBeBaseForCharacter(ObjectHandle pawn) const noexcept override;

    // --- 조종 회전(Docs/Design/EngineRuntime 35.2절 — UE APawn bUseControllerRotation*) ---

    // control rotation의 해당 성분으로 Pawn을 돌리는지다(기본 셋 다 거짓 — Character는 yaw 참).
    bool UsesControllerRotationPitch() const noexcept {
        return useControllerRotationPitch_;
    }

    bool UsesControllerRotationYaw() const noexcept {
        return useControllerRotationYaw_;
    }

    bool UsesControllerRotationRoll() const noexcept {
        return useControllerRotationRoll_;
    }

    void SetUseControllerRotation(bool pitch, bool yaw, bool roll) noexcept {
        useControllerRotationPitch_ = pitch;
        useControllerRotationYaw_ = yaw;
        useControllerRotationRoll_ = roll;
    }

    // 쓰는 성분만 control rotation으로 바꿔 root를 돌린다(UE FaceRotation — Pawn.cpp, 회전만 sweep
    // — UE SetActorRotation). PlayerController가 control rotation을 정한 뒤 부른다. 셋 다 거짓이면
    // 아무것도 하지 않는다.
    virtual void FaceRotation(const Rotator<double>& controlRotation, double deltaSeconds) noexcept;

    // 연결을 건다(Controller::OnPossess가 부른다 — UE PossessedBy): Owner = controller →
    // controller· PlayerState 연결 → OnPossessed → 바뀌었으면 OnControllerChanged.
    void PossessedBy(ObjectHandle controller, ObjectHandle playerState) noexcept;

    // 연결을 푼다(Controller::OnUnPossess가 부른다 — UE UnPossessed): PlayerState·Owner·controller
    // 해제 → OnUnpossessed → OnControllerChanged.
    void UnPossessed() noexcept;

    // Possess 마지막 단계다(UE DispatchRestart): OnRestart를 부른다.
    void Restart() noexcept;

    // --- 이동 입력(Docs/Design/EngineRuntime 34.6절 — UE APawn, Pawn.cpp:810–872) ---

    // 이번 프레임 이동 입력(월드 방향 × scale — 단위 벡터가 최대 세기)을 더한다(UE
    // AddMovementInput). 이동 컴포넌트가 있으면 그 AddInputVector, 없으면 직접 쌓는다. force가
    // 아니면 Controller가 이동 입력을 무시할 때 버린다. 비유한 값은 무시한다.
    //
    // 사용 예(입력 바인딩):
    //   pawn.AddMovementInput(Vec3d(1.0, 0.0, 0.0), axis);   // 앞으로 axis 세기
    void AddMovementInput(const Vec3d& worldDirection, double scale = 1.0,
                          bool force = false) noexcept;

    // Sparks가 부르는 위의 함수다(scale 1, force 없음 — 언어에 기본 인자가 없다). 길이 1이 이동
    // 컴포넌트의 최대 속도다.
    //
    // 사용 예(Sparks):
    //   AddMovement(GetForwardVector() * axis.X);
    ROCKS_FUNCTION(ScriptCallable) void AddMovement(const Vec3d& direction) noexcept;

    // 쌓인(아직 소비하지 않은) 이동 입력이다(UE GetPendingMovementInputVector).
    const Vec3d& PendingMovementInputVector() const noexcept {
        return controlInputVector_;
    }

    // 마지막으로 소비한 이동 입력이다(UE GetLastMovementInputVector).
    const Vec3d& LastMovementInputVector() const noexcept {
        return lastControlInputVector_;
    }

    // 쌓인 입력을 돌려주고 비운다(UE ConsumeMovementInputVector — 이동 컴포넌트가 있으면 그쪽).
    Vec3d ConsumeMovementInputVector() noexcept;

    // Controller가 있고 그 Controller가 이동 입력을 무시하는지다(UE IsMoveInputIgnored).
    bool IsMoveInputIgnored() const noexcept;

    // 컴포넌트 순서로 처음 PawnMovementComponent다(없으면 null — UE GetMovementComponent).
    ObjectHandle MovementComponentHandle() const noexcept;

    // Pawn을 멈춘다(UE APawn::TurnOff — Docs/Design/WorldSettings 3.4.1절): Actor 충돌을 끄고,
    // 이동 컴포넌트가 있으면 즉시 멈추고 Tick을 끄고, 모든 컴포넌트의 물리 시뮬레이션을 끈다. UE의
    // 복제 켬은 네트워크 단계다. 월드 경계 밖 처리(OutsideWorldBounds)가 쓴다.
    //
    // 사용 예:
    //   pawn.TurnOff();   // 죽은 Pawn을 그 자리에 남긴다
    virtual void TurnOff() noexcept;

    // 월드 경계 밖 처리다(UE APawn::OutsideWorldBounds — Docs/Design/WorldSettings 3.4.4절). 처리
    // 중 다시 들어오면 아무것도 하지 않는다. Controller가 PlayerController가 아니면(없음 포함)
    // 파괴한다. 아니면 Controller에서 떼고(조종 중이면 PawnPendingDestroy) TurnOff → 게임 숨김 →
    // LifeSpan Clamp(initialLifeSpan, 0.1, 1)이다.
    void OutsideWorldBounds() noexcept override;

    // 이 Pawn이 navmesh 생성에 관여하는지다(UE bCanAffectNavigationGeneration — 기본 거짓,
    // Docs/Design/Navigation 4.6절 NV2a). 값은 UpdateNavigationRelevance가 컴포넌트에 전한다.
    bool CanAffectNavigationGeneration() const noexcept {
        return canAffectNavigationGeneration_;
    }

    // 값을 바꾸고 컴포넌트에 전한다(UE SetCanAffectNavigationGeneration). force면 같은 값이어도
    // 전한다.
    void SetCanAffectNavigationGeneration(bool affect, bool force = false) noexcept;

    // --- 눈 높이·경로 agent(Docs/Design/EngineRuntime 39.2절 — UE APawn INavAgentInterface) ---

    // Actor 위치에서 눈까지 높이(cm)다(UE BaseEyeHeight — 기본 64).
    float BaseEyeHeight() const noexcept {
        return baseEyeHeight_;
    }

    // 오류: 비유한 값은 InvalidArgument(값은 그대로).
    Result<void> SetBaseEyeHeight(float height) noexcept;

    // 지금 눈 높이(cm)다. 기본은 baseEyeHeight, Character는 웅크렸으면 웅크린 눈 높이다(UE
    // RecalculateBaseEyeHeight가 값을 바꾸는 대신 읽을 때 고른다).
    virtual double EyeHeight() const noexcept {
        return static_cast<double>(baseEyeHeight_);
    }

    // 눈 위치다: Actor 위치 + (0, 0, EyeHeight())(UE GetPawnViewLocation — Pawn.cpp:355).
    Vec3d PawnViewLocation() const noexcept;

    // 눈 위치(PawnViewLocation)와 view rotation(Controller가 있으면 그 control rotation, 없으면
    // root 회전)이고 참이다(UE APawn::GetActorEyesViewPoint — Docs/Design/AiRuntime 9.3절).
    bool ActorEyesViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept override;

    // 자기 경로 추종 컴포넌트, 없으면 Controller의 것이다(Docs/Design/AiRuntime 10.2절 AID62 — UE
    // NavLinkProxy::ResumePathFollowing의 찾기).
    ObjectHandle PathFollowingAgent() const noexcept override;

    // 이 Pawn이 서 있는 이동 base 컴포넌트다(UE GetMovementBaseInterfaceData — 기본 null).
    // Character는 캐릭터 이동의 MovementBase다. IsBasedOnActor가 이 컴포넌트의 소유 Actor를 base
    // Actor로 본다(PhysicsModule 11.4.1절). 값은 이동이 바닥을 찾을 때마다 바뀐다.
    //
    // 사용 예(움직이는 바닥 위인지):
    //   const ObjectHandle base = pawn.MovementBaseComponent();
    //   const bool onPlatform = !base.IsNull() && base == platformComponent;
    virtual ObjectHandle MovementBaseComponent() const noexcept {
        return {};
    }

    // 이동 base 컴포넌트의 소유 Actor가 other면 참, 아니면 Actor::IsBasedOnActor(부착)다(UE
    // APawn::IsBasedOnActor — Pawn.cpp:1258, Docs/Design/PhysicsModule 11.4.1절).
    bool IsBasedOnActor(ObjectHandle other) const noexcept override;

    // 경로 찾기에 쓰는 agent 위치다: Actor 위치 − (0, 0, EyeHeight())(UE GetNavAgentLocation —
    // Pawn.h:336). Character는 발 위치다.
    virtual Vec3d NavAgentLocation() const noexcept;

    // movingActor가 이 Pawn에게 갈 때 목표 위치에 더할 offset이다(UE GetMoveGoalOffset — 기본 0).
    virtual Vec3d MoveGoalOffset(ObjectHandle movingActor) const noexcept {
        (void)movingActor;
        return Vec3d();
    }

    // movingActor가 이 Pawn에 닿았는지 판정할 목표 offset·반경·반 높이다(UE GetMoveGoalReachTest —
    // Pawn.cpp:1203): offset 0, 반경·반 높이는 SimpleCollisionCylinder(cm).
    virtual void MoveGoalReachTest(ObjectHandle movingActor, const Vec3d& moveOffset,
                                   Vec3d& goalOffset, double& goalRadius,
                                   double& goalHalfHeight) const noexcept;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // --- 사용자 hook ---
    virtual void OnPossessed(ObjectHandle) noexcept {
    }

    virtual void OnUnpossessed() noexcept {
    }

    virtual void OnControllerChanged(ObjectHandle, ObjectHandle) noexcept {
    }

    // 조종을 시작한 직후다. 서버와 클라이언트 모두 OnStart보다 먼저 온다. 접속하는 동안 이미 잡고
    // 있던 첫 Pawn만 클라이언트에서 OnStart 뒤에 올 수 있다(GameNetworking 6.65절).
    virtual void OnRestart() noexcept {
    }

    // canAffectNavigationGeneration을 컴포넌트의 canEverAffectNavigation에 전한다(UE
    // UpdateNavigationRelevance — 기본은 아무것도 하지 않는다, Character는 capsule). 컴포넌트
    // 초기화 뒤(OnFrameworkPostAwake — UE PostInitializeComponents)와 setter가 부른다.
    virtual void UpdateNavigationRelevance() noexcept {
    }

    // 사용자 hook: PlayerController가 Possess해 플레이어 입력 컴포넌트를 만든 직후(UE
    // SetupPlayerInputComponent). input.Bindings()에 액션을 바인딩한다. 컴포넌트는 UnPossess가
    // 파괴한다.
    virtual void OnSetupPlayerInput(InputComponent&) noexcept {
    }

    // instigator가 없으면 자기로 둔다(UE APawn::PreInitializeComponents — MakeNoise 등의 원인).
    Result<void> OnFrameworkPreAwake() noexcept final;
    // 배치 여부를 정하고 autoPossessAi가 맞으면 AiController를 만들어 Possess된다.
    Result<void> OnFrameworkPostAwake() noexcept final;
    // Controller에 알린다(UE DetachFromControllerPendingDestroy).
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

    // Controller가 있으면 PawnPendingDestroy로 알린다(UE DetachFromControllerPendingDestroy —
    // Controller가 이 Pawn을 조종 중일 때만 연결을 푼다).
    void DetachFromControllerPendingDestroy() noexcept;

    ROCKS_NATIVE() AutoPossessAi autoPossessAi = AutoPossessAi::PlacedInWorld;
    // 자동으로 만들 AiController 타입이다(비면 GameDirector의 aiControllerType → AiController).
    ROCKS_NATIVE() TypeId aiControllerType;

private:
    friend class Controller;
    friend class PlayerController;
    friend class PawnMovementComponent;

    // PlayerState의 거꾸로 가는 handle을 맞춘다(클라이언트).
    void OnPlayerStateReplicated(const WeakObjectRef<PlayerState>& previous) noexcept;
    void SetPlayerState(ObjectHandle playerState) noexcept;
    // 받은 조종이 끝났다: 입력 컴포넌트를 없애고 OnControllerChanged(controller, null)을 부르고
    // 쌓인 입력을 버린다. 다른 Controller가 이미 잡았으면 아무것도 하지 않는다.
    void ReleaseReceived(ObjectHandle controller) noexcept;
    void DestroyPlayerInput() noexcept;

    // UE Internal_AddMovementInput·Internal_ConsumeMovementInputVector다.
    void InternalAddMovementInput(const Vec3d& worldAccel, bool force) noexcept;
    Vec3d InternalConsumeMovementInputVector() noexcept;

    ROCKS_NATIVE() ObjectHandle controller_;
    // 월드 경계 밖 처리 중 표지다(UE bProcessingOutsideWorldBounds — 영속하지 않음).
    ROCKS_NATIVE() bool processingOutsideWorldBounds_ = false;
    ROCKS_NATIVE() ObjectHandle playerInputComponent_;
    ROCKS_NATIVE() bool inputEnabled_ = true;
    // 누구의 Pawn인지다. 모두가 받는다.
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, OnReplicated = "OnPlayerStateReplicated",
                   Name = "playerState")
    WeakObjectRef<PlayerState> playerState_;
    ROCKS_NATIVE() bool placedInWorld_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "useControllerRotationPitch", Edit, Category = "Pawn")
    bool useControllerRotationPitch_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "useControllerRotationYaw", Edit, Category = "Pawn")
    bool useControllerRotationYaw_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "useControllerRotationRoll", Edit, Category = "Pawn")
    bool useControllerRotationRoll_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "canAffectNavigationGeneration", Edit, Advanced,
                   Category = "Navigation",
                   Help = "Whether the pawn's collision affects navigation mesh generation.")
    bool canAffectNavigationGeneration_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "baseEyeHeight", Edit, Category = "Camera",
                   Units = "Centimeters", Help = "Height of the eyes above the actor location.")
    float baseEyeHeight_ = DefaultBaseEyeHeight;
    // 이동 입력이다(UE ControlInputVector·LastControlInputVector — 영속하지 않음).
    ROCKS_NATIVE() Vec3d controlInputVector_;
    ROCKS_NATIVE() Vec3d lastControlInputVector_;
};

} // namespace rocks
