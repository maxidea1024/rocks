#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <Gameplay/GameScreenState.h>
#include <Gameplay/LocalPlayer.h>
#include <InputActions/ActionNameDictionary.h>
#include <Object/ObjectRefArray.h>
#include <Platform/AppLifecycle.h>
#include <World/WorldTypes.h>

namespace rocks {

class GameInstance;

// GameInstance와 수명을 같이하는 Subsystem의 기반이다(UE UGameInstanceSubsystem, Docs/Design/
// EngineRuntime 16.3절 ERD11). GameInstance OnInit 뒤 마지막에 초기화하고, 종료 때 LocalPlayer를
// 모두 지운 뒤 역순으로 정리한다. 게임 World 안에서는 GetGameInstanceSubsystem<T>(world)로 찾는다.
// Initialize·Deinitialize가 받는 GameInstance는 그 호출 동안만 빌린 것이다(포인터를 남기지 않는다).
//
// 사용 예:
//   class SaveSlots final : public GameInstanceSubsystem {
//   public:
//       Result<void> Initialize(GameInstance&) noexcept override { return Load(); }
//   };
//   const GameInstanceSubsystemType types[] = {
//       MakeSubsystemType<GameInstanceSubsystem, SaveSlots>("SaveSlots")};
//   // GameInstanceConfig::subsystems = types;
class GameInstanceSubsystem {
public:
    virtual ~GameInstanceSubsystem() = default;

    virtual Result<void> Initialize(GameInstance&) noexcept {
        return Result<void>::Success();
    }

    virtual void Deinitialize(GameInstance&) noexcept {
    }

    // OpenWorld가 게임 World(Game·Tryout)를 만들고 권한을 정한 뒤, 맵을 준비하기 전이다(Docs/
    // Design/EngineRuntime 44.4절). World는 Initialized이고 아직 GameInstance::CurrentWorld가
    // 아니다. map은 여는 맵이고 그 글은 이 호출 동안만 유효하다. 실패하면 OpenWorld가 NetworkAttach
    // 단계 실패로 끝난다. 이 안의 OpenWorld는 Busy다.
    virtual Result<void> OnWorldOpening(GameInstance&, World&, const MapDesc&) noexcept {
        return Result<void>::Success();
    }

    // GameInstance가 World를 끝내기 바로 앞에 초기화 역순으로 부른다(World 전환과 GameInstance
    // 종료 — Docs/Design/GameNetworking 6.22절). World의 Actor와 Player가 모두 살아 있고 Logout은
    // 아직 돌지 않았다. 게임 코드가 World::EndPlay나 Engine::DestroyWorld를 직접 부르면 오지
    // 않는다. 그래서 여기서 하는 정리는 OnWorldClosing도 되풀이해야 한다(이미 했으면 건너뛴다).
    // GameInstance::CurrentWorld는 아직 이 World다. 여기서 World를 파괴하면 OnWorldClosing이 바로
    // 오고 남은 Subsystem의 OnWorldEnding은 부르지 않는다. 이 안의 OpenWorld는 Busy다.
    //
    // 사용 예(살아 있는 객체로 마지막 상태를 보낸다):
    //   void OnWorldEnding(GameInstance&, World& world) noexcept override { FlushAll(world); }
    //   void OnWorldClosing(GameInstance&, World&) noexcept override { ReleaseIfNotFlushed(); }
    virtual void OnWorldEnding(GameInstance&, World&) noexcept {
    }

    // 성공한 OnWorldOpening마다 한 번, 초기화 역순으로 부른다: World의 EndPlay 뒤 파괴 앞이거나,
    // 여는 데 실패해 버리기 앞이다. 누가 World를 직접 파괴했으면 World는 이미 Destroyed이고
    // 저장소만 유효하다. 시작하지 않은 World(서버의 시작을 기다리던 클라이언트, 열다가 실패)면
    // Actor가 아직 살아 있다. world 참조를 여기서 놓는다. 이 안의 OpenWorld는 Busy다.
    virtual void OnWorldClosing(GameInstance&, World&) noexcept {
    }

    // 플레이어(로컬이거나 접속한 사람)가 게임 World의 PlayerController와 이어졌다. Player와
    // PlayerState가 모두 이어지고 컴포넌트가 ControllerComponent::OnReceivedPlayer를 받은 바로
    // 뒤이며, Pawn은 아직 없다(GameDirector::PostLogin이 만든다). 초기화 순서로 부른다. 나갈 때의
    // 짝은 없다. PlayerController가 World에서 사라진다(Docs/Design/EngineRuntime 44.4절).
    //
    // 사용 예:
    //   void OnPlayerJoined(GameInstance&, World& world, ObjectHandle controller) noexcept override
    //   {
    //       (void)world.With<PlayerController>(controller, [](PlayerController& player) noexcept {
    //           if (player.IsLocalController()) { ... }
    //       });
    //   }
    virtual void OnPlayerJoined(GameInstance&, World&, ObjectHandle) noexcept {
    }

    // 엔진 프레임마다 World Tick 앞에 부른다(OnEngineTick — 미룬 OpenWorld보다 앞). World가 없을
    // 때도 돈다. 이 안의 OpenWorld는 바로 실행된다.
    //
    // 사용 예:
    //   void OnInstanceTick(GameInstance& game) noexcept override {
    //       if (accepted_) { (void)game.OpenWorld(map_); }
    //   }
    virtual void OnInstanceTick(GameInstance&) noexcept {
    }

    // 앱 수명 이벤트다(GameInstance::OnAppLifecycleEvent보다 앞, 초기화 순). World가 없을 때도
    // 온다.
    virtual void OnAppLifecycleEvent(GameInstance&, platform::AppLifecycleEvent) noexcept {
    }
};

using GameInstanceSubsystemType = SubsystemType<GameInstanceSubsystem>;
using GameInstanceSubsystems = SubsystemCollection<GameInstanceSubsystem, GameInstance>;

namespace detail {

// GameInstance Subsystem 묶음과 World 바깥 조회 창의 context다. GameInstanceClient가 소유한다 —
// 엔진 Registry 객체(GameInstance) 밖에 둬서 World의 조회 창이 GameInstance를 빌리지 않고 읽게
// 하고, GameInstance를 정리한 뒤에도(Editor·Inactive World는 Shutdown 때까지 창이 열려 있다) 창이
// 닫힌 묶음만 보게 한다(Docs/Design/EngineRuntime 18.6절).
struct GameInstanceServices {
    explicit GameInstanceServices(Allocator& allocator) noexcept
        : subsystems(allocator), instanceSubsystems(allocator), localPlayerSubsystems(allocator),
          worldSubsystems(allocator), actionNames(allocator) {
    }

    Engine* engine = nullptr;
    // OnEngineStart가 정한 클래스다(TypeId 칸 또는 이름 칸 해석 — Docs/Design/EngineRuntime 40장
    // ERD133, 비면 기본 클래스).
    TypeId gameInstanceType;
    TypeId localPlayerType;
    TypeId defaultDirectorType;
    GameInstanceSubsystems subsystems;
    // GameInstance·LocalPlayer Subsystem 목록이다(설정 목록 + moduleSubsystems면 모듈 catalog —
    // Docs/Design/EngineRuntime 40장 ERD135). OnEngineStart가 채우고 묶음
    // 초기화·CreateLocalPlayer가 본다.
    Array<GameInstanceSubsystemType> instanceSubsystems;
    Array<LocalPlayerSubsystemType> localPlayerSubsystems;
    // OpenWorld가 만드는 World의 Subsystem 목록이다(설정 목록 + moduleSubsystems면 모듈 catalog +
    // GameplayWorldSubsystem). World가 Shutdown까지 Span을 쥐므로 client가 소유한다.
    Array<WorldSubsystemType> worldSubsystems;
    // 액션 이름 사전이다(Docs/Design/InputActions 8.5절 —
    // GameInstanceConfig::actionNameDirectories로 OnEngineStart가 GameInstance 생성 전에 빌드한다).
    input::ActionNameDictionary actionNames;
    // GameInstance Subsystem을 조회 창에 보이는지다(초기화 뒤 참, 정리 전에 거짓).
    bool visible = false;
};

} // namespace detail

// 월드 이름을 맵으로 바꾸는 함수다(GameInstance::FindMap — Docs/Design/EngineRuntime 44.10절
// ERD194). 모르는 이름이면 NotFound다. 돌려준 MapDesc의 글과 context는 GameInstance 수명 동안
// 살아 있어야 한다.
//
// 사용 예:
//   game.resolveMap = [](StringView name, void*) noexcept -> Result<MapDesc> {
//       if (name != StringView("Arena")) { return Result<MapDesc>::Failure(ErrorCode::NotFound); }
//       MapDesc map;
//       map.name = "Arena";
//       map.populate = &PopulateArena;
//       return Result<MapDesc>::Success(map);
//   };
using MapResolve = Result<MapDesc> (*)(StringView name, void* context) noexcept;

// GameInstanceClient의 설정이다(18.6절). Span·포인터가 가리키는 것은 client보다 오래 살아야 한다.
struct GameInstanceConfig {
    // 만들 GameInstance·LocalPlayer 클래스다(비면 기본 클래스). 엔진 TypeRegistry에 등록된
    // 타입이어야 한다(native 파생은 EngineConfig::registerTypes).
    TypeId gameInstanceType;
    TypeId localPlayerType;
    // 맵이 GameDirector 타입을 정하지 않을 때의 프로젝트 기본이다(비면 GameDirector — 19.3절).
    TypeId defaultDirectorType;
    // 위 세 클래스의 이름 칸이다(프로젝트 설정 값 — 타입 도구 이름 또는 TypeId 텍스트,
    // Docs/Design/EngineRuntime 40장 ERD133, UE FSoftClassPath). OnEngineStart가 GameInstance를
    // 만들기 전에 엔진 TypeRegistry로 해석한다(Base: GameInstance·LocalPlayer·GameDirector,
    // `none`은 기본 클래스). 같은 클래스의 TypeId 칸과 이름 칸이 함께 차 있으면 InvalidArgument,
    // 미등록 NotFound, 이름 형식·클래스 아님·Base 파생 아님 InvalidArgument이고 Error
    // 로그(칸·값·이유)와 함께 엔진 초기화가 실패한다(ERD134 — 기본 클래스로 대신하지 않는다). 비면
    // TypeId 칸을 쓴다.
    StringView gameInstanceClass;
    StringView localPlayerClass;
    StringView defaultDirectorClass;
    NetMode netMode = NetMode::Standalone;
    Span<const GameInstanceSubsystemType> subsystems;
    Span<const LocalPlayerSubsystemType> localPlayerSubsystems;
    // OpenWorld가 만드는 World의 WorldSubsystem 목록과 시간 정책이다.
    Span<const WorldSubsystemType> worldSubsystems;
    // 참이면 OnEngineStart가 적재된 모듈의 Subsystem catalog(WorldSubsystemCatalog·
    // GameInstanceSubsystemCatalog·LocalPlayerSubsystemCatalog — 엔진 모듈 로더의 호스트 서비스)를
    // 위 세 목록 뒤에 붙인다(Docs/Design/EngineRuntime 40장 ERD135 — UE처럼 적재된 모듈의
    // Subsystem 전부). catalog가 없으면 NotFound, 설정 목록과 catalog의 키가 겹치거나 catalog
    // 항목의 필수 의존이 합친 목록에 없으면 InvalidArgument이고 Error 로그와 함께 엔진 초기화가
    // 실패한다. 거짓(기본)이면 설정 목록만 쓴다. 수집은 OnEngineStart 한 번이다(그 뒤 catalog가
    // 바뀌어도 이 Engine은 그대로).
    bool moduleSubsystems = false;
    TimeStepPolicy timeStep;
    // StartGameInstance가 여는 기본 맵이다(이름이 비면 시작이 InvalidArgument — UE도 기본 맵이
    // 없으면 실패한다). 첫 LocalPlayer의 입력 장치 번호는 0이다.
    MapDesc defaultMap;
    // 시작할 때의 게임 화면 pixel 크기다. 기본 맵은 엔진 초기화 안에서 열려 호스트가
    // GameInstance::SetGameScreen을 부르기 전이므로, 창을 먼저 만든 호스트가 여기에 준다. (0, 0)은
    // 화면이 없거나 아직 모른다는 뜻이다. 음수면 OnEngineStart가 InvalidArgument로 실패한다.
    IntVec2 gameScreenSize;
    // 이름으로 여는 맵이다(서버가 알린 월드, 콘솔 명령). 없으면 defaultMap의 이름만 안다.
    MapResolve resolveMap = nullptr;
    void* resolveMapContext = nullptr;
    // 액션 이름 사전의 원천 폴더다(Docs/Design/InputActions 8.5절 — 보통 엔진·프로젝트·플러그인
    // `Config/InputActions`). OnEngineStart가 GameInstance를 만들기 전에 폴더마다 `*.json5`를 이름
    // 순으로 읽어 사전을 빌드한다(GameInstance::ActionNames). 없는 폴더는 건너뛴다(모두 없으면 빈
    // 사전). 원천 오류가 있으면 오류 목록을 Error 로그로 남기고 OnEngineStart가 InvalidArgument로
    // 실패한다(깨진 사전으로 게임을 돌리지 않는다).
    Span<const StringView> actionNameDirectories;
    // actionNameDirectories를 읽는 파일 시스템이다(빌림, 없으면 platform::PhysicalFileSystem()).
    platform::FileSystem* actionNameFiles = nullptr;
};

// 게임 세션 하나다(UE UGameInstance, 18.2절). 엔진 Registry의 리플렉션 객체로 Engine 수명 동안
// 살며 LocalPlayer 목록·GameInstance Subsystem 묶음·현재 게임 World를 가진다. World 전환
// (OpenWorld)을 넘어 유지된다. 게임은 파생 클래스로 hook을 재정의하고
// GameInstanceConfig::gameInstanceType으로 지정한다. GameInstanceClient가 만들고 hook을 부른다.
//
// 엔진 Registry 객체라 Borrow 범위에서만 쓴다: hook 안, Subsystem Initialize·Deinitialize 안,
// GameInstanceClient::WithInstance 안.
//
// 사용 예:
//   class MyGame final : public GameInstance {
//       ROCKS_NATIVE_TYPE(MyGame, GameInstance, 0x..., 0x...)
//   public:
//       explicit MyGame(Allocator& allocator) noexcept : GameInstance(allocator) {}
//   protected:
//       Result<void> OnPostInit() noexcept override {
//           auto* saves = GetSubsystem<SaveSlots>();   // Subsystem은 OnPostInit부터 있다
//           return saves != nullptr ? Result<void>::Success()
//                                   : Result<void>::Failure(ErrorCode::NotFound);
//       }
//   };
//
// 스레드: 엔진 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_GAMEPLAY_API GameInstance : public Object {
    ROCKS_GENERATED_BODY()

public:
    // allocator는 Registry allocator다(Object 생성 시 주입). 파생 클래스 생성자도 받아서 넘긴다.
    explicit GameInstance(Allocator& allocator) noexcept;
    virtual ~GameInstance() noexcept;

    Engine& GetEngine() const noexcept {
        return *engine_;
    }

    NetMode GetNetMode() const noexcept {
        return netMode_;
    }

    // 다음 OpenWorld부터 쓸 모드를 정한다(Standalone과 Client 사이 — 메뉴는 혼자 돌다가 접속하면
    // Client가 된다, ERD193). 도는 World의 권한은 바뀌지 않는다. 오류: 지금이나 받은 값이
    // Standalone·Client가 아니면 InvalidArgument, 새 World를 여는 중이면 Busy(옛 World를 닫는
    // OnWorldClosing까지는 된다).
    Result<void> SetNetMode(NetMode mode) noexcept;

    bool IsDedicatedServer() const noexcept {
        return netMode_ == NetMode::DedicatedServer;
    }

    // T 종류의 GameInstance Subsystem이다. OnPostInit부터 OnShutdown 뒤 정리 전까지 있다(없으면
    // nullptr). 포인터는 묶음이 정리될 때까지 유효하다.
    template <class T>
    T* GetSubsystem() const noexcept {
        return services_->subsystems.template Get<T>();
    }

    // 액션 이름 사전이다(Docs/Design/InputActions 8.5절 — 스크립트의 `Action("Gameplay.Jump")`가 이
    // 사전으로 액션 실효 id를 찾는다). OnInit부터 GameInstance가 정리될 때까지 같은 사전이다.
    // 읽기 전용이라 여러 스레드가 함께 읽는다.
    //
    // 사용 예:
    //   const input::ActionNameIndex jump = ActionNames().Find("Gameplay.Jump");
    const input::ActionNameDictionary& ActionNames() const noexcept {
        return services_->actionNames;
    }

    // 시작 때 생략한 GameInstance Subsystem이다(진단용).
    Span<const SkippedSubsystem> SkippedSubsystems() const noexcept {
        return services_->subsystems.Skipped();
    }

    // --- LocalPlayer(18.4절) ---

    // LocalPlayer를 만들어 목록 끝에 더하고 LocalPlayer Subsystem을 초기화한다(UE CreateLocalPlayer
    // → PlayerAdded). spawnPlayerController이고 현재 World가 Playing이며 GameDirector가 있으면 바로
    // Login한다(21.2절 8–9단계). 오류: DedicatedServer는 InvalidArgument(UE도 거부), 같은
    // controllerId가 있으면 AlreadyExists, 생성·Subsystem 초기화·Login 실패는 그 오류(만들지 않은
    // 것으로 되돌린다).
    //
    // 사용 예:
    //   auto second = CreateLocalPlayer(1);    // 두 번째 패드
    Result<ObjectHandle> CreateLocalPlayer(int32 controllerId,
                                           bool spawnPlayerController = true) noexcept;

    // LocalPlayer의 입력 원천을 바꾸고 현재 PlayerController에도 건다(20.8절). input은 다시 바꿀
    // 때까지 살아 있어야 한다(null이면 뗀다). 없는 handle은 NotFound다.
    Result<void> SetLocalPlayerInput(ObjectHandle player, const input::InputState* input) noexcept;

    // LocalPlayer의 화면에 그린 장면의 시점을 넣는다(Docs/Design/TouchInput.ko.md 5.5절). 호스트가
    // 장면을 그릴 때마다 부르고, 다음 엔진 프레임에 PlayerController가 받는다. 그리지 않는
    // 프레임에는 ClearLocalPlayerView로 비운다. 오류: 없는 handle NotFound, 유한하지 않거나 크기가
    // 0인 값 InvalidArgument(앞 값이 비워진다).
    Result<void> SetLocalPlayerView(ObjectHandle player, const PlayerSceneView& view) noexcept;
    Result<void> ClearLocalPlayerView(ObjectHandle player) noexcept;

    // 게임 화면의 크기와 마우스 커서를 넣는다(PlayerController::GetViewportSize·GetMousePosition이
    // 주는 값). 화면이 있는 호스트가 프레임마다 게임 틱 앞, 게임 UI가 입력을 거르기 앞에 부른다.
    // 장면을 그리지 않아도 부른다. 지금 PlayerController와 뒤에 로그인하는 PlayerController가 모두
    // 받는다. 첫 World가 열릴 때의 크기는 GameInstanceConfig::gameScreenSize다. 음수 크기나
    // 유한하지 않은 자리는 InvalidArgument다(앞 값이 남는다). 사용 예는 GameScreenState에 있다.
    Result<void> SetGameScreen(const GameScreenState& screen) noexcept;
    const GameScreenState& GameScreen() const noexcept {
        return gameScreen_;
    }

    // LocalPlayer를 목록에서 빼고 LocalPlayer Subsystem을 역순으로 정리한다(UE RemoveLocalPlayer →
    // PlayerRemoved). 뒤 LocalPlayer의 Index가 앞당겨진다. 없는 handle은 NotFound다.
    Result<void> RemoveLocalPlayer(ObjectHandle player) noexcept;

    uint32 LocalPlayerCount() const noexcept {
        return static_cast<uint32>(localPlayers_.View().Size());
    }

    // index번째 LocalPlayer handle이다. 범위 밖이면 null handle이다.
    ObjectHandle LocalPlayerAt(uint32 index) const noexcept {
        const Span<const ObjectHandle> players = localPlayers_.View();
        return index < players.Size() ? players[index] : ObjectHandle{};
    }

    // LocalPlayer(또는 T 파생)를 빌려 function을 부른다(World::With와 같은 반환 규칙).
    template <class T = LocalPlayer, class Function>
    auto WithLocalPlayer(ObjectHandle player, Function&& function) noexcept {
        return detail::WithEngineObject<T>(engine_->Objects(), player,
                                           static_cast<Function&&>(function));
    }

    // Player(LocalPlayer 또는 접속한 사람)를 빌려 function을 부른다(World::With와 같은 반환 규칙).
    template <class T = Player, class Function>
    auto WithPlayer(ObjectHandle player, Function&& function) noexcept {
        return detail::WithEngineObject<T>(engine_->Objects(), player,
                                           static_cast<Function&&>(function));
    }

    // player를 현재 World에 로그인시킨다: GameDirector::Login → PlayerController와 잇기 →
    // PlayerState에 이름·계정 → PostLogin(Docs/Design/EngineRuntime 44.5절). LocalPlayer는
    // OpenWorld와 CreateLocalPlayer가 스스로 부르므로 접속한 사람에게만 부르면 된다(SetJoinInfo
    // 뒤에). World Tick 밖이나 엔진 단계 콜백(NetReceive 등)에서 부른다. 로그인 hook 안의
    // OpenWorld는 다음 OnEngineTick으로 미룬다. 오류: 현재 World가 없거나 Playing이 아니거나
    // GameDirector가 없으면 NotReady, 이미 PlayerController가 있으면 AlreadyExists, 이 player의
    // 로그인 hook 안이면 Busy, hook이 player를 내보냈으면 Cancelled, 없는 player는 StaleHandle, 그
    // 밖은 Login의 오류(만든 것은 파괴하고 이으려던 PlayerState는 다시 간직한다).
    Result<void> LoginPlayer(ObjectHandle player) noexcept;

    // 구경만 하던 로컬 player를 게임에 들인다(GameDirector::StartSpectatorAt — Docs/Design/
    // EngineRuntime 19.9절). location과 rotation은 지금 보던 자리다. 들였으면 참이고, 구경만 하는
    // 플레이어가 아니면 거짓이다. World Tick 밖에서 부른다. Pawn을 만드는 동안 게임이 부른
    // OpenWorld는 LoginPlayer처럼 다음 OnEngineTick으로 미룬다. 오류: 현재 World가 없거나 Playing이
    // 아니거나 GameDirector가 없으면 NotReady, 없는 player는 StaleHandle.
    //
    // 사용 예(관전 화면의 참가 단추):
    //   (void)game.JoinSpectator(game.LocalPlayerAt(0), view.location, view.rotation);
    Result<bool> JoinSpectator(ObjectHandle player, const Vec3d& location,
                               const Rotator<double>& rotation) noexcept;

    // LoginPlayer로 들어온 접속자가 처음 상태를 다 받았다고 GameDirector::OnPlayerStarted에 알린다.
    // NetHost가 로그인마다 한 번 부른다. LocalPlayer는 로그인이 스스로 알린다. hook 안의
    // OpenWorld는 다음 OnEngineTick으로 미룬다. 오류: 현재 World에 로그인해 있지 않으면 NotReady,
    // 없는 player는 StaleHandle.
    Result<void> NotifyPlayerStarted(ObjectHandle player) noexcept;

    // player의 연결을 끊고 GameDirector::Logout을 부르고 PlayerState를 간직한 뒤 PlayerController와
    // Pawn을 파괴한다(파괴는 프레임 끝이다). 이 player의 로그인 hook 안이면 로그인이 끝날 때
    // 내보낸다. PlayerController가 없으면 아무것도 하지 않는다. 오류: 없는 player는 StaleHandle,
    // 서버에 접속한 World의 플레이어면 PermissionDenied(나가려면 NetHost::Disconnect를 부른다).
    Result<void> LogoutPlayer(ObjectHandle player) noexcept;

    // 첫 LocalPlayer를 서버에서 받은 PlayerController와 잇는다: LoginPlayer처럼 서로를 가리키게 한
    // 뒤 참가를 알리고(ControllerComponent::OnReceivedPlayer →
    // GameInstanceSubsystem::OnPlayerJoined) 받은 조종을 알린다(Docs/Design/GameNetworking 6.66절).
    // 서버가 PlayerController를 다시 만들었으면 새것과 잇는다. 그때 새것의 컴포넌트는
    // OnReceivedPlayer를 받지만 OnPlayerJoined는 Subsystem마다 World에서 한 번이다. 이미 이어져
    // 있으면 바뀐 PlayerState만 맞춘다. NetHost가 World Tick 밖에서 frame마다 부르므로 게임이 부를
    // 일은 없다. hook 안의 OpenWorld는 다음 OnEngineTick으로 미룬다. 오류: 현재 World가 아니거나
    // 권한이 있으면 InvalidArgument, 받은 PlayerController가 없으면 NotReady, LocalPlayer가 없으면
    // NotFound, 로그인 hook 안이면 Busy.
    Result<void> LinkReceivedPlayer(World& world) noexcept;

    // --- World(18.5절) ---

    // name이 가리키는 맵이다: GameInstanceConfig::resolveMap, 없으면 defaultMap(이름이 같을 때).
    // 모르는 이름은 NotFound다. 돌려준 글은 GameInstance 수명 동안 유효하다.
    Result<MapDesc> FindMap(StringView name) const noexcept;

    // 기본 맵이다(GameInstanceConfig::defaultMap — 접속을 마치고 돌아갈 곳 등).
    const MapDesc& DefaultMap() const noexcept {
        return config_->defaultMap;
    }

    // 맵을 연다(UE LoadMap): 현재 게임 World를 EndPlay(LevelTransition)로 끝내고 바로 파괴한 뒤 새
    // World를 만들어 map.prepare(주 예약) → GameDirector → map.populate(편입) → BeginPlay한다.
    // NetMode::Client의 게임 World는 BeginPlay하지 않고 Initialized로 둔다 — 서버의 시작을
    // GameplayWorldSubsystem::RequestReplicatedBeginPlay로 알리면 시작한다(44.6절). 엔진
    // 프레임 안(OnEngineTick 밖 — World Tick·loop hook)에서 부르면 요청을 기록하고 다음
    // OnEngineTick에서 실행한다(마지막 요청만 남고 덮어쓰면 Warning). 오류: 이름이 비거나 Engine이
    // Running이 아니거나 prepare만 있고 populate가 없으면 InvalidArgument, OpenWorld 실행 중(정리
    // hook 안)이면 Busy, 새 World 생성·prepare·Director·populate·BeginPlay 실패는 그 오류(prepare가
    // 주 Level을 주지 않았거나 populate가 편입하지 않았으면 InvalidArgument — 새 World를 정리하고
    // 현재 World는 없음이 된다, 이전 World는 이미 정리했다).
    Result<void> OpenWorld(const MapDesc& map) noexcept;

    // 현재 게임 World다(없으면 null). OpenWorld·종료까지, 또는 누가 Engine::DestroyWorld로 지울
    // 때까지 유효하다(파괴되면 EngineClient::OnWorldDestroyed가 비운다).
    World* CurrentWorld() const noexcept {
        return currentWorld_;
    }

    // 다음 OnEngineTick에서 실행할 OpenWorld 요청이 있는지다.
    bool HasPendingOpen() const noexcept {
        return hasPendingOpen_;
    }

    // OpenWorld가 만드는 World에 넣는 바깥 Subsystem 조회 창이다: GameInstance Subsystem →
    // GameInstance 계약 키(`SubsystemKeyOf<input::ActionNameDictionary>()` — ActionNames(), 16.7절)
    // → Engine::FindOuterObject(EngineSubsystem과 그 계약 키) 순이다(16.3절 ERD10). GameInstance
    // 계층은 GameInstance Subsystem 초기화 뒤부터 정리 전까지 보인다. 사전은 창 형식(void*) 때문에
    // const 없이 나가지만 받는 쪽은 `const input::ActionNameDictionary*`로 읽기만 한다(고치지
    // 않는다).
    OuterSubsystemLookup SubsystemLookup() const noexcept;

protected:
    // GameInstance Subsystem 초기화 전이다(UE ReceiveInit 자리). 실패하면 엔진 시작이 실패한다.
    virtual Result<void> OnInit() noexcept {
        return Result<void>::Success();
    }

    // GameInstance Subsystem 초기화 뒤, 첫 LocalPlayer 전이다(C++ 파생이 Super::Init() 뒤에 두던
    // 코드 자리). 실패하면 Subsystem을 정리하고 엔진 시작이 실패한다.
    virtual Result<void> OnPostInit() noexcept {
        return Result<void>::Success();
    }

    // GameDirector 타입을 마지막으로 바꾼다(UE OverrideGameModeClass — 19.3절). 받은 타입은 여는 쪽
    // 지정(MapDesc::directorType) → 맵 WorldSettings directorOverride → 프로젝트 기본 순으로 정한
    // 것이다. 셋 다 비어 GameDirector로 정하면 부르지 않는다(UE와 같다). 기본은 그대로 돌려준다.
    // 돌려준 타입도 GameDirector 파생이어야 한다(아니면 OpenWorld가 InvalidArgument).
    virtual TypeId OverrideDirectorType(TypeId type) noexcept {
        return type;
    }

    // 기본 맵을 연 뒤다(UE OnStart).
    virtual void OnStart() noexcept {
    }

    // 종료 때 현재 World를 EndPlay(Quit)로 끝낸 뒤, LocalPlayer·Subsystem 정리 전이다(UE Shutdown의
    // ReceiveShutdown 자리).
    virtual void OnShutdown() noexcept {
    }

    // 앱 수명 이벤트다(Docs/Design/AudioSystem 3.62.4절, UE ApplicationWillEnterBackgroundDelegate
    // 등). 모바일은 뒤로 간 앱을 알림 없이 끝낼 수 있으므로 EnteredBackground에서 저장한다. 이
    // 함수가 돌아온 뒤 게임 루프가 멈추니 저장은 이 안에서 끝낸다. 이 안의 OpenWorld는 다음
    // 프레임으로 미룬다.
    //
    // 사용 예:
    //   void OnAppLifecycleEvent(platform::AppLifecycleEvent event) noexcept override {
    //       if (event == platform::AppLifecycleEvent::EnteredBackground) { SaveProgress(); }
    //   }
    virtual void OnAppLifecycleEvent(platform::AppLifecycleEvent event) noexcept {
        static_cast<void>(event);
    }

private:
    friend class GameInstanceClient;

    // 미룬 요청을 지금 실행한다(OnEngineTick).
    Result<void> RunPendingOpen() noexcept;
    Result<void> OpenWorldNow(const MapDesc& map) noexcept;
    // 조건(19.3절)이 맞으면 GameDirector를 Spawn한다(타입 선택 → InitGame → FinishSpawning).
    // 타입은 유효 WorldSettings(prepare가 예약한 맵의 것)를 본다. stage는 실패한 단계 이름을
    // 받는다.
    Result<void> SpawnDirector(World& world, const MapDesc& map, const char*& stage) noexcept;
    // 현재 World를 reason으로 끝내고 파괴를 요청한다(없으면 아무것도 하지 않는다). 21.3절 정리를
    // 먼저 한다.
    void CloseCurrentWorld(EndPlayReason reason) noexcept;
    // 21.3절: PlayerController마다(등록 순서 — 접속한 사람 포함) Spawn된 Pawn → PlayerController를
    // 파괴 대기에 넣는다(EndPlay가 그 순서로 정리한다 — Logout 포함). 배치 Pawn은 남는다.
    void CleanupPlayers(World& world) noexcept;
    // 재생성 뒤 Player의 PlayerController·PlayerState(와 LocalPlayer의 owner_)를 옮기는 World
    // listener다(Docs/Design/EngineRuntime 41장 ERD139 — owner는 이 GameInstance).
    static uint32 RemapPlayers(void* owner, ActorRegenerationRemap remap, void* user) noexcept;
    Result<uint32> RemapPlayer(ObjectHandle player, ActorRegenerationRemap remap,
                               void* user) noexcept;
    // 현재 World에 listener를 붙이거나 뗀다(실패는 Warning).
    void AttachRegenerationListener(World& world) noexcept;
    void DetachRegenerationListener(World& world) noexcept;
    // World에 Login시킨다(Director가 없으면 아무것도 하지 않는다). hook이 player를 내보냈으면
    // 성공이고 left가 참이다.
    Result<void> LoginPlayer(World& world, ObjectHandle player, bool& left) noexcept;
    // Login → 잇기 → PostLogin이다. created는 만든 PlayerController다.
    Result<void> RunLogin(World& world, ObjectHandle director, ObjectHandle player,
                          ObjectHandle& created) noexcept;
    // LogoutPlayer의 본문이다. 받은 PlayerController와의 연결도 뗀다.
    Result<void> DetachPlayer(ObjectHandle player) noexcept;
    // PlayerController 쪽을 player와 잇는다. LocalPlayer면 입력 원천과 키 설정도 준다.
    Result<void> AttachPlayer(World& world, ObjectHandle player, ObjectHandle controller) noexcept;
    // 참가를 붙은 컴포넌트와, nextSubsystem번째부터의 Subsystem에 알린다. 앞의 hook이 플레이어를
    // 내보내면 멈춘다. nextSubsystem은 아직 알리지 않은 첫 번호가 된다.
    void NotifyPlayerJoined(World& world, ObjectHandle player, ObjectHandle controller,
                            uint32& nextSubsystem) noexcept;
    // world가 아직 현재 World이고 거기서 player가 그 PlayerController로 남아 있는지다.
    bool IsLoggedIn(World& world, ObjectHandle player, ObjectHandle playerController) noexcept;
    // 연결이 끊긴 PlayerController를 Logout시키고 파괴한다.
    Result<void> RemovePlayerController(World& world, ObjectHandle controller) noexcept;
    // 나갔거나 없어진 접속자를 목록에서 뺀다.
    void PruneRemotePlayers() noexcept;
    // 모든 Player의 PlayerController 연결을 비운다(World가 끝난다).
    void ForgetPlayerControllers() noexcept;
    // Subsystem의 OnWorldOpening을 초기화 순서로 부른다. 실패하면 성공한 것만 닫는다.
    Result<void> AttachSubsystems(World& world, const MapDesc& map) noexcept;
    // 호스트에 알리고(Engine::AnnounceWorldEnding), 붙은 World면 OnWorldEnding을 역순으로 부른다.
    void NotifyWorldEnding(World& world) noexcept;
    // 붙은 World면 OnWorldClosing을 역순으로 부른다(아니면 아무것도 하지 않는다).
    void DetachSubsystems(World& world) noexcept;
    void CloseSubsystems(World& world, usize count) noexcept;
    void TickSubsystems() noexcept;
    // 서버의 시작을 받은 클라이언트 World를 시작한다(OnEngineTick).
    void RunReplicatedBeginPlay() noexcept;
    // LocalPlayer를 모두 역순으로 지운다(종료·시작 실패 되돌림).
    void RemoveAllLocalPlayers() noexcept;
    Result<void> RemoveLocalPlayerAt(usize index) noexcept;

    ROCKS_NATIVE() Engine* engine_ = nullptr;
    ROCKS_NATIVE() const GameInstanceConfig* config_ = nullptr;
    ROCKS_NATIVE() detail::GameInstanceServices* services_ = nullptr;
    // LocalPlayer 목록이다(강한 GC 간선 — UE LocalPlayers 배열). Registry API로만 고친다.
    ROCKS_PROPERTY(ReadOnly, Name = "localPlayers") ObjectRefArray<LocalPlayer> localPlayers_;
    // 현재 World에 로그인한 접속자다(소유하지 않는다 — NetGame이 Player를 쥔다).
    ROCKS_NATIVE() Array<ObjectHandle> remotePlayers_;
    ROCKS_NATIVE() World* currentWorld_ = nullptr;
    // Subsystem이 OnWorldOpening을 받은 World다.
    ROCKS_NATIVE() World* attachedWorld_ = nullptr;
    ROCKS_NATIVE() String pendingName_;
    ROCKS_NATIVE() String pendingOptions_;
    ROCKS_NATIVE() MapDesc pendingMap_;
    ROCKS_NATIVE() NetMode netMode_ = NetMode::Standalone;
    ROCKS_NATIVE() GameScreenState gameScreen_;
    ROCKS_NATIVE() bool hasPendingOpen_ = false;
    ROCKS_NATIVE() bool inEngineTick_ = false;
    ROCKS_NATIVE() bool opening_ = false;
    // 여는 World의 모드가 정해졌다.
    ROCKS_NATIVE() bool modeFixed_ = false;
    // 돌고 있는 로그인·시작 알림의 수다. 0이 아니면 OpenWorld를 미룬다.
    ROCKS_NATIVE() uint32 loginDepth_ = 0;
};

// 게임 World 안(WorldSubsystem·Actor 등)에서 GameInstance Subsystem을 찾는다(World의 바깥 조회 창 —
// 16.3절 ERD10). GameInstance 없이 만든 World, 조회 창이 닫힌 뒤(EndPlay 끝·PreDeinitialize·
// Deinitialize), 없는 Subsystem이면 nullptr이다.
//
// 사용 예:
//   auto* saves = GetGameInstanceSubsystem<SaveSlots>(world);
template <class T>
T* GetGameInstanceSubsystem(const World& world) noexcept {
    static_assert(IsBaseOfV<GameInstanceSubsystem, T>);
    return static_cast<T*>(
        static_cast<GameInstanceSubsystem*>(world.FindOuterSubsystem(SubsystemKeyOf<T>())));
}

} // namespace rocks
