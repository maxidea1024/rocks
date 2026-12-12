#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>

namespace rocks {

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

// Tryout 시작 설정이다. 빌린 값(로더·설정 문맥·game의 Span·subsystems)은 세션이 끝날 때까지
// 살아야 한다.
struct TryoutStartArgs {
    // 필수 — 프로세스 모듈 로더다(EngineConfig::modules). 같은 로더의 엔진 묶음을 셸이 하나 쥐면
    // Stop마다 묶음 모듈이 내려가지 않는다(STD175).
    ModuleLoader* modules = nullptr;
    // Tryout 설정 문맥이다(선택 — STD180 2: 셸 설정 문맥과 따로 만든 것을 넘긴다).
    config::ConfigContext* settings = nullptr;
    // 게임 시작 설명이다(SP-GM1 전에는 호출자가 만든다). defaultMap의 kind·populate는 세션이
    // 덮어쓴다(Tryout World, 복제 본문 편입). defaultMap.name이 비면 mapName을 쓴다.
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
};

// Tryout 세션 하나다(Docs/Design/RocksStrata/35-Tryout.ko.md STD175 — 세션 = Engine 하나, UE
// UEditorEngine::StartPlayInEditorSession·EndPlayMap 대응). Start가 Engine을 초기화하고
// GameInstanceClient가 기본 맵을 Tryout World로 열며, populate가 복제 본문을 편입한다
// (AdoptTryoutLevel). 셸 프레임마다 Step이 RunFrame 한 번을 돌리고, RequestStop 뒤 다음 Step이
// Engine을 끝낸다.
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
    // Failed다(Error 로그 한 번 — 편입 실패의 진단은 Diagnostic()). 오류: Idle이 아님 Busy, 로더
    // 없음 InvalidArgument, Engine 초기화·맵 열기·편입의 오류, 할당 실패.
    Result<void> Start(TryoutStartArgs&& args, TryoutLevelBody&& body) noexcept;

    // 끝내기를 요청한다(표시만 — 다음 Step이 끝낸다, UE RequestEndPlayMap). Running이 아니면
    // 아무것도 하지 않는다.
    void RequestStop() noexcept;

    // 셸 프레임 한 번이다: 끝내기 요청이 있거나 Stopping이면 Engine Shutdown(Busy면 Stopping에
    // 남고 다음 Step에 다시 — Warning 한 번), 아니면 RunFrame 한 번. Stopped·Failed면 아무것도 하지
    // 않는다. 오류: Idle InvalidArgument, RunFrame의 오류(Engine이 이미 기록했다 — 세션은 계속
    // 돈다), Shutdown의 Busy 밖 오류.
    Result<void> Step() noexcept;

    // 세션 Engine의 모든 World를 pause·resume한다(UE bDebugPauseExecution — 35.5절 5). pause 중에도
    // Step은 RunFrame을 돌린다. 오류: Running이 아님 InvalidArgument.
    Result<void> SetPaused(bool paused) noexcept;

    bool IsPaused() const noexcept {
        return paused_;
    }

    // pause 중 다음 RunFrame이 정확히 한 tick을 돌게 한다(UE bDebugFrameStepExecution). 오류:
    // Running이 아님 InvalidArgument, pause 중이 아님 InvalidArgument(GameClock 규칙), World 시계의
    // 오류.
    Result<void> RequestSingleStep() noexcept;

    TryoutState State() const noexcept {
        return state_;
    }

    uint32 Id() const noexcept {
        return sessionId_;
    }

    // 세션 Engine이다(Running·Stopping에서만 non-null). Step·Start 밖에서 읽기만 한다.
    Engine* GetEngine() const noexcept {
        return engine_.Get();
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
    // GameInstanceClient가 기본 맵을 열 때 부른다(MapPopulate) — 복제 본문을 편입한다.
    static Result<void> PopulateTryoutWorld(World& world, void* context) noexcept;

    // Engine을 끝낸다(Busy면 Stopping에 남는다).
    Result<void> FinishStop() noexcept;
    // Engine·client를 놓는다.
    void ReleaseEngine() noexcept;

    Allocator& allocator_;
    TryoutState state_ = TryoutState::Idle;
    uint32 sessionId_ = 0;
    bool stopRequested_ = false;
    bool stopBusyNoted_ = false;
    bool paused_ = false;
    uint64 frames_ = 0;
    String mapName_;
    GameInstanceConfig game_{};
    TryoutLevelBody body_;
    TryoutLevelAdoption adoption_{};
    AssetDiagnosticCode diagnostic_ = AssetDiagnosticCode::None;
    // 소멸 순서: Engine이 client를 쓰므로 Engine을 먼저 놓는다(ReleaseEngine).
    UniquePtr<GameInstanceClient> client_;
    UniquePtr<Engine> engine_;
};

} // namespace rocks::editor
