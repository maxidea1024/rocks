#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Engine/PendingWorkRegistry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ModuleRegistration.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/ObjectRegistry.h>
#include <Platform/AppLifecycle.h>
#include <Tags/TagDictionary.h>
#include <Task/WorkerScheduler.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks {

namespace platform {
class FileSystem;
} // namespace platform

namespace config {
class ConfigContext;
} // namespace config

class Engine;

// 종료 때 최종 GC와 정리 drain을 반복하는 최대 횟수다. 넘으면 닫히지 않은 것으로 보고 Busy를
// 보고한다(계획 3.2절 "timeout은 실패").
inline constexpr uint32 MaxShutdownCollectPasses = 8;

// 파괴가 미뤄진 World(외부가 Borrow·RootRef를 보유해 Shutdown이 Busy)를 경고로 알리기까지의 프레임
// 수다. 첫 지연은 Debug, 이 프레임 수를 넘도록 남아 있으면 Warning 한 번, 해소되면 Info 한 번을
// 남긴다(Docs/Design/LoggingSystem.ko.md 13절). 벽 시간이 아니라 엔진 프레임 수로 센다.
inline constexpr uint64 WorldDestroyWarnFrames = 300;

// 엔진 실행 상태다.
enum class EngineState : uint8 {
    Uninitialized,
    Initializing,
    Running,
    Stopping,
    Stopped,
    Failed
};

const char* EngineStateName(EngineState state) noexcept;

// 엔진 수명과 같이하는 Subsystem의 기반이다(SubsystemCollection 참고). 초기화는 TypeRegistry와 엔진
// Registry가 준비된 뒤, EngineClient보다 먼저 의존 순서대로 한다.
class EngineSubsystem {
public:
    virtual ~EngineSubsystem() = default;

    virtual Result<void> Initialize(Engine&) noexcept {
        return Result<void>::Success();
    }

    // 매 프레임 World Tick 전에 호출된다.
    virtual void OnFrameBegin(Engine&) noexcept {
    }

    // 매 프레임 World Tick·지연 작업 뒤에 호출된다.
    virtual void OnFrameEnd(Engine&) noexcept {
    }

    // World가 정리(EndPlay·Shutdown)를 마치고 저장소를 놓기 직전이다(UE
    // FWorldDelegates::OnPreWorldFinishDestroy 자리 — Docs/Design/EngineRuntime 16.7절). client
    // OnWorldDestroyed 다음에 초기화된 Subsystem마다 초기화 순으로 온다(누가 DestroyWorld를 불렀든,
    // 엔진 종료 포함). 생성이 끝나지 않은 World(CreateWorld의 Initialize·BeginPlay 실패)에도 온다 —
    // 어느 계층의 현재 World가 아닐 수 있다. World 포인터를 든 쪽이 여기서 비운다(World는
    // Destroyed이고 저장소는 아직 유효하다). 이 안의 DestroyWorld는 5단계로 미뤄진다.
    virtual void OnWorldDestroyed(Engine&, World&) noexcept {
    }

    // World 창(바깥 계층 조회 — 16.3절 ERD10)에 내놓는 계약 키다(16.7절): Subsystem이 아닌 객체를
    // 그 타입 키로 World 쪽에 내놓는다(예: ScriptGame의 ScriptSession). Engine이 Subsystem 초기화
    // 직후 한 번 모아 중복을 거부한다(다른 Subsystem과 같은 계약 키, EngineSubsystem 키와 같은
    // 키 — 초기화 AlreadyExists). span은 이 Subsystem이 정리될 때까지 유효해야 한다(보통 정적
    // 배열).
    //
    //   Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
    //       static const SubsystemKey keys[] = {SubsystemKeyOf<ScriptSession>()};
    //       return keys;
    //   }
    virtual Span<const SubsystemKey> OuterObjectKeys() const noexcept {
        return {};
    }

    // OuterObjectKeys에 적은 key의 객체다(그 키 계약의 타입 포인터를 void*로 — 없으면 nullptr).
    // Engine::FindOuterObject가 부른다.
    virtual void* FindOuterObject(SubsystemKey key) noexcept {
        static_cast<void>(key);
        return nullptr;
    }

    // 앱 수명 이벤트다(Engine::DispatchAppLifecycleEvent — 초기화 순). EnteredBackground에서
    // 돌아온 뒤 호스트가 게임 루프를 멈추므로, 멈출 장치와 놓을 자원은 이 안에서 처리한다.
    virtual void OnAppLifecycleEvent(Engine&, platform::AppLifecycleEvent) noexcept {
    }

    // 종료 1단계(계획 3.2절 "신규 요청 차단")다. 새 작업 제출을 막는다. 종료 중 한 번만 불린다.
    virtual void BeginShutdown(Engine&) noexcept {
    }

    // 종료 2단계(World 파괴 뒤, "GPU fence·audio epoch·physics step 완료")다. 진행 중인 비동기
    // 작업이 끝날 때까지 기다린다. 실패는 Shutdown의 결과로 보고되며 뒤 단계는 계속 실행한다.
    virtual Result<void> CompleteInFlightWork(Engine&) noexcept {
        return Result<void>::Success();
    }

    virtual void Deinitialize(Engine&) noexcept {
    }
};

using EngineSubsystemType = SubsystemType<EngineSubsystem>;

// 실행 파일이 엔진 루프에 끼워 넣는 확장 지점이다. 창 이벤트 펌프·입력 수집·렌더 추출과 제출처럼
// Engine이 직접 의존하지 않는 시스템을 연결한다. 헤드리스 실행은 hook 없이 돈다.
//
// 종료 단계 hook(CP6, Docs/Design/RenderBase 4.3·5.5절, 계획 3.2절 Shutdown 순서)은 렌더
// lane처럼 Engine이 모르는 실행기가 엔진 종료 순서에 끼어드는 자리다. Engine::Shutdown이 다음
// 순서로 부른다(각 hook은 종료 중 한 번, DrainShutdownCleanup만 반복):
//   BeginShutdown → client 종료·World 파괴 → CompleteInFlightWork → Subsystem 정리 → [최종 GC →
//   DrainShutdownCleanup]을 닫힐 때까지 반복 → VerifyShutdownClosure → StopExecutors → 엔진
//   Registry· 타입 정리.
// 실패한 단계가 있어도 뒤 단계를 건너뛰지 않으며 Shutdown은 첫 오류를 돌려준다.
//
// 사용 예(렌더 lane 연결):
//   void BeginShutdown(Engine&) noexcept override { renderLane.BlockFrames(); }
//   Result<void> CompleteInFlightWork(Engine&) noexcept override {
//       return renderLane.WaitFramesIdle();
//   }
//   Result<uint64> DrainShutdownCleanup(Engine&) noexcept override {
//       return renderLane.DrainRetires();
//   }
//   Result<void> VerifyShutdownClosure(Engine&) noexcept override {
//       return renderLane.CloseResources();
//   }
//   Result<void> StopExecutors(Engine&) noexcept override { return renderLane.Stop(); }
class EngineLoopHooks {
public:
    // 시작: Engine Subsystem이 모두 초기화된 뒤, client를 시작하기 전에 한 번 부른다
    // (Docs/Design/EngineRuntime 16장 ERD251). 호스트가 만든 재료를 Subsystem에 붙이는 자리다.
    // World는 아직 없다. 실패하면 초기화가 HostSetup 단계의 그 오류로 끝나고, 다른 hook은 불리지
    // 않는다. 붙인 것은 부른 쪽이 거둔다.
    //
    // 사용 예(렌더 장면 연결 — 기본 맵이 열릴 때 World가 이 연결을 찾는다):
    //   Result<void> OnSubsystemsReady(Engine& engine) noexcept override {
    //       engine.GetSubsystem<RenderSceneEngineSubsystem>()->Attach(&connection);
    //       return Result<void>::Success();
    //   }
    virtual Result<void> OnSubsystemsReady(Engine&) noexcept {
        return Result<void>::Success();
    }

    // 1단계: 프레임의 첫 단계다. 창 메시지·입력을 펌프한다. 종료가 필요하면
    // engine.RequestExit()를 호출한다.
    virtual void PumpEvents(Engine&) noexcept {
    }

    // 3단계: 시간 갱신 뒤, World Tick 전이다.
    virtual void BeginFrame(Engine&) noexcept {
    }

    // 6단계: 프레임의 마지막 단계다. World 상태로 렌더를 추출·제출한다.
    virtual void EndFrame(Engine&) noexcept {
    }

    // world를 만든 직후다(Docs/Design/EngineRuntime 16.12절 ERD255 — UE
    // FWorldDelegates::OnPostWorldInitialization의 자리). World Subsystem이 모두 초기화되었고
    // BeginPlay를 부르기 전이며 Actor와 플레이어는 아직 없다. 맵을 옮겨 만드는 World에도 온다.
    // 호스트가 World마다 등록할 것을 여기서 등록한다. 초기화에 실패한 World에는 오지 않는다. 온 뒤
    // BeginPlay가 실패하면 OnWorldEnding 없이 사라진다. world는 아직 엔진의 목록에 없으므로 이
    // 안에서 DestroyWorld를 부르지 않는다.
    //
    // 사용 예(편집기 카메라 둘레의 셀을 읽는다):
    //   void OnWorldCreated(Engine&, World& world) noexcept override {
    //       (void)world.AddStreamingSourceProvider(cameraSource_);
    //   }
    virtual void OnWorldCreated(Engine&, World&) noexcept {
    }

    // world를 끝내기 직전이다(Docs/Design/EngineRuntime 16.11절 ERD252 — UE
    // FWorldDelegates::OnWorldBeginTearDown의 자리). World와 Actor가 모두 살아 있고 EndPlay를
    // 부르기 전이다. World 객체를 쥔 호스트 쪽 재료(편집 문서, 화면)를 여기서 놓는다. 쥔 채 두면
    // World가 끝나지 못하고 파괴를 프레임마다 다시 시도한다. 다시 시도할 때는 부르지 않아 World마다
    // 한 번이다. 맵을 옮길 때와 엔진을 끝낼 때도 온다(GameInstance가 플레이어를 내보내기 앞).
    // 만들다 실패한 World에는 오지 않는다. 이 안에서 부른 DestroyWorld는 미뤄진다.
    //
    // 사용 예(편집기가 게임 World의 문서를 닫는다):
    //   void OnWorldEnding(Engine&, World& world) noexcept override { source.Release(world); }
    virtual void OnWorldEnding(Engine&, World&) noexcept {
    }

    // 게임 스레드가 프레임 가운데에서 멈춰 있다가(스크립트 디버거) 이어 간다
    // (Engine::ResumeAfterStop). 멈춘 동안 쌓인 입력은 여기서 버리게 한다.
    virtual void OnExecutionResumed(Engine&) noexcept {
    }

    // 게임 스레드가 프레임 가운데에서 멈춰 있는 동안(스크립트 디버거) 프로그램을 끝내라는 요청이
    // 왔는지다(창을 닫았다). 이때는 PumpEvents가 불리지 않으므로 OS 메시지를 처리한 뒤 이것으로
    // 묻는다. 참이면 멈춘 실행을 이어 가고, 다음 PumpEvents가 RequestExit를 부른다.
    virtual bool IsExitPending(Engine&) noexcept {
        return false;
    }

    // 종료: 새 게임·편집 요청과 새 프레임 제출을 막는다(계획 3.2절 첫 단계).
    virtual void BeginShutdown(Engine&) noexcept {
    }

    // 종료: World 파괴 뒤 진행 중인 GPU 프레임·비동기 작업이 끝날 때까지 기다린다("GPU fence
    // 완료").
    virtual Result<void> CompleteInFlightWork(Engine&) noexcept {
        return Result<void>::Success();
    }

    // 종료: 최종 GC 한 번이 끝날 때마다 불린다. 그 GC가 만든 정리 작업(Retire·backend 회수)을
    // 끝까지 처리하고 이번에 처리한 수를 돌려준다. Engine은 GC 회수 수와 이 값이 모두 0이 될 때까지
    // 반복한다(closure). 실패는 보고되고 0으로 본다.
    virtual Result<uint64> DrainShutdownCleanup(Engine&) noexcept {
        return Result<uint64>::Success(0);
    }

    // 종료: owner·retire·queue closure를 확인한다(남은 자원·대기 0). 남아 있으면 실패를 돌려준다.
    virtual Result<void> VerifyShutdownClosure(Engine&) noexcept {
        return Result<void>::Success();
    }

    // 종료: 전용 lane·scheduler 같은 실행기를 끝낸다(남은 작업 0 확인·Join). 엔진 Registry·타입
    // 정리 전이다.
    virtual Result<void> StopExecutors(Engine&) noexcept {
        return Result<void>::Success();
    }

protected:
    ~EngineLoopHooks() = default;
};

// 게임 세션 경계다. Engine은 게임플레이 프레임워크를 모르며, GameInstance가 이 인터페이스를
// 구현한다.
class EngineClient {
public:
    // 엔진 초기화의 클라이언트 단계다(그 뒤 PostEngineInit 단계 모듈이 시작한다). 실패하면 엔진
    // 초기화가 실패하고 OnEngineShutdown은 호출되지 않는다. 뒤의 PostEngineInit 단계가 실패하면
    // OnEngineShutdown이 한 번 불린 뒤 초기화가 실패한다.
    virtual Result<void> OnEngineStart(Engine&) noexcept {
        return Result<void>::Success();
    }

    // 엔진이 Running이 되고 PostEngineInit 단계 모듈이 시작된 뒤 첫 프레임 전에 한 번 불린다(UE
    // UGameEngine::Start 자리 — 기본 맵 열기처럼 CreateWorld가 필요한 시작 일). 실패하면 Engine이
    // 정상 종료 순서(OnEngineShutdown부터)로 정리한 뒤 Failed가 되고 Initialize가 그 오류를
    // 돌려준다(Docs/Design/EngineRuntime 18.2절).
    virtual Result<void> OnEngineReady(Engine&) noexcept {
        return Result<void>::Success();
    }

    // 매 프레임 World Tick 전에 호출된다.
    virtual void OnEngineTick(Engine&) noexcept {
    }

    // 앱 수명 이벤트다(UE FCoreDelegates::ApplicationWillEnterBackgroundDelegate 등). Subsystem
    // 다음에 온다. 게임은 EnteredBackground에서 저장한다 — OS가 뒤로 간 앱을 알림 없이 끝낼 수
    // 있다.
    virtual void OnAppLifecycleEvent(Engine&, platform::AppLifecycleEvent) noexcept {
    }

    // 엔진 종료의 첫 단계다(World 파괴 전).
    virtual void OnEngineShutdown(Engine&) noexcept {
    }

    // World가 정리(EndPlay·Shutdown)를 마치고 저장소를 놓기 직전이다(UE
    // FWorldDelegates::OnPreWorldFinishDestroy 자리 — 누가 DestroyWorld를 불렀든, 엔진 종료
    // 포함). Engine Subsystem의 OnWorldDestroyed보다 먼저 온다. 생성이 끝나지 않은 World(생성
    // 실패)에도 온다 — 현재 World가 아닐 수 있다. World 포인터를 든 쪽이 여기서 비운다. 이 안의
    // DestroyWorld는 5단계로 미뤄진다.
    virtual void OnWorldDestroyed(Engine&, World&) noexcept {
    }

    // 진단 DumpSubsystems가 Engine 계층 다음에 부른다(Docs/Design/EngineRuntime 22.1절 — Engine이
    // 모르는 계층, 예: GameInstance·LocalPlayer). out 끝에 붙인다. 오류: 할당 실패.
    virtual Result<void> DescribeSubsystems(Engine&, String&) noexcept {
        return Result<void>::Success();
    }

protected:
    ~EngineClient() = default;
};

// 크래시 기록의 단계 이름이다(platform::SetRunPhase, CrashInfo.json "stage", 설계 LC6). 단계가 바뀔
// 때만 쓴다(프레임마다 쓰지 않는다). 초기화 중 Initialize, 초기화 뒤 Run 전 Ready, 프레임 반복 Run,
// 정리 중 Shutdown, 정리 끝 Stopped다.
inline constexpr char EngineStageInitialize[] = "Engine.Initialize";
inline constexpr char EngineStageReady[] = "Engine.Ready";
inline constexpr char EngineStageRun[] = "Engine.Run";
inline constexpr char EngineStageShutdown[] = "Engine.Shutdown";
inline constexpr char EngineStageStopped[] = "Engine.Stopped";

// 엔진 설정이다. 포인터 필드는 엔진보다 오래 살아야 한다.
struct EngineConfig {
    // 엔진 Registry(World보다 오래 사는 객체, 예: GameInstance)의 실행 문맥이다.
    ContextId context = {0x524f434b53454e47ull, 1};
    // seed를 주지 않고 만든 World가 쓸 고정 난수 seed다(되풀이 실행 — 시험·replay). 맵을 옮겨 새로
    // 만드는 World도 모두 같은 값으로 시작한다. World마다 다르게 하려면 WorldCreateDesc::seed를
    // 준다. 비우면 World마다 OS 난수다.
    Optional<uint64> worldSeed;
    // 엔진 이름 pool 한도다(Docs/Design/EngineRuntime 31.2절 — 엔진 Registry·모든 World가 함께 쓰고
    // entry는 엔진 종료까지 회수하지 않는다. 한도에 닿으면 새 이름 intern이 CapacityExceeded다).
    NamePoolConfig names;
    // 선택 — 바깥 이름 pool이다(Docs/Design/EngineRuntime 31.2절 바깥 pool, RocksStrata 40.12절
    // SN1a — 호스트 설정·에셋 세션과 pool 하나를 나눈다). 빌림이고 Engine보다 오래 살며 이미
    // Initialize된 pool이어야 한다. 있으면 Engine은 pool을 만들지·닫지 않고 Names()·엔진
    // Registry·CreateWorld 기본으로 쓴다. 그때 names(한도)가 기본값이 아니면 Initialize가
    // InvalidArgument다(한도는 pool 소유자가 정했다).
    NamePool* sharedNames = nullptr;
    // 엔진 태그 사전의 소스 폴더다(Docs/Design/TagDictionary.ko.md 7절 — 보통
    // 엔진·프로젝트·플러그인 `Config/Tags`). Initialize가 엔진 Registry 전에 폴더마다 `*.json5`를
    // 이름 순으로 읽어 등록된 C++ 선언(ROCKS_DEFINE_TAG)과 함께 사전을 빌드하고 C++ 선언 번호를
    // 채운다(Engine::Tags). 없는 폴더는 건너뛴다. 소스 오류가 있으면 오류 목록을 로그에 남기고
    // Initialize가 InvalidArgument로 실패한다 (깨진 사전으로 게임을 돌리지 않는다). 배열과 글자는
    // Initialize가 끝날 때까지 살아야 한다.
    Span<const StringView> tagDirectories;
    // tagDirectories를 읽는 파일 시스템이다(빌림, 없으면 platform::PhysicalFileSystem()).
    platform::FileSystem* tagFiles = nullptr;
    // 선택 — 바깥 태그 사전이다(Docs/Design/TagDictionary.ko.md 7절 바깥 사전, RocksStrata 40.12절
    // SN1b — 에디터 셸이 편집 World와 Tryout Engine에 같은 번호의 사전 하나를 준다). 빌림이고
    // Engine보다 오래 살며 이미 C++ 선언 결합(tags::BindNativeTags)을 마친 사전이어야 한다. 있으면
    // Engine은 사전을 빌드·결합하지 않고 Tags()·CreateWorld 기본으로 쓰며 Shutdown이 결합을 풀지
    // 않는다. tagDirectories·tagFiles와 함께 주거나 결합하지 않은 사전이면 Initialize가 Error
    // 뒤 InvalidArgument다(소스가 둘·번호가 비었다).
    const tags::TagDictionary* sharedTags = nullptr;
    Span<const EngineSubsystemType> subsystems;
    // 참이면 적재된 모듈이 EngineSubsystemCatalog에 올린 Subsystem을 subsystems 뒤에 붙인다
    // (Docs/Design/EngineRuntime 40장 ERD135). 필수 의존이 목록에 없는 항목은 건너뛰고(Info 로그),
    // subsystems에 이미 있는 항목은 InvalidArgument다. 게임 실행 파일·Tryout·전용 서버는
    // GameInstanceConfig::moduleSubsystems와 같은 값을 준다.
    bool moduleSubsystems = false;
    EngineLoopHooks* hooks = nullptr;
    EngineClient* client = nullptr;
    // 0보다 크면 측정한 실제 시간 대신 이 값을 매 프레임 delta로 쓴다(헤드리스 결정적 실행·테스트).
    double fixedFrameDeltaSeconds = 0.0;
    // 0이 아니면 Run이 이 프레임 수를 실행한 뒤 스스로 종료 요청한다.
    uint64 maxFrames = 0;
    // 프로세스에 하나인 진단 상태를 이 Engine이 알릴지다(Docs/Design/EngineRuntime 6장 끝). 참이면
    // 프레임마다 Log::SetFrame(로그·캡처의 프레임 칸)을, 단계가 바뀔 때
    // platform::SetRunPhase(크래시 기록 단계)를 부른다. 한 프로세스에 Engine이 여럿이고
    // 프레임·단계를 호스트가 알리면 거짓으로 둔다(예: Rocks Strata Tryout 세션 Engine — 셸 프레임
    // 번호를 덮어쓰지 않는다).
    bool publishProcessState = true;
    // 에디터 안에서 도는 Engine인지다(UE `GIsEditor` 자리 — 예: Rocks Strata Tryout 세션 Engine).
    // 참이면 에디터 규칙을 따르는 Subsystem이 게임 호스트 동작을 끈다(EngineAssets는 언어별 에셋
    // 판으로 바꾸지 않는다 — Docs/Design/Localization 6.5절 LZ5d5). 게임·Sandbox는 거짓이다.
    bool editor = false;
    // 프로세스 모듈 로더다(필수, Docs/Design/ModuleLoader 3.11절 — 보통
    // launch::ApplicationContext::Modules(), 시험은 test::ProcessModules()). Initialize가 엔진
    // TypeRegistry의 타입 등록기(ModuleTypeRegistrations)를 이 로더에 붙여 이미 시작한 모듈의
    // 리플렉션 타입을 시작 순서로 등록하고(로더가 발급한 모듈 lease로), 엔진 묶음
    // (StartEngineGroup — PreDefault·Default·PostDefault 단계 모듈, World·Engine 등)을 시작한 뒤
    // 클라이언트 시작 뒤 PostEngineInit 단계를 돈다. Shutdown이 TypeRegistry 종료 전에 엔진 묶음을
    // 놓고(마지막 Engine이면 내린다) 등록기를 뗀다. 로더 스레드가 엔진 스레드이고 로더는 엔진보다
    // 오래 산다. 같은 로더를 쓰는 Engine은 동시에 여럿일 수 있다(엔진 묶음 참조 수, 등록기는
    // ModuleLoader::MaxTypeRegistrars까지). 없으면 Initialize가 InvalidArgument로 실패한다.
    ModuleLoader* modules = nullptr;
    // 로더 밖 게임 리플렉션 모듈의 등록 함수다(선택). 모듈 타입 다음, native 타입 전에 엔진
    // TypeRegistry의 별도 ModuleRegistration에 부른다. 게임 모듈의 생성 집계 함수
    // (rocks::generated::<Module>::RegisterModuleTypes)를 부르며, 로더가 이미 등록한 의존 모듈
    // 타입(World 등)은 건너뛴다(그 모듈 키 기록만 남는다). 실패하면 엔진 초기화가 실패한다.
    //
    // 사용 예:
    //   config.registerModuleTypes = [](ModuleRegistration& modules) noexcept {
    //       return generated::MyGame::RegisterModuleTypes(modules);
    //   };
    Result<void> (*registerModuleTypes)(ModuleRegistration&) noexcept = nullptr;
    // 엔진 TypeRegistry에 마지막으로 등록할 native 타입(ROCKS_NATIVE_TYPE) 등록 함수다(선택).
    // native 파생은 리플렉션 타입을 base로 둘 수 있으므로 World·리플렉션 모듈 뒤에 부른다. 받은
    // 등록 토큰은 버려도 된다 — Engine은 종료할 때 타입을 Unregister하지 않고
    // TypeRegistry::Shutdown이 모두 반납한다.
    Result<void> (*registerTypes)(TypeRegistry&) noexcept = nullptr;
    // 호스트가 만든 설정 문맥이다(선택, Docs/Design/ConfigSystem.ko.md 5.3절). 엔진은 빌려 쓰기만
    // 하고 만들거나 파괴하지 않는다. 있으면 프레임마다 시작 단계(3) 전에 Sync를 부른다(sync 지점 —
    // 콘솔 입력·설정 변경은 여기서만 값이 된다). 엔진과 같은 스레드(게임 스레드)가 소유해야 하고
    // 엔진보다 오래 살아야 한다. 층 읽기·`--set`·CompleteStartup은 엔진 초기화 전에 호스트가 한다.
    config::ConfigContext* settings = nullptr;
    // World GC 표식의 병렬 worker 수다. 엔진이 WorkerScheduler를 만들어 World에 빌려준다(GC 설계
    // 17.4절, Docs/Design/GarbageCollectionScale.ko.md). GcWorkersAuto면 이 프로세스가 쓸 수 있는
    // 논리 프로세서 수 − 1을 MaxAutoGcWorkers로 자른 값이고, 0이면 만들지 않는다(직렬 표식).
    // MaxGcWorkers를 넘으면 Initialize가 InvalidArgument로 실패한다.
    static constexpr uint32 GcWorkersAuto = NumericLimits<uint32>::Max();
    // 자동 worker 수의 상한이다(표식 gate를 ×8로 판정 — 실험 21절에서 ×16의 추가 이득이 작다).
    static constexpr uint32 MaxAutoGcWorkers = 8;
    // 지정할 수 있는 worker 수의 상한이다(WorkerScheduler의 상한).
    static constexpr uint32 MaxGcWorkers = 64;
    uint32 gcWorkers = GcWorkersAuto;
};

// 새 World 설정이다(WorldDesc에서 엔진이 정하는 실행 문맥을 뺀 것).
struct WorldCreateDesc {
    StringView name;
    // World 난수 seed다(WorldDesc::seed). 비우면 EngineConfig::worldSeed, 그것도 없으면 OS
    // 난수다.
    Optional<uint64> seed;
    TimeStepPolicy timeStep;
    // World 객체 Registry 설정이다. names가 null이면 엔진 이름 pool을 쓴다(31.2절).
    RegistryOptions objects;
    GcBudget gcBudget;
    // World GC 일정이다(WorldDesc::gcSchedule).
    WorldGcSchedule gcSchedule;
    // World GC 표식의 병렬 scheduler다(WorldDesc::gcScheduler — 빌림). 없으면 엔진의 GC scheduler를
    // 쓴다(EngineConfig::gcWorkers가 0이면 직렬).
    WorkerScheduler* gcScheduler = nullptr;
    Span<const WorldSubsystemType> subsystems;
    // World 종류다(WorldDesc::kind — Subsystem 기본 생성 판정).
    WorldKind kind = WorldKind::Game;
    // 바깥 계층 Subsystem 조회 창이다. 비우면 엔진이 EngineSubsystem 조회 창을
    // 넣는다(GameInstance는 자기 Subsystem을 먼저 보고 엔진으로 넘기는 창을 넣는다 — 18절).
    OuterSubsystemLookup outerSubsystems;
    // World가 빌릴 태그 사전이다(WorldDesc::tags). 없으면 엔진 사전(Engine::Tags)이다. 주면
    // World보다 오래 살아야 한다.
    const tags::TagDictionary* tags = nullptr;
    // World Level마다 둘 WorldSettings 클래스다(WorldDesc::worldSettingsType — Docs/Design/
    // WorldSettings 2.6절). 비우면 엔진이 시작 때 정한 프로젝트
    // 클래스(Engine::WorldSettingsClass)를 쓴다.
    TypeId worldSettingsType;
    // 게임 결과를 정하는 World인지, 스트리밍 셀을 고르는 방식, 전용 서버의 World인지다(WorldDesc의
    // 같은 이름).
    bool hasAuthority = true;
    WorldStreamingMode streamingMode = WorldStreamingMode::BySources;
    bool isDedicatedServer = false;
    // 만든 뒤 바로 BeginPlay한다. 에디터·미리보기 World는 false로 둔다.
    bool beginPlay = true;
};

// 엔진 프레임 시간이다. 실제(벽) 시간 기준이며 World별 게임 시간은 각 World의 GameClock이 가진다.
struct EngineTime {
    uint64 frameIndex = 0;
    double deltaSeconds = 0.0;
    double realTimeSeconds = 0.0;
    // 최근 프레임의 지수 이동 평균(초)이다.
    double averageFrameSeconds = 0.0;
};

struct EngineStats {
    uint32 worlds = 0;
    uint32 subsystems = 0;
    uint64 frameNanoseconds = 0;
    uint64 worldTickNanoseconds = 0;
    uint32 pendingWorldDestroys = 0;
};

// 엔진 실행을 맡는다: 상태 기계, 메인 루프, 타입 등록, 엔진 Registry, EngineSubsystem, World 실행
// 문맥.
//
// 사용 예(헤드리스):
//   Engine engine(allocator);
//   EngineConfig config;
//   config.maxFrames = 100;
//   if (!engine.Initialize(config)) { ... }          // 실패하면 Failed, 이미 한 단계는 역순 정리
//   auto world = engine.CreateWorld({.name = "Main"});
//   world.Value()->SpawnActor<MyActor>();
//   engine.Run();                                    // RequestExit 또는 maxFrames까지
//   engine.Shutdown();                               // 여러 번 호출해도 안전
//
// 프레임 순서(RunFrame): 1) hooks.PumpEvents -> 2) 시간 갱신·설정 sync 지점(EngineConfig.settings가
// 있으면 ConfigContext::Sync) -> 3) hooks.BeginFrame·PendingWork().ApplyCompleted·
// Subsystem.OnFrameBegin·client.OnEngineTick ->
// 4) World마다 Tick -> 5) 지연 작업(World 파괴) -> 6) Subsystem.OnFrameEnd·hooks.EndFrame.
//
// 수명 규약:
// - 초기화 순서: TypeRegistry·ModuleRegistration -> 타입 등록(로더의 모듈 타입 — 타입 등록기를
//   붙여 시작한 모듈의 타입을 시작 순서로, 그다음 엔진 묶음 모듈을 Startup 직전 등록하며 시작 ->
//   EngineConfig.registerModuleTypes -> EngineConfig.registerTypes(native, 마지막)) -> 엔진
//   Registry -> EngineSubsystem -> EngineClient -> PostEngineInit 단계 모듈 -> Running ->
//   client.OnEngineReady. 어느 단계든 실패하면 이미 한 단계를 역순으로 정리하고 Failed가
//   된다(PostEngineInit 실패는 client.OnEngineShutdown 뒤, OnEngineReady 실패는 Shutdown과 같은
//   정상 종료 순서).
// - 종료 순서(계획 3.2절): PendingWork()->Shutdown(엔진 묶음의 마지막 사용자일 때) ->
//   BeginShutdown(Subsystem 역순 → hooks) ->
//   client.OnEngineShutdown -> 모든
//   World Shutdown·파괴 -> CompleteInFlightWork(Subsystem 역순 → hooks) -> Subsystem 역순 정리 ->
//   [엔진 Registry 최종 GC -> hooks.DrainShutdownCleanup]을 둘 다 0이 될 때까지 반복(최대
//   MaxShutdownCollectPasses) -> hooks.VerifyShutdownClosure -> hooks.StopExecutors -> 엔진
//   Registry 종료 -> ModuleRegistration 파괴(붙잡은 lease 해제) -> 엔진 묶음 놓기(마지막 Engine이면
//   엔진 묶음 모듈 종료) -> 로더에서 타입 등록기 떼기(모듈 기록 놓기) -> TypeRegistry::Shutdown.
//   타입은 Unregister하지 않는다 — 게임이 토큰을 버린 native 파생이 리플렉션 base의 dependent로
//   남아 Unregister가 Busy로 멈추기 때문이다. Shutdown은 남은 lease만 검사하고 dependent 순서로
//   레코드를 반납한다. 초기화 실패 경로는 hook 단계 없이 같은 정리 순서다. 프레임 실행 중(hook
//   안)에는 Busy이므로 RequestExit 후 Run이 돌아온 뒤 호출한다.
// - World는 Engine이 소유한다. World Tick 안에서 DestroyWorld를 호출하면 5단계(지연 작업)에서
//   파괴된다(그 밖에서는 즉시).
//
// 로그(Docs/Design/LoggingSystem.ko.md 13절, 카테고리 LogEngine): 초기화 성공·단계별 실패, Run
// 종료 사유, 종료 시작·완료·실패, World 생성 실패·Tick 실패(연속 실패는 첫 번째와 요약 한 번)·지연
// 파괴(Debug → WorldDestroyWarnFrames 넘으면 Warning 한 번 → 해소 Info)를 남기고, 초기화 단계마다
// "Stage", World Tick마다 "World" 문맥을 걸고, 프레임마다 Log::SetFrame을 부른다
// (EngineConfig::publishProcessState가 참일 때 — 크래시 기록 단계 SetRunPhase도 같다). LogSystem은
// 만들거나 설치하지 않는다(호스트가 LogInstallScope로 설치한다). 실패는 여기서 한 번 기록하므로
// 호스트는 반환된 오류를 다시 기록하지 않는다. 호출 순서 오류(InvalidArgument·Busy)는 기록하지
// 않는다.
//
// 스레드: Initialize를 부른 게임 스레드에서만 사용한다(Shutdown·소멸도 같은 스레드 — GC scheduler와
// World 수명이 그 스레드의 순서에 기댄다). RequestExit는 Debug·Development에서 검사한다. 예외는
// RequestFullCollection이다(어느 스레드에서나).
class ROCKS_ENGINE_API Engine {
public:
    explicit Engine(Allocator& allocator) noexcept;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    // Shutdown하지 않았으면 Shutdown한다. 끝낼 수 없으면(외부 Borrow 보유 등) Fatal이다.
    ~Engine();

    // Uninitialized에서만 호출할 수 있다(그 외 InvalidArgument). 실패하면 Failed이며 다시 초기화할
    // 수 없다.
    Result<void> Initialize(const EngineConfig& config) noexcept;

    // 한 프레임을 실행한다(클래스 설명의 순서). Running에서만 가능하다. 재진입과 열린
    // EngineBlockingSection 안은 Busy다. World Tick 오류는 첫 오류를 반환하되 나머지 World와 남은
    // 단계는 계속 실행한다.
    Result<void> RunFrame() noexcept;

    // RequestExit 또는 maxFrames까지 RunFrame을 반복한다. 끝나면 Stopping 상태로 돌아온다(Shutdown
    // 필요). 프레임이나 열린 EngineBlockingSection 안에서 부르면 Busy이고 상태는 그대로다.
    Result<void> Run() noexcept;

    // 다음 프레임 경계에서 Run을 끝내도록 요청한다. 엔진을 소유한 게임 스레드(Initialize를 부른
    // 스레드)에서만 부른다. 다른 스레드의 종료 요청(Ctrl-C 처리기, 다른 작업 스레드)은 원자
    // 표시(예: launch::RequestTermination)로 남기고, 게임 스레드가 PumpEvents에서 그 표시를 보고 이
    // 함수를 부른다(Docs/Design/CrashHandlingAndLaunch.ko.md 20절). 원자 변수로 바꾸지 않는 이유는
    // 다른 스레드의 요청이 어느 프레임 경계에서 멈출지를 경쟁에 맡기지 않기 위해서다.
    // Debug·Development는 다른 스레드에서 부르면 assert 실패다(Release는 검사하지 않는다).
    void RequestExit() noexcept;

    bool IsExitRequested() const noexcept {
        return exitRequested_;
    }

    // 멈춰 있는 게임을 이어 가서 끝내야 하는지다(RequestExit를 불렀거나 hook이
    // EngineLoopHooks::IsExitPending으로 답했다). 게임 스레드에서 부른다.
    bool IsExitPending() noexcept;

    // 앱 수명 이벤트를 Subsystem(초기화 순), client 순으로 알린다. 게임 스레드에서 프로세스 큐를
    // 꺼내는 호스트가 PumpEvents 안에서 부른다. Running이 아니면 아무것도 하지 않는다.
    //
    // 사용 예(호스트의 PumpEvents):
    //   platform::AppLifecycleEvent events[platform::AppLifecycleQueue::Capacity];
    //   const uint32 count =
    //       platform::TakeAppLifecycleEvents(events, platform::AppLifecycleQueue::Capacity);
    //   for (uint32 index = 0; index < count; ++index) {
    //       engine.DispatchAppLifecycleEvent(events[index]);
    //   }
    void DispatchAppLifecycleEvent(platform::AppLifecycleEvent event) noexcept;

    // PumpEvents 안에서 앱이 뒤로 가 기다린 시간을 이번 프레임의 delta와 프레임 시간 통계
    // (EngineStats::frameNanoseconds)에서 뺀다. 잰 delta보다 길면 delta는 0이다. 고정
    // delta(fixedFrameDeltaSeconds)에는 영향이 없다.
    void ExcludeElapsedTime(uint64 nanoseconds) noexcept {
        lastClock_ += nanoseconds;
        excludedNanoseconds_ += nanoseconds;
    }

    // 엔진을 정리한다. Uninitialized·Stopped·Failed에서는 아무것도 하지 않고 성공한다. 다음 경우에
    // 부르면 Busy다: 프레임 실행 중, 열린 EngineBlockingSection 안, 초기화 중(Subsystem
    // Initialize·client 시작 함수·초기화 실패 정리와 그 안의 callback), 종료 단계 안(종료
    // hook·Subsystem·client 함수와 그 안의 callback). World가 외부 보유권 때문에 끝나지 않으면 그
    // 오류이며 Stopping에 머문다(반환 후 다시 호출 — 이미 부른 종료 hook은 다시 부르지 않는다).
    // 종료 hook 단계가 실패하거나 최종 GC·정리가 MaxShutdownCollectPasses 안에 닫히지 않으면(Busy)
    // 나머지 단계를 마저 실행해 Stopped가 된 뒤 첫 오류를 돌려준다.
    Result<void> Shutdown() noexcept;

    EngineState State() const noexcept {
        return state_;
    }

    // RunFrame이 도는 동안(1–6단계 전체 — 5단계 World 지연 파괴 포함) 참이다. 게임 스레드에서
    // 읽는다. 프레임 안에서 금지된 동기 대기(에셋 LoadBlocking 등)는 IsBlockingAllowed와 함께
    // 판정한다(Docs/Design/AssetSystem 11.8절 5).
    bool IsInFrame() const noexcept {
        return frameRunning_;
    }

    // EngineBlockingSection이 열려 있는지다(Docs/Design/WorldStreaming 4.7.2절). 참이면 프레임
    // 안이어도 동기 로드를 해도 된다. 게임 스레드에서 읽는다.
    bool IsBlockingAllowed() const noexcept {
        return blockingAllowed_;
    }

    // 호스트가 빌려준 설정 문맥이다(EngineConfig::settings — 없으면 null). 게임 스레드에서 쓴다.
    config::ConfigContext* Settings() const noexcept {
        return config_.settings;
    }

    // 에디터 안에서 도는 Engine인지다(EngineConfig::editor).
    bool IsEditor() const noexcept {
        return config_.editor;
    }

    // 호스트가 넘긴 프로세스 모듈 로더다(EngineConfig::modules — 초기화 뒤 null이 아니다).
    // Subsystem이 호스트 서비스(HostServices)를 찾는 길이다. 게임 스레드에서 쓴다.
    ModuleLoader* Modules() const noexcept {
        return config_.modules;
    }

    // --- World ---

    // 프로젝트 WorldSettings 클래스다(WorldClassesSettings::worldSettingsClass를 Initialize가 한 번
    // 해석한 값 — Docs/Design/WorldSettings 2.6절). 설정 문맥이 없거나 그 절을 등록하지 않은
    // 호스트면 WorldSettings다. CreateWorld 기본값이고 편집기 새 레벨도 이 값을 쓴다. Initialize
    // 전에는 빈 TypeId다.
    TypeId WorldSettingsClass() const noexcept {
        return worldSettingsType_;
    }

    // World를 만들어 초기화한다(desc.beginPlay면 BeginPlay까지). Running에서만 가능하다. 반환
    // 포인터는 DestroyWorld·Shutdown까지 유효하다.
    Result<World*> CreateWorld(const WorldCreateDesc& desc) noexcept;

    // World 파괴를 요청한다. World Tick(4단계) 안이나 다른 World를 파괴하는 중(그 정리 hook이 부른
    // 경우)이면 5단계(지연 작업)로 미루고, 그 밖(client hook·loop hook·프레임 밖)이면 즉시 파괴한다
    // (Docs/Design/EngineRuntime 18.5절 — 새 World를 만들기 전에 이전 World 정리가 끝나야 한다).
    // 모르는 World는 NotFound다. 파괴가 Busy로 실패하면(외부 Borrow) 다음 프레임에 다시 시도한다.
    // reason은 World EndPlay의 정리 이유다(17.6절 — 기본 Quit).
    Result<void> DestroyWorld(World* world, EndPlayReason reason = EndPlayReason::Quit) noexcept;

    // World를 스스로 끝내는 쪽(GameInstance)이 EndPlay를 부르기 앞에 부른다. 호스트에
    // EngineLoopHooks::OnWorldEnding을 알린다. 이미 알린 World면 아무것도 하지 않는다.
    // DestroyWorld만 부르는 쪽은 부르지 않아도 된다(DestroyWorld가 부른다). 모르는 World도
    // 무시한다.
    //
    // 사용 예:
    //   engine.AnnounceWorldEnding(world);
    //   (void)world.EndPlay(EndPlayReason::LevelTransition);
    //   (void)engine.DestroyWorld(&world, EndPlayReason::LevelTransition);
    void AnnounceWorldEnding(World& world) noexcept;

    // world가 끝나는 중인지다: OnWorldEnding을 알렸거나 파괴가 미뤄져 있다. 모르는 World면
    // 거짓이다.
    bool IsWorldEnding(const World& world) const noexcept;

    usize WorldCount() const noexcept {
        return worlds_.Size();
    }

    // 모든 World에 STW 병렬 전체 수집을 요청한다(World::RequestFullCollection — 레벨 전환·로딩
    // 화면·메모리 압박을 아는 쪽이 부른다). 어느 스레드에서나 부를 수 있다: 엔진의 atomic 요청
    // 마커만 세우고, 게임 스레드의 다음 프레임이 World Tick 전에 살아 있는 World마다 요청을 건다.
    void RequestFullCollection() noexcept;

    // 엔진이 World에 빌려주는 GC 표식 scheduler다(없으면 nullptr — 직렬). Running 동안 유효하다.
    WorkerScheduler* GcScheduler() const noexcept {
        return gcScheduler_.Get();
    }

    // 실행 순서대로 index번째 World다. 범위 밖이면 nullptr이다.
    World* WorldAt(usize index) const noexcept {
        return index < worlds_.Size() ? worlds_[index].world.Get() : nullptr;
    }

    // --- 공용 서비스 ---

    TypeRegistry& Types() noexcept {
        return *types_;
    }

    // World보다 오래 사는 객체의 Registry다(Initialize 전에는 Fatal).
    ObjectRegistry& Objects() noexcept;

    // 엔진 이름 pool이다(UE 전역 FName 표 — Docs/Design/EngineRuntime 31.2절). 엔진 Registry와
    // CreateWorld가 만든 World가 이 pool을 쓰므로 Name 값을 그 사이에 그대로 옮길 수 있다. 다른
    // Subsystem도 빌려 쓸 수 있다(에셋 객체 Registry 연결은 에셋 세션 몫). 한도는
    // EngineConfig::names다. Initialize가 엔진 Registry보다 먼저 열고 Shutdown이 마지막에 닫는다.
    // Initialize 전·Shutdown 뒤에는 Fatal이다. NamePool은 스레드 안전하다(엔진 allocator가 스레드
    // 안전해야 한다).
    //
    // 사용 예:
    //   auto enemy = engine.Names().TryIntern("Enemy");
    //   if (enemy) {
    //       (void)actor.AddTag(enemy.Value());
    //   }
    NamePool& Names() noexcept;

    // 엔진 계층 태그 사전이다(Docs/Design/TagDictionary.ko.md 7절 — EngineConfig::tagDirectories와
    // C++ 선언으로 Initialize가 빌드하고 Shutdown이 버린다. EngineConfig::sharedTags가 있으면
    // 그것이다). CreateWorld가 만든 World가 빌린다(World::Tags). 읽기 전용이라 여러 스레드가 함께
    // 읽는다. Initialize 전·Shutdown 뒤에는 Fatal이다.
    //
    // 사용 예:
    //   const tags::TagId stunned = engine.Tags().Find("Status.Stunned");
    const tags::TagDictionary& Tags() const noexcept;

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    const EngineTime& Time() const noexcept {
        return time_;
    }

    // 게임 스레드가 stoppedNanoseconds 동안 멈춰 있다가 이어 간다고 알린다(스크립트 디버거의 정지
    // — Docs/Design/SparksDebugger.ko.md 5.3절). 그 시간은 다음 프레임의 delta와 이 프레임의 통계에
    // 들어가지 않는다: 멈춘 자리에서 게임이 건너뛰지 않는다. hook에는 OnExecutionResumed로
    // 알린다. 게임 스레드에서 부른다.
    //
    // 사용 예:
    //   const uint64 begin = platform::MonotonicNanoseconds();
    //   WaitForDebugger();
    //   engine.ResumeAfterStop(platform::MonotonicNanoseconds() - begin);
    void ResumeAfterStop(uint64 stoppedNanoseconds) noexcept;

    template <class T>
    T* GetSubsystem() const noexcept {
        return subsystems_.template Get<T>();
    }

    // 마지막 초기화에서 생략한 EngineSubsystem이다(진단용 — 필수 의존 누락은 Warning도 남긴다).
    Span<const SkippedSubsystem> SkippedSubsystems() const noexcept {
        return subsystems_.Skipped();
    }

    // 키로 EngineSubsystem을 찾는다(바깥 계층 조회 창 — 16.3절). 없으면 nullptr이다.
    EngineSubsystem* FindSubsystem(SubsystemKey key) const noexcept {
        return subsystems_.Find(key);
    }

    // 대기 작업 등록소다(Docs/Design/ProgressReporting 8장, UE FAssetCompilingManager). 엔진 묶음의
    // Engine 모듈이 소유하는 호스트 서비스라 같은 로더의 Engine·호스트가 모두 같은 등록소를
    // 본다. 엔진은 매 프레임 시작 hook 뒤 ApplyCompleted를 부르고, 엔진 묶음의 마지막 사용자이면
    // Shutdown 처음에 Shutdown(남은 일 취소)을 부른다. 비동기 빌드 모듈이 source를 등록한다. 소유
    // 스레드는 로더 스레드(= 엔진 스레드)다. Initialize가 엔진 묶음을 시작하기 전과 Shutdown이
    // 묶음을 놓은 뒤에는 nullptr이다.
    //
    // 사용 예(저장 전):
    //   if (PendingWorkRegistry* work = engine.PendingWork()) { (void)work->FinishAll(); }
    PendingWorkRegistry* PendingWork() noexcept {
        return pendingWork_;
    }

    // 키로 바깥 계층 객체를 찾는다(World 창 — 16.3절 ERD10·16.7절): EngineSubsystem 키면 그
    // Subsystem(Base 포인터 — GetEngineSubsystem이 되돌린다), 아니면 그 키를 OuterObjectKeys에 적은
    // Subsystem의 FindOuterObject다. 계약 키는 Subsystem 초기화가 모두 끝난 뒤부터 Subsystem 정리
    // 직전까지 보인다. 없으면 nullptr이다.
    //
    //   auto* session = static_cast<ScriptSession*>(
    //       engine.FindOuterObject(SubsystemKeyOf<ScriptSession>()));
    void* FindOuterObject(SubsystemKey key) const noexcept;

    // 엔진이 World에 넣는 기본 바깥 조회 창이다(FindOuterObject — EngineSubsystem과 그 계약 키).
    OuterSubsystemLookup SubsystemLookup() const noexcept;

    // --- 진단(Docs/Design/EngineRuntime 22.1절) ---

    // Subsystem 계층(Engine → client가 붙이는 계층(GameInstance·LocalPlayer) → World마다)의 초기화
    // 순서와 생략 이유를 out 끝에 붙인다. 콘솔 명령 engine.dumpsubsystems가 쓴다. 오류: 할당 실패.
    Result<void> DumpSubsystems(String& out) noexcept;

    // World의 Tick 그래프를 out 끝에 붙인다(World::DumpTickGraph). world가 비면 모든 World, 아니면
    // 이름이 같은 World만이다. 콘솔 명령 world.dumpticks [이름]이 쓴다. 오류: 이름이 없으면
    // NotFound, 할당 실패.
    Result<void> DumpTickGraphs(String& out, StringView world = {}) noexcept;

    EngineStats Stats() const noexcept;

private:
    // 동기 구간이 worldTicking_·blockingAllowed_를 보고 바꾼다.
    friend class EngineBlockingSection;

    // 파괴를 아직 시도하지 않은 WorldContext의 destroyAttemptFrame이다.
    static constexpr uint64 NoDestroyAttempt = NumericLimits<uint64>::Max();

    struct WorldContext {
        UniquePtr<World> world;
        bool pendingDestroy = false;
        EndPlayReason endReason = EndPlayReason::Quit;
        // 파괴 시도가 실패해 미뤄진 상태다. 첫 실패 프레임부터 센다(WorldDestroyWarnFrames).
        bool destroyDeferred = false;
        // OnWorldEnding을 이미 불렀다(다시 시도할 때 부르지 않는다).
        bool endingNoted = false;
        bool destroyWarned = false;
        ErrorCode destroyError = ErrorCode::None;
        uint64 destroyDeferredFrame = 0;
        // 5단계에서 마지막으로 파괴를 시도한 프레임이다(한 프레임에 한 번만 시도한다).
        uint64 destroyAttemptFrame = NoDestroyAttempt;
        // 연속 Tick 실패다. 첫 실패만 Error로 남기고 뒤따른 실패는 세어 두었다가 회복·파괴 때 한 번
        // 요약한다.
        bool tickFailing = false;
        ErrorCode lastTickError = ErrorCode::None;
        uint64 suppressedTickFailures = 0;
    };

    // stage는 실패한 초기화 단계 이름이다(정리 실패 Fatal에 싣는다).
    void Teardown(uint32 completedSteps, const char* stage) noexcept;
    // 종료 hook 단계(BeginShutdown 등)를 진행 정도에 맞춰 한 번씩 부른다.
    Result<void> RunShutdownHooksBeforeWorlds() noexcept;
    // failedStage는 첫 실패가 난 종료 단계 이름을 받는다(실패가 없으면 그대로).
    Result<void> CloseAfterSubsystems(const char*& failedStage) noexcept;
    Result<void> DestroyWorldNow(usize index) noexcept;
    // 정리를 마친 World를 client와 초기화된 Engine Subsystem에 알린다(저장소 해제 전 — 16.7절). 그
    // 동안 DestroyWorld는 5단계로 미룬다.
    void NotifyWorldDestroyed(World& world) noexcept;
    // Subsystem의 계약 키(OuterObjectKeys)를 모은다. null 키 InvalidArgument, 중복·Subsystem 키와
    // 같음 AlreadyExists(원인 Error 로그), 할당 실패. 실패하면 표는 빈다.
    Result<void> CollectOuterObjectKeys() noexcept;
    // 설정의 프로젝트 WorldSettings 클래스를 정한다(Docs/Design/WorldSettings 2.6절). 설정 문맥이
    // 없거나 WorldClassesSettings 절이 없거나 이름이 비거나 `none`이면 WorldSettings다. 미등록
    // NotFound, 이름 형식·클래스 아님·WorldSettings 파생 아님·추상 InvalidArgument(Error 한 줄).
    Result<TypeId> ResolveWorldSettingsClass() noexcept;
    void ProcessDeferred() noexcept;
    // 미룬 파괴가 WorldDestroyWarnFrames를 넘도록 남으면 한 번 경고한다.
    void WarnLongDeferredDestroy(WorldContext& context) noexcept;
    // World Tick 결과를 반영한다. 연속 실패는 첫 번째만 Error로 남긴다.
    void NoteWorldTick(WorldContext& context, const Result<void>& ticked) noexcept;
    // World Tick 동안 요청한 스트리밍 기다리기를 처리한다(Docs/Design/WorldStreaming 4.7.3절).
    void BlockRequestedStreaming() noexcept;
    // 연속 Tick 실패를 끝낸다. 첫 실패 뒤 더 실패한 것이 있으면 한 번 요약한다.
    void EndTickFailureStreak(WorldContext& context) noexcept;
    // GC scheduler를 끝내고 놓는다(없으면 성공).
    Result<void> StopGcScheduler() noexcept;
    // 종료 실패를 남은 World·지연 파괴·살아 있는 객체 수와 함께 한 번 기록한다.
    void LogShutdownFailure(const char* stage, ErrorCode error) const noexcept;
    // 모듈 로더(EngineConfig::modules)에 엔진 타입 등록기를 붙이고 엔진 묶음을 시작한다.
    Result<void> AttachModuleTypes() noexcept;
    // PostEngineInit 단계 모듈을 시작한다(클라이언트 시작 뒤).
    Result<void> StartPostEngineInitModules() noexcept;
    // 엔진 묶음을 놓고 타입 등록기를 떼어 모듈 기록을 놓는다(TypeRegistry 종료 전).
    void DetachModuleTypes() noexcept;
    // config_.subsystems에 모듈이 올린 Subsystem을 붙여 out에 둔다(EngineConfig::moduleSubsystems).
    Result<void> CollectSubsystemTypes(Array<EngineSubsystemType>& out) const noexcept;
    // 진단 콘솔 명령(engine.dumpsubsystems·world.dumpticks)을 설정 문맥에 올리고 이 Engine에 묶는다
    // (설정 문맥이 없으면 아무것도 하지 않는다). 실패는 Warning 하나다(진단이 없어도 엔진은 돈다).
    void BindConsoleCommands() noexcept;
    void UnbindConsoleCommands() noexcept;

    Allocator& allocator_;
    EngineConfig config_;
    // 타입 등록기를 붙인 로더다(config_.modules). 붙어 있지 않으면 null이다.
    ModuleLoader* attachedModules_ = nullptr;
    // 이 Engine이 로더의 엔진 묶음 사용자다(StartEngineGroup 성공).
    bool engineGroupStarted_ = false;
    // 엔진이 연 이름 pool이다(31.2절 — EngineConfig::sharedNames가 없을 때만). Registry·World보다
    // 먼저 선언해 나중에 소멸시킨다.
    UniquePtr<NamePool> names_;
    // 쓰는 이름 pool이다(names_ 또는 EngineConfig::sharedNames — Initialize 전·Shutdown 뒤 null).
    NamePool* activeNames_ = nullptr;
    // 엔진이 빌드한 태그 사전이다(EngineConfig::sharedTags가 없을 때만 — 엔진 Registry보다 먼저
    // 빌드하고 이름 pool 다음에 버린다).
    UniquePtr<tags::TagDictionary> tags_;
    // 쓰는 태그 사전이다(tags_ 또는 EngineConfig::sharedTags — Initialize 전·Shutdown 뒤 null).
    const tags::TagDictionary* activeTags_ = nullptr;
    UniquePtr<TypeRegistry> types_;
    // TypeRegistry 뒤에 선언해 먼저 소멸시킨다(붙잡은 lease를 TypeRegistry::Shutdown 전에 놓는다).
    UniquePtr<ModuleRegistration> modules_;
    // 모듈별 타입 기록(로더의 타입 등록기)이다. TypeRegistry 뒤에 선언해 먼저 소멸시킨다.
    UniquePtr<ModuleTypeRegistrations> moduleTypes_;
    UniquePtr<ObjectRegistry> objects_;
    // GC 표식 scheduler다(17.4절). World보다 먼저 선언해 나중에 소멸시킨다 — Shutdown은 World를
    // 모두 파괴한 뒤 끝낸다.
    UniquePtr<WorkerScheduler> gcScheduler_;
    // 프로젝트 WorldSettings 클래스다(WorldSettingsClass).
    TypeId worldSettingsType_;
    // 대기 작업 등록소다(Docs/Design/ProgressReporting 8장 — 엔진 묶음의 Engine 모듈 소유, 빌림).
    // 엔진 묶음을 시작한 뒤 찾고 묶음을 놓기 전에 비운다.
    PendingWorkRegistry* pendingWork_ = nullptr;
    SubsystemCollection<EngineSubsystem, Engine> subsystems_;
    // 계약 키 하나와 그 주인 Subsystem이다(FindOuterObject — 16.7절).
    struct OuterObjectOwner {
        SubsystemKey key = nullptr;
        EngineSubsystem* owner = nullptr;
        const char* name = "";
    };

    // Subsystem 초기화 뒤 모은 계약 키다. Subsystem 정리 직전에 비운다.
    Array<OuterObjectOwner> outerObjects_;
    Array<WorldContext> worlds_;
    EngineTime time_;
    EngineState state_ = EngineState::Uninitialized;
    uint64 lastClock_ = 0;
    uint64 frameNanoseconds_ = 0;
    // 이번 프레임에서 뺀 시간이다(ExcludeElapsedTime, ResumeAfterStop).
    uint64 excludedNanoseconds_ = 0;
    uint64 worldTickNanoseconds_ = 0;
    uint32 initializedSteps_ = 0;
    // 종료 hook 단계의 진행 정도다(재시도 때 같은 hook을 다시 부르지 않는다).
    uint32 shutdownProgress_ = 0;
    // 전체 수집 요청 마커다(0·1, platform atomic — 다른 스레드가 세우고 프레임이 소비한다).
    uint32 fullCollectionRequested_ = 0;
    bool inFrame_ = false;
    // 4단계(World Tick) 동안과 World 파괴(DestroyWorldNow) 동안 참이다. 이때 DestroyWorld는 5단계로
    // 미룬다(World 배열을 도는 중이거나 정리 hook 안이다).
    bool deferWorldDestroy_ = false;
    // RunFrame 전체 동안 참이다(IsInFrame — inFrame_은 5단계에서 잠시 거짓이다).
    bool frameRunning_ = false;
    // RunFrame의 World Tick 반복(4단계) 동안 참이다. 그 안에서는 동기 구간을 열 수 없다.
    bool worldTicking_ = false;
    // EngineBlockingSection이 열려 있는 동안 참이다.
    bool blockingAllowed_ = false;
    // Shutdown이 도는 동안 참이다(재진입 Busy).
    bool shutdownRunning_ = false;
    bool exitRequested_ = false;
    // 엔진을 소유한 게임 스레드다(Initialize를 부른 스레드, 0이면 아직 없음). RequestExit 검사에
    // 쓴다.
    uint64 ownerThread_ = 0;
    // maxFrames에 닿아 스스로 종료를 요청했는지다(Run 종료 사유).
    bool maxFramesReached_ = false;
    // 설정 Sync가 실패하고 있는지다(연속 실패는 첫 번째만 Error로 남긴다).
    bool settingsSyncFailing_ = false;
    // 앞 프레임의 대기 작업 적용이 실패했다(연속 실패는 첫 번째만 알린다).
    bool pendingWorkFailing_ = false;
    // 진단 콘솔 명령을 이 Engine에 묶었다(BindConsoleCommands).
    bool consoleBound_ = false;
};

// World 안(WorldSubsystem 등)에서 EngineSubsystem을 찾는다(World의 바깥 조회 창 — 16.3절 ERD10).
// 조회 창이 닫힌 뒤(PreDeinitialize·Deinitialize)나 없으면 nullptr이다.
template <class T>
T* GetEngineSubsystem(const World& world) noexcept {
    static_assert(IsBaseOfV<EngineSubsystem, T>);
    return static_cast<T*>(
        static_cast<EngineSubsystem*>(world.FindOuterSubsystem(SubsystemKeyOf<T>())));
}

} // namespace rocks
