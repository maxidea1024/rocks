#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameScreenState.h>
#include <Gameplay/PlayerInputInterceptor.h>
#include <Gameplay/PlayerSceneView.h>
#include <Input/InputState.h>
#include <Input/TouchGestureRecognizer.h>
#include <Input/MotorValues.h>
#include <InputActions/Haptics/HapticPlayer.h>
#include <InputActions/InputActionBindings.h>
#include <InputActions/PlayerActionInput.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Pointer/PointerHit.h>
#include <World/Pointer/PointerTarget.h>
#include <World/Streaming/StreamingSourcePriority.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/Streaming/StreamingSourceShape.h>

namespace rocks {

class ScreenHitTarget;
struct ScreenPointer;

// 로컬 플레이어의 Controller다(UE APlayerController, 20.5절). GameDirector Login이 만들고
// LocalPlayer와 양방향으로 잇는다(SetPlayer). PlayerState·CameraDirector를 만들고 Spectating으로
// 시작하며 Possess하면 Playing이 된다. OnTick은 엔진이 닫고 입력 스냅숏 → 제스처 → 입력 액션
// 평가·전달(ActionInput·ActionBindings — Docs/Design/InputActions 5.1절) → OnPlayerTick(pause 중
// 생략) → OnControllerTick 순으로 부른다(UE PlayerTick·Tick). pause 중에도 Tick하고 입력 액션도
// 전달한다.
//
// 사용 예(파생):
//   void OnPlayerTick(const TickContext&) noexcept override {
//       if (PlayerInput().WasPressed(input::Key::Space)) { ... }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API PlayerController : public Controller, public IStreamingSourceProvider {
    ROCKS_GENERATED_BODY()

public:
    explicit PlayerController(Allocator& allocator) noexcept;
    ~PlayerController() noexcept override;

    // UE bIsPlayerController(APlayerController 생성자).
    bool IsPlayerController() const noexcept override {
        return true;
    }

    // KillZ 아래로 떨어져도 아무것도 하지 않는다(UE APlayerController::FellOutOfWorld —
    // Controller는 위치로 죽지 않는다, Docs/Design/WorldSettings 3.4.4절).
    void FellOutOfWorld() noexcept override {
    }

    // ---- 서버의 콘솔(Docs/Design/GameNetworking 8.18절) ----

    // 콘솔 한 줄의 최대 byte 수와, 서버의 답 하나의 최대 byte 수다.
    static constexpr uint32 MaxServerCommandBytes = 1024;
    static constexpr uint32 MaxServerReplyBytes = 16'000;

    // 서버에서 콘솔 줄을 돌려 달라고 한다(SendServerCommand로 부른다). 서버는 확인된 계정의 권한을
    // 보고, 결과를 ShowServerReply로 돌려준다. 콘솔에서는 net.server.exec가 이것을 부른다.
    //
    // 사용 예(관리자 화면의 단추):
    //   controller.SendServerCommand("net.kick 3 Too many team kills");
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10)
    void RunServerCommand(ROCKS_PARAMETER(NetMaxCount = 1024) StringView line) noexcept;
    ROCKS_RPC_SENDER(SendServerCommand, PlayerController::RunServerCommand)

    // 서버의 답이다. 줄마다 로그에 쓰므로 콘솔 화면에 보인다.
    ROCKS_FUNCTION(Rpc = "OwnerClient", Reliable)
    void ShowServerReply(ROCKS_PARAMETER(NetMaxCount = 16000) StringView text) noexcept;
    ROCKS_RPC_SENDER(SendServerReply, PlayerController::ShowServerReply)

    // ---- 월드 스트리밍 소스(Docs/Design/WorldStreaming 2.6.3절) ----

    // 참이면 이 플레이어가 보는 자리 둘레의 셀을 읽는다(UE bEnableStreamingSource).
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Loads streaming cells around what this player looks at.")
    bool streamingSourceEnabled = true;
    // 거짓이면 셀을 준비만 하고 World에 편입하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Activates the cells. When off, cells are only loaded.")
    bool streamingSourceShouldActivate = true;
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Lets the game wait when cells around this player load too slowly.")
    bool streamingSourceShouldBlockOnSlowStreaming = true;
    // 작을수록 이 플레이어의 셀을 먼저 읽는다(StreamingSourcePriority).
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Cells of a source with a lower value load first.")
    uint8 streamingSourcePriority = StreamingSourcePriority::Normal;
    // 비면 격자 로드 범위 구 하나다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Shapes that pick cells. Empty uses the loading range of each grid.")
    Array<StreamingSourceShape> streamingSourceShapes;

    // 보는 대상의 눈 시점(없으면 조종 Pawn의 것, 그것도 없으면 StreamingOrigin)에 소스 하나를 낸다.
    // 이 프로세스가 조종하거나 권한이 있을 때만이다. 셋 다 없으면 내지 않는다.
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override;

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return Handle();
    }

    bool IsPlayerView() const noexcept override {
        return true;
    }

    // 볼 것도 조종할 Pawn도 없는 동안 셀을 읽을 World 자리(cm)를 정한다(권한 쪽 — 클라이언트는
    // 받는다). RestartPlayer가 시작 자리로, 조종을 잡고 놓는 것이 그때 Pawn의 자리로 정하므로, Pawn
    // 없이 시작하는 게임(관전자)만 부르면 된다. 정하지 않으면 그동안 둘레의 셀을 읽지 않는다. 오류:
    // 권한이 없거나 유한하지 않으면 InvalidArgument.
    //
    // 사용 예(GameDirector 파생의 OnPostLogin에서 관전석 둘레를 읽힌다):
    //   (void)playerController.SetStreamingOrigin(Vec3d(0.0, 0.0, 5000.0));
    Result<void> SetStreamingOrigin(const Vec3d& location) noexcept;

    // 정한 적이 없으면 거짓이고 자리는 0이다.
    bool HasStreamingOrigin() const noexcept {
        return hasStreamingOrigin_;
    }

    const Vec3d& StreamingOrigin() const noexcept {
        return streamingOrigin_;
    }

    // SetStreamingOrigin이 자리를 받은 횟수다. 같은 자리로 다시 정한 것도 안다. 권한 쪽에만 있다.
    uint32 StreamingOriginCount() const noexcept {
        return streamingOriginCount_;
    }

    // 카메라가 갱신된 적이 있으면 카메라 시점, 아니면 보는 대상(없으면 조종 Pawn)의 눈 시점이다.
    bool PlayerViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept override;

    // ---- 화면에서 World 가리키기(Docs/Design/TouchInput.ko.md 5.5절) ----

    // 손가락이 닿고 떨어진 것을 그 자리의 Actor와 컴포넌트에 알린다(UE bEnableTouchEvents).
    ROCKS_PROPERTY(Edit, Category = "Pointer",
                   Help = "Sends pointer pressed and released events to what a finger touches in "
                          "the world.")
    bool enableTouchEvents = true;
    // 닿은 손가락이 가리키는 것이 바뀔 때 알린다(UE bEnableTouchOverEvents). 닿은 손가락마다
    // 프레임에 한 번 판정한다.
    ROCKS_PROPERTY(Edit, Category = "Pointer",
                   Help = "Sends pointer entered and left events while a finger moves over the "
                          "world.")
    bool enableTouchOverEvents = false;
    // clickKeys를 누르고 놓은 것을 커서 자리의 Actor와 컴포넌트에 알린다(UE bEnableClickEvents).
    ROCKS_PROPERTY(Edit, Category = "Pointer",
                   Help = "Sends pointer pressed and released events to what is under the mouse "
                          "cursor.")
    bool enableClickEvents = false;
    // 커서가 가리키는 것이 바뀔 때 알린다(UE bEnableMouseOverEvents). 프레임에 한 번 판정한다.
    ROCKS_PROPERTY(Edit, Category = "Pointer",
                   Help = "Sends pointer entered and left events for what is under the mouse "
                          "cursor.")
    bool enableMouseOverEvents = false;
    // 커서 자리를 누르는 키의 저장 이름이다(input::InputKeyName, UE ClickEventKeys). 비면 왼쪽
    // 마우스 단추다.
    ROCKS_PROPERTY(Edit, Category = "Pointer", EnableIf = "enableClickEvents",
                   Help = "Keys that click what is under the cursor. Empty uses the left mouse "
                          "button.")
    Array<String> clickKeys;
    ROCKS_PROPERTY(Edit, Category = "Pointer",
                   Help = "Trace channel that finds what the pointer is over.")
    CollisionChannel clickTraceChannel = CollisionChannel::Visibility;
    // 화면에서 쏜 광선의 길이(cm)다(UE HitResultTraceDistance).
    ROCKS_PROPERTY(Edit, Category = "Pointer", Units = "Centimeters", Min = 0,
                   Help = "How far from the camera the pointer reaches.")
    double hitResultTraceDistance = 100000.0;

    // 지금 화면의 시점이다(LocalPlayer의 것을 엔진 프레임마다 받는다). 장면을 그리지 않으면
    // null이다.
    const PlayerSceneView* SceneView() const noexcept {
        return hasSceneView_ ? &sceneView_ : nullptr;
    }

    // 시점을 넣는다(null이면 비운다). GameInstanceClient가 프레임마다 부른다.
    void SetSceneView(const PlayerSceneView* view) noexcept;

    // 화면의 pixel을 지나는 광선이다(UE DeprojectScreenPositionToWorld). 시점이 없으면 거짓이다.
    bool DeprojectScreenPosition(Vec2 pixel, Vec3d& start, Vec3d& direction) const noexcept;
    // World 자리가 화면의 어디인지다(UE ProjectWorldLocationToScreen). 시점이 없거나 원근 시점의
    // 카메라 뒤면 거짓이다.
    bool ProjectWorldLocation(const Vec3d& world, Vec2& pixel) const noexcept;
    // 화면의 pixel이 가리키는 처음 막는 것을 찾는다(UE GetHitResultAtScreenPosition).
    // traceComplex는 삼각형 형상으로 판정할지다. 파괴 대기 중인 것은 지나친다. 시점이 없거나,
    // pixel이 이 플레이어의 자리 밖이거나, 막는 것이 없으면 거짓이다. 게임 스레드 전용이다.
    //
    // 사용 예(커서가 가리키는 바닥으로 이동):
    //   HitResult hit;
    //   if (controller.HitResultUnderCursor(QueryFilter::ByChannel(CollisionChannel::Visibility),
    //                                       false, hit)) {
    //       MoveTo(hit.impactPoint);
    //   }
    bool HitResultAtScreenPosition(Vec2 pixel, const QueryFilter& filter, bool traceComplex,
                                   HitResult& hit) const noexcept;
    // 커서 자리다. 커서 자리를 모르면 거짓이다.
    bool HitResultUnderCursor(const QueryFilter& filter, bool traceComplex,
                              HitResult& hit) const noexcept;
    // 닿아 있는 손가락의 자리다. 닿아 있지 않으면 거짓이다.
    bool HitResultUnderFinger(uint32 finger, const QueryFilter& filter, bool traceComplex,
                              HitResult& hit) const noexcept;

    // 마우스 커서의 자리다(UE GetMousePosition). 게임 화면 왼쪽 위가 (0, 0)인 pixel이고, 화면을
    // 나눠도 화면 전체 기준이다. PlayerInput()과 달리 메뉴나 게임 UI가 입력을 가져간 동안에도
    // 맞는다. 커서 자리를 모르면(커서가 화면을 벗어남, 화면이 없음, 이 기기의 플레이어가 아님)
    // 거짓이고 x·y를 바꾸지 않는다. 값은 프레임 시작의 것이다. 게임 스레드 전용이다.
    //
    // 사용 예(화면에서 커서가 있는 비율):
    //   float x = 0.0f;
    //   float y = 0.0f;
    //   int32 width = 0;
    //   int32 height = 0;
    //   controller.GetViewportSize(width, height);
    //   if (controller.GetMousePosition(x, y) && width > 0 && height > 0) {
    //       Aim(x / static_cast<float>(width), y / static_cast<float>(height));
    //   }
    bool GetMousePosition(float& x, float& y) const noexcept;
    // 게임 화면 전체의 pixel 크기다(UE GetViewportSize). 화면을 나눠도 이 플레이어의 자리가 아니라
    // 전체다(자리는 SceneView()의 rectSize다). 화면이 없으면(헤드리스·서버, 배치 전, 이 기기의
    // 플레이어가 아님) 둘 다 0이다.
    void GetViewportSize(int32& x, int32& y) const noexcept;

    // 연결된 Player다(엔진 Registry handle, 없으면 null — 접속 끊김). 클라이언트에서는 OnStart 때
    // 아직 없을 수 있다. OnStart에서 찾지 말고 ControllerComponent::OnReceivedPlayer를 쓴다.
    ObjectHandle PlayerHandle() const noexcept {
        return player_;
    }

    // 서버에서 접속한 사람의 것이면 거짓이다. 연결이 끊긴 뒤에도 거짓이다. 클라이언트 World의 것은
    // Player와 잇기 전에도 참이다(자기 것만 복제된다 — Docs/Design/EngineRuntime 44.6절).
    bool IsLocalController() const noexcept override {
        return !remote_;
    }

    // 이번 프레임 입력 스냅숏이다(TickPlayerInput이 입력 원천에서 복사한다 — 원천이 없으면 빈
    // 상태). 가로채는 쪽(AddInputInterceptor)이 숨긴 키는 없다.
    const input::InputState& PlayerInput() const noexcept {
        return playerInput_;
    }

    // interceptor가 매 프레임 입력을 게임보다 먼저 보게 한다. 부르는 차례는 더한 차례다.
    // interceptor는 뺄 때까지 살아 있어야 한다. PlayerController가 재생성되면 새 객체에 다시
    // 더한다. 오류: 이미 있음(AlreadyExists), 가로채는 중(WrongContext), 할당 실패(OutOfMemory).
    Result<void> AddInputInterceptor(PlayerInputInterceptor& interceptor) noexcept;
    // 오류: 없음(NotFound), 가로채는 중(WrongContext).
    Result<void> RemoveInputInterceptor(PlayerInputInterceptor& interceptor) noexcept;

    ObjectHandle CameraDirectorHandle() const noexcept {
        return cameraDirector_;
    }

    // --- 시점 입력·카메라 대상(Docs/Design/EngineRuntime 37.3·37.5절) ---

    // 시점 회전 입력(도)을 모은다(UE AddPitchInput·AddYawInput·AddRollInput). 시점 입력 무시
    // 중이면 더하지 않는다. 다음 회전 갱신(OnTick)이 CameraDirector ProcessViewRotation으로 control
    // rotation에 더하고, 매 Tick 끝에 0이 된다(pause 중에도 — 재개 때 몰아 들어가지 않는다).
    void AddPitchInput(double degrees) noexcept;
    void AddYawInput(double degrees) noexcept;
    void AddRollInput(double degrees) noexcept;

    // 이번 Tick에 모은 시점 입력이다.
    const Rotator<double>& RotationInput() const noexcept {
        return rotationInput_;
    }

    // CameraDirector SetViewTarget으로 넘긴다(UE SetViewTargetWithBlend). CameraDirector가 없으면
    // 아무것도 하지 않는다.
    void SetViewTargetWithBlend(ObjectHandle target, const ViewTargetBlend& blend = {}) noexcept;

    // 참(기본)이면 Possess는 view target을 Pawn으로, UnPossess는 자신으로 바꾼다(UE
    // bAutoManageActiveCameraTarget). 거짓이면 view target을 건드리지 않는다.
    bool AutoManageActiveCameraTarget() const noexcept {
        return autoManageActiveCameraTarget_;
    }

    void SetAutoManageActiveCameraTarget(bool manage) noexcept {
        autoManageActiveCameraTarget_ = manage;
    }

    // LocalPlayer와 잇는다(UE SetPlayer — GameInstance Login이 부른다). source는 그 LocalPlayer의
    // 입력 원천이다(null이면 입력 없음). gamepad는 그 LocalPlayer의 패드 번호(ControllerId)다.
    // userSettings는 그 LocalPlayer의 키 설정이다(입력 액션 평가기에 붙는다 — null이면 없음,
    // ClearPlayer 전까지 살아 있어야 한다). 스냅숏을 비운다.
    void SetPlayer(ObjectHandle localPlayer, const input::InputState* source, uint32 gamepad,
                   input::InputUserSettings* userSettings = nullptr) noexcept;

    // 접속한 사람과 잇는다(서버 — GameInstance::LoginPlayer가 부른다). 이 프로세스의 입력은
    // 쓰지 않는다.
    void SetRemotePlayer(ObjectHandle player) noexcept;

    // 이 플레이어의 입력 액션 평가기다(컨텍스트 추가·주입 — Docs/Design/InputActions 4절). OnTick이
    // 평가한다.
    //
    // 사용 예:
    //   (void)controller.ActionInput().AddContext(Move(bundle), 0);
    input::PlayerActionInput& ActionInput() noexcept {
        return actionInput_;
    }

    const input::PlayerActionInput& ActionInput() const noexcept {
        return actionInput_;
    }

    // ---- 에셋 컨텍스트(Docs/Design/InputActions 5.4절) ----

    // lease의 InputContext 에셋을 모아 평가기에 넣고, 성공하면 언제나 lease를 가져간다(UE
    // AddMappingContext — 호출자의 lease는 빈다). 같은 에셋을 다시 넣으면 AddContext의 같은 id
    // 규칙(우선순위 바꿈·등록 횟수)을 따르고, 쥔 lease는 받은 새 lease로 바꾼다(옛 lease를 놓는다).
    // 실패하면 상태와 lease가 그대로다. 에셋이 쥔 컨텍스트 id에 ActionInput()을 직접 쓰는 것
    // (UpdateContext, 같은 id AddContext)은 계약 위반이다(5.4절).
    //
    // 사용 예:
    //   auto lease = assets.LoadBlocking(request, "Game.DefaultInput");
    //   if (lease) {
    //       (void)controller.AddInputContext(assets, Move(lease.Value()), 0);
    //   }
    //
    // 컨텍스트 id는 AssetId다. 오류: 끝난 PlayerController(OnFrameworkEndPlay 뒤)·ActionInput에
    // 직접 넣은 bundle이 이미 쓰는 id·검증 실패는 InvalidArgument, 회수·무효 lease는 StaleHandle,
    // 대표 에셋이 InputContext가 아니면 TypeMismatch, 할당 실패는 OutOfMemory다. 게임
    // 스레드(AssetManager 소유 스레드) 전용이다.
    Result<void> AddInputContext(AssetManager& assets, AssetLease&& context, int32 priority,
                                 const input::ContextOptions& options = {}) noexcept;

    // 쥔 에셋 컨텍스트를 뺀다(UE RemoveMappingContext). 평가기에서 빠지면(등록 횟수를 세는
    // 컨텍스트면 횟수가 0이 될 때) lease를 놓는다. 쥐지 않은 에셋(끝난 칸 포함)은 NotFound다. 게임
    // 스레드 전용이다.
    //
    // 사용 예:
    //   (void)controller.RemoveInputContext(menuContextAsset);
    Result<void> RemoveInputContext(AssetId asset,
                                    const input::ContextOptions& options = {}) noexcept;

    // 쥔 lease로 다시 모아 UpdateContext한다(에셋 데이터를 바꾼 뒤 — 우선순위·등록 횟수 그대로).
    // 오류: 쥐지 않은 에셋 NotFound, 회수된 lease StaleHandle, 그 밖은 AddInputContext의
    // 모으기·검증 오류다. 실패하면 평가기 사본이 그대로다. 게임 스레드 전용이다. 모든 플레이어에
    // 퍼뜨리려면 GameplayWorldSubsystem::RefreshInputContext.
    //
    // 사용 예:
    //   (void)controller.RefreshInputContext(assets, gameplayContextAsset, true);
    Result<void> RefreshInputContext(AssetManager& assets, AssetId asset,
                                     bool forceImmediately = false) noexcept;

    // 에셋 컨텍스트를 쥐고 있고 그 칸이 끝나지 않았으면 참이다. ActionInput에서 직접 뺐거나 뺀 뒤
    // 같은 id를 다시 넣은 칸(평가기 칸 세대가 다르다)은 거짓이다(lease는 다음 Add·Remove·Refresh나
    // OnTick 평가 전에 놓는다). 게임 스레드 전용이다.
    bool HasInputContext(AssetId asset) const noexcept;

    // ---- 입력 스택(Docs/Design/InputActions 5.5절) ----

    // component(InputComponent)를 입력 스택에 넣는다(UE PushInputComponent). 이미 있으면 빼고 다시
    // 넣는다. 뒤에서부터 priority가 같거나 작은 첫 항목 바로 뒤 자리다. 스택은 매 틱 priority로
    // 다시 정렬해 전달한다.
    //
    // 오류: InputComponent가 아니면 TypeMismatch, 없는 handle StaleHandle, 파괴 대기 Destroyed,
    // 할당 실패 OutOfMemory(스택 그대로). 게임 스레드 전용이다.
    Result<void> PushInputComponent(ObjectHandle component) noexcept;

    // component를 스택에서 빼고 그 값 바인딩을 0으로 한다(UE PopInputComponent — 값 0은 Rocks가
    // 더한 것, 5.5절). 빠진 층은 같은 틱 남은 전달도 받지 않는다. 없었으면 거짓이다.
    bool PopInputComponent(ObjectHandle component) noexcept;

    bool IsInputComponentInStack(ObjectHandle component) const noexcept;

    // actor의 입력을 켠다(UE AActor::EnableInput — World는 Gameplay 아래라 여기 둔다). actor의 첫
    // 살아 있는 InputComponent를 쓰고 없으면 만들어 Push하고 그 handle을 돌려준다. 이
    // PlayerController가 조종하는 Pawn이면 Push하지 않고 그 Pawn의 입력을 켠다(UE
    // APawn::EnableInput — 돌려주는 handle은 Pawn의 플레이어 입력 컴포넌트, 없으면 null). actor가
    // 이 PlayerController 자신이면 PlayerController 층을 켠다(UE APlayerController::EnableInput —
    // null handle).
    //
    // 사용 예:
    //   auto component = controller.EnableInput(door);
    //
    // 오류: 이 World의 Actor가 아니면 StaleHandle, 파괴 대기 Destroyed, 다른 Controller가
    // 조종하거나 Controller가 없는 Pawn은 InvalidArgument, 컴포넌트 추가·Push 오류는 그대로다.
    Result<ObjectHandle> EnableInput(ObjectHandle actor) noexcept;

    // actor의 입력을 끈다(UE AActor::DisableInput). 조종하는 Pawn이면 그 Pawn의 입력을 끄고, 이
    // PlayerController 자신이면 PlayerController 층을 끈다. 아니면 그 Actor 소유의 InputComponent를
    // 모두 이 스택에서 뺀다. 오류는 EnableInput과 같다(컴포넌트 오류 없음).
    Result<void> DisableInput(ObjectHandle actor) noexcept;

    // PlayerController 층(ActionBindings)이 켜져 있는지다(UE bInputEnabled — 기본 참).
    bool IsInputEnabled() const noexcept {
        return inputEnabled_;
    }

    // 입력 스택에서 PlayerController 층의 priority다(UE PC_InputComponent0의 기본 Priority).
    static constexpr int32 ControllerLayerPriority = 0;

    // 이 플레이어의 액션 바인딩이다(UE UEnhancedInputComponent — 5.1절). OnTick이 평가 뒤 전달한다.
    // 입력 스택의 PlayerController 층이다(ControllerLayerPriority, 막지 않음 — 5.5절).
    input::InputActionBindings& ActionBindings() noexcept {
        return actionBindings_;
    }

    // 입력 액션 평가에 쓰는 패드 번호다.
    uint32 InputGamepad() const noexcept {
        return gamepad_;
    }

    // 이 플레이어의 게임패드 진동이다(UE ClientPlayForceFeedback·PlayDynamicForceFeedback —
    // Docs/Design/InputActions 6.2절). OnTick이 입력 액션 전달 뒤 합성한다.
    //
    // 사용 예:
    //   input::HapticParams params;
    //   params.tag = "Hit";
    //   (void)controller.Haptics().PlayHapticEffect(hitEffect, params);
    input::HapticPlayer& Haptics() noexcept {
        return haptics_;
    }

    // 이번 틱에 합성한 모터 값이다(6.3절 — LocalPlayer가 없으면 0). 호스트가 프레임 끝에 이
    // 플레이어의 패드 번호(InputGamepad)로 GamepadBackend::SetMotors에 넘긴다.
    const input::MotorValues& MotorOutput() const noexcept {
        return motorOutput_;
    }

    // 진동 설정 input.haptic_scale·input.enable_haptics를 넣는다(GameInstance가 프레임마다
    // 부른다 — 설정 문맥이 없으면 기본 1·켬).
    void ApplyHapticSettings(float scale, bool enabled) noexcept {
        hapticScale_ = scale;
        hapticsEnabled_ = enabled;
    }

    // 입력 원천만 바꾼다(GameInstance::SetLocalPlayerInput).
    void SetInputSource(const input::InputState* source) noexcept {
        inputSource_ = source;
        gestures_.Reset();
    }

    // 게임 화면의 상태를 넣는다(GameInstance::SetGameScreen이 부른다).
    void SetGameScreen(const GameScreenState& screen) noexcept {
        gameScreen_ = screen;
    }

    // 터치 제스처 인식(Pinch·Rotate·Flick — Docs/Design/TouchInput.ko.md 5.1절)을 켜고 끈다. 명시로
    // 정하면 설정 input.enable_gesture_recognizer(기본 꺼짐 — UE bEnableGestureRecognizer)보다
    // 우선한다. 켜면 TickPlayerInput 단계에서 입력 스냅숏 다음에 돈다. 끄면 진행 중인 제스처를
    // 지운다.
    //
    // 사용 예:
    //   controller.SetGestureRecognizerEnabled(true);
    //   if (controller.Gesture(input::TouchGesture::Pinch).active) { ... }
    void SetGestureRecognizerEnabled(bool enabled) noexcept {
        gestureRecognizerExplicit_ = true;
        SetGestureRecognition(enabled);
    }

    // 명시 설정을 지우고 설정 값을 따르게 한다.
    void UseGestureRecognizerSetting() noexcept {
        gestureRecognizerExplicit_ = false;
    }

    // 설정 값을 넣는다(GameInstance가 프레임마다 부른다). 명시로 정했으면 무시한다.
    void ApplyGestureRecognizerSetting(bool enabled) noexcept {
        if (!gestureRecognizerExplicit_) {
            SetGestureRecognition(enabled);
        }
    }

    bool IsGestureRecognizerEnabled() const noexcept {
        return gestureRecognizerEnabled_;
    }

    // 이번 프레임 제스처 상태다(인식이 꺼져 있으면 늘 비어 있다).
    const input::TouchGestureValue& Gesture(input::TouchGesture gesture) const noexcept {
        return gestures_.Gesture(gesture);
    }

    // 이 플레이어의 게임 UI를 화면에서 숨긴다(기본 보임). 화면 Widget, 화면에 붙은 월드 Widget,
    // 화면 터치 조작이 사라지고, 전체 화면 층은 숨긴 플레이어가 하나라도 있으면 사라진다. 디버그
    // 글자와 장면에 놓인 Widget은 남는다. 게임 창이 프레임마다 읽는다. 스크린샷이나 디버그 화면에
    // 쓴다. (Docs/Design/GameplayDebugger 5.4절)
    //
    // 사용 예:
    //   controller.SetGameUiHidden(true);   // UI 없이 찍는다
    void SetGameUiHidden(bool isHidden) noexcept {
        isGameUiHidden_ = isHidden;
    }

    bool IsGameUiHidden() const noexcept {
        return isGameUiHidden_;
    }

    // 받은 조종이 어디까지 이어졌는지다(net.player — Docs/Design/GameNetworking 6.65절). 서버에서는
    // 번호와 횟수만 뜻이 있다.
    struct PossessionView {
        // 이 플레이어의 몇 번째 PlayerController인지(잇지 않았으면 0)와 조종한 횟수다.
        uint32 serial = 0;
        uint16 possessCount = 0;
        // 연결해 둔 Pawn과, 게임에 조종한다고 알린 Pawn이다.
        ObjectHandle linkedPawn;
        ObjectHandle announcedPawn;
        // 이쪽 사람과 이어져 조종을 알리는 중이다.
        bool isPlaying = false;
    };

    PossessionView ViewPossession() const noexcept;

    // Player 연결을 끊는다(LocalPlayer 제거, 접속한 사람의 퇴장). 끊긴 PlayerController는 파괴될 때
    // Pawn도 지운다(UE PawnLeavingGame).
    void ClearPlayer() noexcept {
        player_ = {};
        hasSceneView_ = false;
        gameScreen_ = {};
        inputSource_ = nullptr;
        gamepad_ = 0;
        actionInput_.SetUserSettings(nullptr);
        // 플레이어가 없으면 진동을 내지 않는다(효과는 남는다 — UE Player == nullptr).
        motorOutput_ = {};
        playerReady_ = false;
    }

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 사용자 hook: 입력 해석(UE PlayerTick). pause 중에는 불리지 않는다.
    virtual void OnPlayerTick(const TickContext&) noexcept {
    }

    // 사용자 hook: Tick 본문(UE Tick). pause 중에도 불린다(ctx.paused로 pause 해제 입력 처리).
    virtual void OnControllerTick(const TickContext&) noexcept {
    }

    void OnUnPossess() noexcept override;
    void BeginControl(ObjectHandle pawn) noexcept override;
    void EndControl() noexcept override;
    void LinkReplicated(ObjectHandle ending) noexcept final;
    void ReleaseReplicated() noexcept final;

    bool HasPlayer() const noexcept override {
        return !player_.IsNull();
    }

private:
    friend class ControllerComponent;
    friend class GameDirector;
    friend class GameInstance;
    friend class GameplayWorldSubsystem;
    // 시험이 서버의 번호와 받은 값을 바로 쓴다(Private/ReceivedPlayTestAccess.h — Tests/ 전용).
    friend struct detail::ReceivedPlayTestAccess;

    // --- 받은 조종(클라이언트 — Docs/Design/GameNetworking 6.65절) ---

    // 한 번에 되풀이하는 상한이다. hook이 조종을 계속 바꾸는 경우를 끊는다.
    static constexpr uint32 MaxPossessionRounds = 8;

    void OnPlayerSerialReplicated() noexcept {
        LinkReplicated({});
    }

    // 서버가 이 플레이어의 몇 번째 PlayerController인지 적는다(1부터).
    void SetPlayerSerial(uint32 serial) noexcept;
    // Player와 잇고 참가를 알린 뒤 GameInstance가 부른다. 이때부터 조종을 게임에 알린다.
    void BeginReplicatedPlay() noexcept;
    // 이어야 할 Pawn이다. 끝나는 중이거나 없으면 null이다.
    ObjectHandle ReceivedPawn() const noexcept;
    // 연결과 Tick 간선을 받은 값에 맞춘다. 게임 코드를 부르지 않는다.
    void LinkReceivedPawn() noexcept;
    // 잇고 알린다. hook 안에서 다시 불리면 잇기만 하고, 알리기는 바깥의 것이 잇는다.
    void SyncPossession() noexcept;
    void AnnouncePossession() noexcept;
    void AnnounceRelease() noexcept;
    void AnnounceControl(ObjectHandle previous, ObjectHandle pawn) noexcept;
    // ticket번째로 알리는 pawn을 계속 알려도 되는지다. hook이 조종을 바꾸거나 둘 가운데 하나를
    // 없앴으면 거짓이다.
    bool IsAnnouncing(uint32 ticket, ObjectHandle pawn) const noexcept;

    // 붙은 ControllerComponent를 기억한다(등록·해제 때 컴포넌트가 부른다 —
    // Docs/Design/ModularGameplay 2.3절). 오류: 할당 실패.
    Result<void> AddControllerComponent(ObjectHandle component) noexcept;
    void RemoveControllerComponent(ObjectHandle component) noexcept;
    // 붙은 컴포넌트에 OnReceivedPlayer를 부른다. Player와 PlayerController·PlayerState가 서로 다
    // 이어진 뒤 GameInstance가 부른다. hook이 플레이어를 떼거나 내보내면 멈춘다.
    void NotifyReceivedPlayer() noexcept;
    // 붙은 컴포넌트에 OnPlayerTick을 부른다.
    void TickControllerComponents(const TickContext& context) noexcept;

    // 이번 프레임의 마우스와 손가락을 가리킨 것에 알린다(OnTick — 입력 스냅숏 뒤).
    void DispatchPointers() noexcept;
    // asksScreen이면 화면에 그린 눌림 영역에 먼저 묻는다.
    void DispatchFinger(uint32 finger, bool canPoint, bool asksScreen) noexcept;
    void DispatchMouse(bool canPoint, bool asksScreen) noexcept;
    struct MouseDispatch;
    // clickKeys(비면 왼쪽 단추)의 누름과 놓음을 커서 자리에 알린다.
    void DispatchClicks(const MouseDispatch& mouse) noexcept;
    // key가 이번 프레임에 눌리거나 놓였으면 커서 자리에 알린다.
    void DispatchClickKey(input::InputKey key, const MouseDispatch& mouse) noexcept;
    // 이 World의 눌림 영역을 판정하는 쪽이다. 없으면 null이다. 사건을 받은 게임 코드가 떼거나 바꿀
    // 수 있으므로 부를 때마다 다시 찾는다.
    ScreenHitTarget* FindScreenHitTarget() const noexcept;
    // key를 눌림 영역에 누른다. 참이면 Actor에 누름을 보내지 않는다.
    bool PressScreenKey(input::InputKey key, const ScreenPointer& pointer) noexcept;
    // 마우스와 모든 손가락이 누르거나 가리키던 눌림 영역을 끝낸다. 영역이 가져간 누름의 놓음은 그
    // 뒤에도 Actor에 가지 않는다.
    void CancelScreenHits() noexcept;
    // 가리키고 있던 것에 나감을 보내고 비운다.
    void LeavePointer(PointerTarget& target, PointerHitSource source, uint32 finger) noexcept;
    void LeavePointers() noexcept;
    PointerHit TracePointer(PointerHitSource source, uint32 finger, Vec2 pixel) const noexcept;

    // 스트리밍 소스의 자리와 방향이다. 볼 것도 정한 자리도 없으면 거짓이다.
    bool StreamingSourceViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept;
    // actor의 자리를 StreamingOrigin으로 한다. 권한이 없거나 루트가 없으면 그대로 둔다.
    void NoteStreamingOrigin(ObjectHandle actor) noexcept;

    // 쥔 에셋 컨텍스트 하나다(5.4절 — UE AppliedInputContextData가 컨텍스트를 쥐는 역할).
    // 평가기의 컨텍스트 id는 asset 값이다(InputContext::EffectiveId).
    struct AppliedInputAsset {
        AssetId asset;
        // 넣을 때 평가기 칸의 세대다(PlayerActionInput::ContextSerial — 다르면 끝난 칸).
        uint64 serial = 0;
        AssetLease lease;
    };

    // asset을 쥔 칸의 index다(없으면 inputAssets_.Size()).
    usize FindInputAsset(AssetId asset) const noexcept;
    // 그 칸이 아직 평가기의 같은 칸인지다(세대 비교).
    bool IsInputAssetLive(const AppliedInputAsset& entry) const noexcept;
    // 끝난 칸(평가기에서 빠졌거나 다른 칸이 된 컨텍스트)의 lease를 놓는다.
    void ReleaseRemovedInputAssets() noexcept;
    // 쥔 컨텍스트를 모두 평가기에서 빼고 lease를 놓는다(OnFrameworkEndPlay).
    void ReleaseInputAssets() noexcept;

    // 입력 스택 층이 어디서 왔는지다(같은 틱 재검사 기준 — 5.5절).
    enum class InputLayerSource : uint8 {
        // 조종하는 Pawn의 InputComponent.
        Pawn,
        // PlayerController 층(ActionBindings — component는 null).
        Controller,
        // PushInputComponent로 넣은 것.
        Stack
    };

    // 입력 스택 층 하나다.
    struct InputLayer {
        ObjectHandle component;
        int32 priority = 0;
        InputLayerSource source = InputLayerSource::Controller;
    };

    // 이번 틱의 스택을 쌓아 위층부터 전달한다(5.5절).
    void DispatchInputStack() noexcept;
    // 스택 쌓기: Pawn → PlayerController 층 → Push한 것, priority 안정 정렬. 할당 실패로 층을
    // 빠뜨렸으면 거짓이다(들어간 층은 그대로 쓴다).
    bool BuildInputLayers() noexcept;
    // 조종하는 Pawn의 InputComponent들을 inputLayers_ 뒤에 붙인다(플레이어 입력 컴포넌트 먼저 —
    // UE :2683-2693, Push 스택에 든 것·파괴 대기는 뺀다). 할당 실패면 거짓이다.
    bool AppendPawnInputComponents(ObjectHandle pawn) noexcept;
    // actor의 components를 actorComponents_에 옮긴다(World With 밖에서 돌기 위해). 할당 실패면
    // 거짓이다.
    bool CopyActorComponents(ObjectHandle actor) noexcept;
    // 그 층을 이번 틱 지금 전달해도 되는지다(앞 층의 콜백이 Pop·파괴·UnPossess·입력 끄기를 했을 수
    // 있다 — UE EvaluateInputDelegates의 IsValid 대응).
    bool IsInputLayerLive(const InputLayer& layer) noexcept;
    // actor의 첫 살아 있는 InputComponent다(없으면 null, 할당 실패 OutOfMemory).
    Result<ObjectHandle> FindLiveInputComponent(ObjectHandle actor) noexcept;
    // Possess한 Pawn에 플레이어 입력 컴포넌트를 만들고 hook을 부른다.
    void SetupPawnInput(ObjectHandle pawn) noexcept;
    // 시점 입력으로 control rotation을 갱신하고 조종 Pawn을 돌린다(UE UpdateRotation — 37.5절).
    void UpdateRotation(double deltaSeconds) noexcept;
    // 이 플레이어의 자리에서 느끼는 월드의 진동이다(InputActions 10.5절).
    input::MotorValues WorldMotorValues() noexcept;
    // actor가 이 PlayerController가 조종하는 Pawn인지(참) 본다. Pawn이 아니면 거짓, 다른
    // Controller가 조종하거나 Controller가 없는 Pawn은 InvalidArgument다.
    Result<bool> IsOwnPawn(ObjectHandle actor) noexcept;

    void SetGestureRecognition(bool enabled) noexcept {
        if (enabled != gestureRecognizerEnabled_) {
            gestureRecognizerEnabled_ = enabled;
            gestures_.Reset();
        }
    }

protected:
    void OnTick(const TickContext& context) noexcept final;
    Result<void> OnFrameworkPostAwake() noexcept final;
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

private:
    ROCKS_NATIVE() input::InputState playerInput_;
    ROCKS_NATIVE() const input::InputState* inputSource_ = nullptr;
    ROCKS_NATIVE() Array<PlayerInputInterceptor*> inputInterceptors_;
    // inputInterceptors_를 돌고 있다.
    ROCKS_NATIVE() bool interceptingInput_ = false;
    // 눌림 영역에 누름을 알린 마우스 키다. 놓음을 받지 못한 키를 찾아 끝낸다.
    ROCKS_NATIVE() Array<input::InputKey> screenKeys_;
    // 눌림 영역이 누름을 가져간 마우스 키와 손가락(bit)이다. 놓을 때까지 남아 Actor에 놓음을
    // 막는다.
    ROCKS_NATIVE() Array<input::InputKey> takenKeys_;
    ROCKS_NATIVE() uint32 takenFingers_ = 0;
    ROCKS_NATIVE() bool isGameUiHidden_ = false;
    ROCKS_NATIVE() input::TouchGestureRecognizer gestures_;
    ROCKS_NATIVE() bool gestureRecognizerEnabled_ = false;
    ROCKS_NATIVE() bool gestureRecognizerExplicit_ = false;
    ROCKS_NATIVE() input::PlayerActionInput actionInput_;
    ROCKS_NATIVE() input::InputActionBindings actionBindings_;
    ROCKS_NATIVE() input::HapticPlayer haptics_;
    ROCKS_NATIVE() input::MotorValues motorOutput_;
    ROCKS_NATIVE() float hapticScale_ = 1.0f;
    ROCKS_NATIVE() bool hapticsEnabled_ = true;
    ROCKS_NATIVE() uint32 gamepad_ = 0;
    // 입력 액션 평가가 실패하고 있다(경고를 실패가 이어지는 동안 한 번만 남긴다).
    ROCKS_NATIVE() bool inputEvaluationFailing_ = false;
    ROCKS_NATIVE() PlayerSceneView sceneView_;
    ROCKS_NATIVE() bool hasSceneView_ = false;
    ROCKS_NATIVE() GameScreenState gameScreen_;
    // 모르는 clickKeys 이름을 한 번 알렸다.
    ROCKS_NATIVE() bool warnedClickKey_ = false;
    // 마우스와 손가락마다 지금 가리키는 것이다(들어옴을 보낸 대상).
    ROCKS_NATIVE() PointerTarget mouseTarget_;
    ROCKS_NATIVE() PointerTarget fingerTargets_[input::MaxTouches];
    ROCKS_NATIVE() ObjectHandle player_;
    // 접속한 사람의 PlayerController다(SpawnPlayerController가 켜고 연결이 끊겨도
    // 그대로다).
    ROCKS_NATIVE() bool remote_ = false;
    // 한 플레이어의 PlayerController가 재생성되는 동안 둘이 함께 있을 수 있다. 받는 쪽은 가장 큰
    // 것을 쓴다. 플레이어와 잇지 않은 것은 0이다.
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, OnReplicated = "OnPlayerSerialReplicated",
                   Name = "playerSerial")
    uint32 playerSerial_ = 0;
    // 재생성은 편집에 없는 ReadOnly 필드를 옮기지 않으므로 RemapRegenerationHandles가 옮긴다.
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Name = "hasStreamingOrigin")
    bool hasStreamingOrigin_ = false;
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Name = "streamingOrigin")
    Vec3d streamingOrigin_{};
    ROCKS_NATIVE() uint32 streamingOriginCount_ = 0;
    // 이어 둔 Pawn과, 게임에 조종한다고 알린 Pawn이다.
    ROCKS_NATIVE() ObjectHandle linkedPawn_;
    ROCKS_NATIVE() ObjectHandle announcedPawn_;
    // 끝나는 중이라고 알려 온 Pawn이다. 그것을 놓는 동안만 있다.
    ROCKS_NATIVE() ObjectHandle endingPawn_;
    ROCKS_NATIVE() uint16 announcedCount_ = 0;
    // announcedPawn_이 바뀔 때마다 는다. hook 뒤에 달라졌으면 남은 hook을 부르지 않는다.
    ROCKS_NATIVE() uint32 announceTicket_ = 0;
    ROCKS_NATIVE() bool playerReady_ = false;
    ROCKS_NATIVE() bool releasing_ = false;
    ROCKS_NATIVE() bool syncingPossession_ = false;
    ROCKS_NATIVE() bool resyncPossession_ = false;
    ROCKS_NATIVE() ObjectHandle cameraDirector_;
    // 이번 Tick에 모은 시점 입력이다(UE RotationInput).
    ROCKS_NATIVE() Rotator<double> rotationInput_;
    ROCKS_PROPERTY(Name = "autoManageActiveCameraTarget", Edit, Category = "Camera")
    bool autoManageActiveCameraTarget_ = true;
    ROCKS_NATIVE() Array<AppliedInputAsset> inputAssets_;
    // Push한 InputComponent(넣은 자리 순 — UE CurrentInputStack).
    ROCKS_NATIVE() Array<ObjectHandle> inputStack_;
    // 전달 작업 배열이다(이번 틱 층·층 사이 소비·Actor 컴포넌트 목록 — 용량을 다시 쓴다).
    ROCKS_NATIVE() Array<InputLayer> inputLayers_;
    ROCKS_NATIVE() Array<Guid> stackConsumed_;
    ROCKS_NATIVE() Array<ObjectHandle> actorComponents_;
    // 붙은 ControllerComponent다(붙은 순).
    ROCKS_NATIVE() Array<ObjectHandle> controllerComponents_;
    // 이번 Tick에 OnPlayerTick을 받을 사본이다(용량을 다시 쓴다).
    ROCKS_NATIVE() Array<ObjectHandle> tickedComponents_;
    // 로그인 hook이 플레이어를 내보내 달라고 했다(로그인이 끝나면 GameInstance가 내보낸다).
    ROCKS_NATIVE() bool playerLeaving_ = false;
    // PlayerController 층이 켜져 있다(UE bInputEnabled).
    ROCKS_NATIVE() bool inputEnabled_ = true;
    // 스택 쌓기가 할당 실패로 층을 빠뜨리고 있다(오류를 실패가 이어지는 동안 한 번만 남긴다).
    ROCKS_NATIVE() bool inputStackFailing_ = false;
    // OnFrameworkEndPlay가 lease를 놓은 뒤다(새 에셋 컨텍스트를 받지 않는다).
    ROCKS_NATIVE() bool inputAssetsClosed_ = false;
};

} // namespace rocks
