#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>

namespace rocks {

class EditorPackageSet;
class GameInstanceClient;

} // namespace rocks

namespace rocks::editor {

// Tryout 세션 상태다(Docs/Design/RocksStrata/35-Tryout.ko.md 35.4절).
enum class TryoutState : uint8 {
    // 아직 Start하지 않았다.
    Idle,
    // Engine이 돈다(pause 중도 여기다 — IsPaused로 본다).
    Running,
    // Stop을 시작했지만 Engine Shutdown이 Busy라 다음 Step에 다시 한다.
    Stopping,
    // 끝났다(Engine을 놓았다).
    Stopped,
    // Start가 실패했다(만든 것을 정리했다).
    Failed
};

// 상태의 영어 이름이다(로그·시험).
ROCKS_EDITORBACKEND_API const char* TryoutStateName(TryoutState state) noexcept;

// Tryout Engine의 GC 표식 worker 수 기본값이다(35.6절 — 편집기 작업자와 CPU를 나눠 쓴다).
inline constexpr uint32 TryoutDefaultGcWorkers = 2;
// 기본 맵 이름이다(편집 레벨 이름을 모를 때 — 로그와 GameDirector::InitGame).
inline constexpr StringView TryoutDefaultMapName = "Tryout";

// Tryout 시작 설정이다. 빌린 값(로더·설정 문맥·game의 Span·defaultMap.options·subsystems)은
// 세션이 끝날 때까지 살아야 한다.
struct TryoutStartArgs {
    // 필수 — 프로세스 모듈 로더다(EngineConfig::modules). 같은 로더의 엔진 묶음을 셸이 하나 쥐면
    // Stop마다 묶음 모듈이 내려가지 않는다(STD175).
    ModuleLoader* modules = nullptr;
    // Tryout 설정 문맥이다(선택, 빌림 — STD180 2: 셸 설정 문맥과 따로 만들어 셸이 쥔 것을
    // 넘긴다).
    config::ConfigContext* settings = nullptr;
    // 게임 시작 설명이다(셸은 BuildGameStartConfig로 만든다 — Strata 35장 35.15절 ST10f).
    // defaultMap의 kind·prepare·populate는 세션이 덮어쓴다(Tryout World, 복제 본문 준비·편입).
    // defaultMap.name이 비면 mapName을 쓴다.
    GameInstanceConfig game;
    // 로더 밖 게임 리플렉션 모듈 등록 함수다(EngineConfig::registerModuleTypes — 선택).
    Result<void> (*registerModuleTypes)(ModuleRegistration&) noexcept = nullptr;
    // EngineSubsystem 목록이다(선택).
    Span<const EngineSubsystemType> subsystems;
    // 0보다 크면 이 값을 프레임 delta로 쓴다(시험·self-test — STD180).
    double fixedFrameDeltaSeconds = 0.0;
    uint32 gcWorkers = TryoutDefaultGcWorkers;
    // 세션 번호다(로그·Engine 문맥 — 호출자가 겹치지 않게 준다, 전체 계획 22.6절 SessionId).
    uint32 sessionId = 1;
    // 맵 이름이다(비면 TryoutDefaultMapName).
    StringView mapName;
    // 선택 — Engine이 빌릴 이름 pool이다(EngineConfig::sharedNames —
    // Docs/Design/RocksStrata 40.12절 SN1a, 셸 pool). 빌림이고 세션보다 오래 산다. 없으면 Engine이
    // 자기 pool을 연다.
    NamePool* names = nullptr;
    // 선택 — Engine이 빌릴 태그 사전이다(EngineConfig::sharedTags — Docs/Design/RocksStrata
    // 40.12절 SN1b, 셸 사전이라 편집 World와 같은 번호). 빌림이고 세션보다 오래 살며 C++ 선언
    // 결합을 마쳤다. 없으면 Engine이 C++ 선언만으로 자기 사전을 빌드한다.
    const tags::TagDictionary* tags = nullptr;
    // 선택 — 세션 Engine의 loop hook이다(EngineConfig::hooks — 53.2절 STD381, 셸의 게임 화면).
    // 빌림이고 세션보다 오래 산다.
    EngineLoopHooks* hooks = nullptr;
    // 선택 — 레벨의 prefab 배치를 펼칠 편집기 패키지다(Docs/Design/Prefab/38-Pf10Stages.ko.md
    // 16.45.16절). 주면 편집 중인 prefab을 쿠킹한 모양으로 펼친다. names가 이 패키지의 이름
    // pool이어야 한다. 빌림이고, 게임이 프레임을 도는 동안 산다. 없으면 쿠킹한 prefab으로 펼치는데,
    // 편집 레벨의 배치는 쿠킹한 배치가 아니라서 펼쳐지지 않는다.
    EditorPackageSet* packages = nullptr;
};

// Tryout 세션 하나다(Docs/Design/RocksStrata/35-Tryout.ko.md STD175 — 세션 = Engine 하나, UE
// UEditorEngine::StartPlayInEditorSession·EndPlayMap 대응). Start가 Engine을 초기화하고
// GameInstanceClient가 기본 맵을 Tryout World로 열며, 본문이 편집 World의 주 Level이면 prepare가
// 복제 본문을 준비해 Director 선택이 그 WorldSettings(directorOverride)를 보게 하고 populate가
// 편입한다(PrepareTryoutLevel·AdoptPreparedTryoutLevel — Strata 40.20절 TRP1, WorldSettings 4.4절
// 7). 주 Level이 아니면 populate가 바로 편입한다(AdoptTryoutLevel). 셸 프레임마다 Step이 RunFrame
// 한 번을 돌리고, RequestStop 뒤 다음 Step이 Engine을 끝낸다.
//
// 사용 예(셸 프레임 경계 — RunFrame 밖에서만 부른다):
//   TryoutSession session(allocator);
//   if (auto started = session.Start(Move(args), Move(body)); !started) { /* Error 로그 끝남 */ }
//   ... 셸 프레임마다: (void)session.Step();
//   session.RequestStop();
//   (void)session.Step();                    // 여기서 Engine Shutdown → Stopped
//
// 수명: Start에 넘긴 빌린 값은 Stopped까지 산다. 소멸자는 Engine이 남았으면 Shutdown한다(Warning).
// 편집 World와 모듈 로더 스레드(게임 스레드) 전용이다.
class ROCKS_EDITORBACKEND_API TryoutSession final {
public:
    explicit TryoutSession(Allocator& allocator) noexcept;
    ~TryoutSession();

    TryoutSession(const TryoutSession&) = delete;
    TryoutSession& operator=(const TryoutSession&) = delete;

    // 세션을 시작한다: Engine 초기화(엔진 묶음·타입 등록·GameInstance) → 기본 맵을 Tryout World로
    // 열고 body를 편입 → BeginPlay. 성공하면 Running이다. 실패하면 만든 것을 거꾸로 정리하고
    // Failed다. 원인 Error는 실패한 쪽(Engine·편입)이 남기고 세션은 다시 기록하지 않는다 — 세션
    // 기록은 문맥 "Session=Tryout<n>"이 붙는다(편입 실패의 진단은 Diagnostic()). Engine 정리가
    // Busy로 끝나지 않으면 Stopping에 남고 다음 Step이 마저 정리한 뒤 Failed다. 오류: Idle이 아님
    // Busy, 로더 없음 InvalidArgument, Engine 초기화·맵 열기·편입의 오류, 할당 실패.
    Result<void> Start(TryoutStartArgs&& args, TryoutLevelBody&& body) noexcept;

    // 끝내기를 요청한다(표시만 — 다음 Step이 끝낸다, UE RequestEndPlayMap). Start 안에서 불러도
    // 된다: 시작을 마친 뒤 첫 Step이 끝낸다(첫 Awake에서 디버거에 멈춘 채 Stop을 누른 때). 그 밖에
    // Running이 아니면 아무것도 하지 않는다.
    void RequestStop() noexcept;

    // 셸 프레임 한 번이다: 끝내기 요청이 있거나 Stopping이면 Engine Shutdown(Busy면 Stopping에
    // 남고 다음 Step에 다시 — Warning 한 번), 아니면 RunFrame 한 번. pause 중이면 RunFrame 전에
    // 그 뒤 생긴 World에도 pause를 건다. 게임이 Engine::RequestExit를 부르면 끝내기 요청으로 본다
    // (UE PIE quit → RequestEndPlayMap). Stopped·Failed면 아무것도 하지 않는다. 오류: Idle
    // InvalidArgument, RunFrame 안에서 부름 Busy(호출 순서 오류 — STD180 4), RunFrame의 오류
    // (Engine이 이미 기록했다 — 세션은 계속 돈다), Shutdown의 Busy 밖 오류.
    Result<void> Step() noexcept;

    // 세션 Engine의 모든 World를 pause·resume한다(UE bDebugPauseExecution — 35.5절 5). World의
    // 디버그 pause(World::SetDebugPaused)라서 게임이 스스로 건 pause는 Resume 뒤에도 남는다(엔진
    // 런타임 5.1절). pause 중에도 Step은 RunFrame을 돌린다. 오류: Running이 아님 InvalidArgument,
    // RunFrame 안 Busy.
    Result<void> SetPaused(bool paused) noexcept;

    bool IsPaused() const noexcept {
        return paused_;
    }

    // pause 중 다음 RunFrame이 정확히 한 tick을 돌게 한다(UE bDebugFrameStepExecution). 모든
    // World가 pause인지 먼저 보고 건다(일부에만 걸리지 않는다). 오류: Running이 아님·pause 중이
    // 아님 InvalidArgument(GameClock 규칙), RunFrame 안 Busy, World 시계의 오류.
    Result<void> RequestSingleStep() noexcept;

    TryoutState State() const noexcept {
        return state_;
    }

    // 다음 Step이 Engine을 끝내는지다(끝내기 요청이 있거나 Stopping). 셸이 끝나기 직전을 알릴 때
    // 본다.
    bool WillStop() const noexcept {
        return state_ == TryoutState::Stopping || stopRequested_;
    }

    uint32 Id() const noexcept {
        return sessionId_;
    }

    // 세션 Engine이다(Running·Stopping에서만 non-null). Step·Start 밖에서 읽기만 한다.
    Engine* GetEngine() const noexcept {
        return engine_.Get();
    }

    // 세션의 GameInstance를 돌리는 client다(Running·Stopping에서만 non-null). Step·Start 밖에서
    // 쓴다.
    GameInstanceClient* Client() const noexcept {
        return client_.Get();
    }

    // 세션 Engine의 Engine Subsystem을 키로 찾는다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절
    // f-D4 — 셸이 저장 compile 뒤 ScriptGameSubsystem::ReloadProgram을 부를 때). 셸 프레임
    // 경계(RunFrame 밖)에서, Tryout 설정 문맥 묶음 안에서 부른다. 오류: Running이 아님
    // WrongContext(시작 전·끝남·끝내는 중), RunFrame 안 Busy(호출 순서 오류 — STD180 4), 그 키의
    // Subsystem 없음 NotFound.
    //
    // 사용 예:
    //   auto script = session.FindEngineSubsystem<ScriptGameSubsystem>();
    //   if (script) { (void)script.Value()->ReloadProgram(); }
    Result<EngineSubsystem*> FindEngineSubsystem(SubsystemKey key) noexcept;

    template <class T>
    Result<T*> FindEngineSubsystem() noexcept {
        auto found = FindEngineSubsystem(SubsystemKeyOf<T>());
        if (!found) {
            return Result<T*>::Failure(found.Error());
        }

        return Result<T*>::Success(static_cast<T*>(found.Value()));
    }

    // 편입 결과다(Start가 성공한 뒤 의미가 있다).
    const TryoutLevelAdoption& Adoption() const noexcept {
        return adoption_;
    }

    // 마지막 편입 실패의 본문 진단이다(없으면 None).
    AssetDiagnosticCode Diagnostic() const noexcept {
        return diagnostic_;
    }

    // Start 뒤 Step이 돌린 RunFrame 수다.
    uint64 Frames() const noexcept {
        return frames_;
    }

private:
    // 레벨 사본을 world에 넣을 채비를 한다: 배치의 prefab을 댈 공급을 주고, 사본과 그 prefab의
    // Sparks 클래스가 쓰는 에셋을 상주시킨다(Docs/Design/SparksRelease.ko.md 4.1.1절). 오류: 공급을
    // 주지 못함.
    Result<void> SupplyLevel(World& world) noexcept;
    // classes가 쓰는 에셋을 상주시킨다. 올리지 못한 것은 Warning이고 레벨은 연다.
    void HoldClassAssets(Span<const TypeId> classes) noexcept;

    // GameInstanceClient가 기본 맵을 열 때 부른다(MapPrepare — 본문이 주 Level일 때만 단다). 복제
    // 본문을 편입 전 PreparedLevel로 준비한다(adoption_의 제거 수를 채운다).
    static Result<PreparedLevel> PrepareTryoutWorld(World& world, void* context) noexcept;

    // GameInstanceClient가 기본 맵을 열 때 부른다(MapPopulate) — prepared가 있으면 그것을, 없으면
    // 복제 본문을 바로 편입한다.
    static Result<void> PopulateTryoutWorld(World& world, PreparedLevel* prepared,
                                            void* context) noexcept;

    // Engine을 끝낸다(Busy면 Stopping에 남는다). 끝나면 시작 실패 정리면 Failed, 아니면 Stopped다.
    Result<void> FinishStop() noexcept;
    // pause 중이면 pause가 아닌 World(그 뒤 열린 World)에 pause를 건다.
    void KeepPaused() noexcept;
    // Engine·client를 놓는다.
    void ReleaseEngine() noexcept;

    Allocator& allocator_;
    TryoutState state_ = TryoutState::Idle;
    uint32 sessionId_ = 0;
    bool stopRequested_ = false;
    // Start가 Engine을 초기화하는 중이다(게임 코드가 돈다).
    bool starting_ = false;
    bool stopBusyNoted_ = false;
    bool paused_ = false;
    // 시작 실패 뒤 Engine 정리가 Busy로 남아 Stopping이다(끝나면 Failed).
    bool startFailed_ = false;
    uint64 frames_ = 0;
    String mapName_;
    // 로그 문맥 값 "Tryout<n>"이다(LogContextScope "Session").
    String contextName_;
    GameInstanceConfig game_{};
    TryoutLevelBody body_;
    EditorPackageSet* packages_ = nullptr;
    TryoutLevelAdoption adoption_{};
    AssetDiagnosticCode diagnostic_{};
    // 소멸 순서: Engine이 client를 쓰므로 Engine을 먼저 놓는다(ReleaseEngine).
    UniquePtr<GameInstanceClient> client_;
    UniquePtr<Engine> engine_;
};

} // namespace rocks::editor
