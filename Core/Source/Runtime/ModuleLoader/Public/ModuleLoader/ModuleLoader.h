#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleReport.h>
#include <ModuleLoader/ModuleTypeRegistrar.h>
#include <ModuleLoader/ProjectManifestPluginCheck.h>

namespace rocks {

namespace detail {

struct ModuleLoaderTestAccess;

} // namespace detail

// 모듈 하나의 상태다(Docs/Design/ModuleLoader 3.4절). BinaryLoaded(Modular)는 ML4에 더한다.
enum class ModuleState : uint8 {
    // 시작한 적이 없다.
    NotLoaded,
    // 의존 시작 또는 Startup이 진행 중이다.
    Starting,
    // Startup이 성공했다.
    Started,
    // 묶음 종료 절차가 이 모듈을 내리는 중이다(PreUnload 뒤 Shutdown 전후).
    ShuttingDown,
    // 내렸다. 다시 Load할 수 있다(새 수명 객체를 만든다).
    Stopped,
    // 마지막 시작이 실패했다(수명 객체 생성 또는 Startup). 다시 Load하면 처음부터 시도한다.
    Failed
};

// 동시에 붙일 수 있는 타입 등록기의 최대 수다(동시에 사는 Engine마다 하나 —
// Docs/Design/ModuleLoader 3.11절).
inline constexpr usize MaxTypeRegistrars = 8;

// 모듈의 종료 시점을 정하는 묶음이다(3.3절). 안쪽 묶음일수록 값이 크다.
enum class ModuleGroup : uint8 {
    // 부트 모듈·EarliestPossible: 로더와 같이 산다.
    Process,
    // PostConfigInit: HostSettings·LogHost와 같이 산다.
    Host,
    // PreDefault–PostEngineInit: Engine 수명에 묶인다.
    Engine
};

// Changed 이벤트의 종류다. Unloaded는 실행 중 해제(ML6)가 낸다.
enum class ModuleChange : uint8 {
    Started,
    Unloaded
};

// 진단용 열거자 이름이다. 모르는 값은 "Unknown"이다. 반환 문자열은 정적 수명이다.
const char* ModuleStateName(ModuleState state) noexcept;
const char* ModuleGroupName(ModuleGroup group) noexcept;

// 단계가 속한 묶음이다(3.3절 테이블). EarliestPossible은 Process, PostConfigInit은 Host,
// PreDefault부터 PostEngineInit까지는 Engine이다. None은 묶음이 없으므로 쓰지 않는다(Process를
// 돌려준다).
constexpr ModuleGroup LoadingPhaseGroup(LoadingPhase phase) noexcept {
    switch (phase) {
    case LoadingPhase::EarliestPossible:
    case LoadingPhase::None:
        return ModuleGroup::Process;
    case LoadingPhase::PostConfigInit:
        return ModuleGroup::Host;
    case LoadingPhase::PreDefault:
    case LoadingPhase::Default:
    case LoadingPhase::PostDefault:
    case LoadingPhase::PostEngineInit:
        return ModuleGroup::Engine;
    }

    return ModuleGroup::Process;
}

// 모듈 시작 관찰자다(Docs/Design/ModuleLoader 3.16절). 시작 진행
// 표시(Docs/Design/SplashScreen 8.1절)가 StartPhase의 모듈 수와 지금 시작하는 모듈 이름을 받는다.
// 로더는 진행 보고(Progress 모듈)를 모른다 — 로더는 Launch 부트 묶음이라 의존을 늘리면 모든
// 프로그램의 부트 묶음이 커진다. Progress 구간은 관찰자를 건 쪽(Engine의 ModuleStartProgress)이
// 연다.
//
// 불리는 때(로더 스레드, StartPhase 하나 안에서 이 순서): phaseBegin(이번 호출이 시작할 모듈 수 —
// 요청 시 적재 행과 이미 시작한 모듈은 빼고 센다) → 단계 행 하나를 시작하기 직전마다
// moduleStarting(이름) → 끝날 때(실패 포함) phaseEnd. 이미 돈 단계만 부른 호출은 아무것도 부르지
// 않는다. 의존으로 함께 시작한 모듈은 따로 알리지 않는다(그 행의 시작 안에 든다). 관찰자 안에서
// 로더를 부르지 않는다. 모두 null일 수 있다.
struct ModuleStartObserver {
    void (*phaseBegin)(void* context, usize moduleCount) noexcept = nullptr;
    void (*moduleStarting)(void* context, StringView moduleName) noexcept = nullptr;
    void (*phaseEnd)(void* context) noexcept = nullptr;
    void* context = nullptr;
};

// 모듈 로더다(UE FModuleManager 대응, 3.4절). 빌드가 만든 모듈 테이블(Monolithic
// GeneratedModuleTable, Modular 모듈 manifest — TryCreateFromManifest)로 모듈을
// 단계(StartPhase)나 이름(Load)으로 의존 순서대로 시작하고, 묶음마다 시작 역순으로 내린다.
// 프로세스에 하나이고 Launch가 소유한다(MD4 — launch::ApplicationContext::Modules()). 전역 접근자는
// 없다. 필요한 곳은 참조를 받는다.
//
// 사용 예(Launch·엔진 호스트·Engine이 나눠 하는 일, 3.11절):
//   auto created = ModuleLoader::TryCreate(allocator, GeneratedModuleTable());
//   UniquePtr<ModuleLoader> loader = Move(created.Value());
//   ModuleLoadReport boot = loader->StartPhase(LoadingPhase::EarliestPossible); // Launch
//   ...HostSettings·LogHost...
//   ModuleLoadReport host = loader->StartPhase(LoadingPhase::PostConfigInit);   // 엔진 호스트
//   ModuleLoadReport engine = loader->StartEngineGroup(); //
//   Engine::Initialize(PreDefault–PostDefault) if (!engine.IsOk()) { ...기록하고 시작 중단... }
//   loader->Load("Probe");                                // 요청 시 적재 모듈
//   auto* probe = loader->Find<ProbeModule>("Probe");
//   loader->ShutdownEngineGroup();                        // Engine::Shutdown
//   loader->ShutdownGroup(ModuleGroup::Host);             // 엔진 호스트
//   loader->ShutdownGroup(ModuleGroup::Process);          // Launch 정리
//
// 스레드: Load·StartPhase·엔진 묶음·ShutdownGroup·Services·Changed 구독은 로더 스레드에서만 한다.
// 로더 스레드는 로더를 만든 스레드이고 AdoptCurrentThread로만 바뀐다.
// Load·StartPhase·StartEngineGroup은 다른 스레드에서 부르면 WrongThread report이고,
// ShutdownGroup·ShutdownEngineGroup은 Fatal이다. IsStarted·State·Find·LeaseCount는 어느
// 스레드에서든 부를 수 있다(상태 칸을 원자적으로 읽는다). 다른 스레드에서 얻은 수명 객체 포인터는
// 그 모듈이 내려가기 전까지만 유효하며, 내리는 시점과의 동기화는 호출자 책임이다.
//
// 재진입: 모듈 Startup 안에서 다른 모듈을 Load할 수 있다. Load가 진행 중일 때(모듈 Startup, 중첩
// Load, Changed 구독자 안)나 묶음 종료 콜백(PreUnload·Shutdown) 안에서 ShutdownGroup을 부르면
// Fatal이다(시작 중인 의존 사슬 아래에서 모듈을 내리지 않게).
namespace detail {

struct ModuleManifestData;

} // namespace detail

namespace platform {

class DynamicLibraryLease;

} // namespace platform

class ROCKS_MODULELOADER_API ModuleLoader final {
    struct CreateTag {
        explicit CreateTag() = default;
    };

public:
    // table로 로더를 만든다. table의 행 배열과 진입 기술은 로더보다 오래 산다(생성 TU의 정적 상수).
    // allocator는 모듈 기록·수명 객체·서비스 테이블·이벤트 구독 저장소에 쓰며 로더보다 오래 산다.
    // 만든 스레드가 로더 스레드가 된다. 현재 묶음은 프로세스 묶음이다.
    // 실패:
    // - InvalidArgument: 테이블이 비었거나, 이름이 빈 값·식별자가 아니거나 겹치거나, 진입 함수가
    //   null이거나, 의존이 테이블에 없거나 앞 행이 아니거나, 진입 기술의 entryVersion이
    //   ModuleEntryVersion이 아니거나 이름이 행 이름과 다르거나 create가 null이다.
    // - 할당 실패는 allocator의 오류다.
    static Result<UniquePtr<ModuleLoader>> TryCreate(Allocator& allocator,
                                                     ModuleTable table) noexcept;

    // Modular 실행 파일의 로더를 모듈 manifest로 만든다(Docs/Design/ModuleLoader 3.5·3.13·
    // 3.14절). manifestPath(절대 경로, UTF-8)의 manifest를 엄격하게 해석하고, 모든 행(호스트 모듈
    // 포함)의 공유 라이브러리를 의존 순서로 적재해 export 진입점 RocksModuleEntry로 진입 기술을
    // 얻은 뒤(Prepare) TryCreate와 같은 로더를 만든다. 로더가 manifest 테이블과 라이브러리를
    // 소유하며, 로더 소멸이 모든 모듈을 내린 뒤 라이브러리를 적재 역순으로 닫는다. Launch의 Modular
    // 진입이 부른다. 실패하면 report에 코드·실패 모듈·단계·문구를 채우고(호출자가 한 번 기록한다)
    // 이미 연 라이브러리를 닫는다:
    // - NotFound(manifest·모듈 파일이 없다) → ErrorCode::NotFound.
    // - Incompatible(manifest 경로가 절대 경로가 아님·읽기 실패·형식·키, 파일 크기, 진입 기술 대조)
    //   → InvalidArgument(할당 실패는 OutOfMemory).
    // - OsLoadFailed(OS 적재 실패 — nativeError·OS 문구) → DependencyFailed.
    // - EntryMissing(RocksModuleEntry가 없다) → NotFound.
    //
    // 사용 예(Launch의 Modular 진입):
    //   ModuleLoadReport report;
    //   auto created = ModuleLoader::TryCreateFromManifest(allocator, manifestPath, report);
    //   if (!created) {
    //       Log::Error(LogLaunch, "Module {Module} failed at {Stage}: {Message}", report.failed,
    //                  report.stage, report.message);
    //   }
    static Result<UniquePtr<ModuleLoader>> TryCreateFromManifest(Allocator& allocator,
                                                                 StringView manifestPath,
                                                                 ModuleLoadReport& report) noexcept;

    // 프로젝트 manifest(게임 Editor 빌드가 쓴 게임 모듈 행 — Docs/Design/RocksStrata 30.4절 2)를
    // 이 로더 테이블 뒤에 붙인다. manifestPath(절대 경로, UTF-8)를 TryCreateFromManifest와 같은
    // 규칙으로 해석하되 프로젝트 manifest 규칙을 더한다: 최상위 키 targetPlugins를 더한 일곱, 머리
    // 값(buildId·engineVersion·toolchainFingerprint)이 실행 파일 manifest와 같음, plugins 항목은
    // { name, manifest, root }(root "Engine"은 실행 파일 manifest가 같은 이름·경로로 이미 실은 엔진
    // 플러그인 — 읽지 않음, "Project"는 프로젝트 manifest 폴더의 부모 + "Plugins/…"의 플러그인
    // manifest — 그 행도 붙인다), 호스트 행 없음, 모든 order가 기존 최대 order보다 큼, 이름이 기존
    // 행과 겹치지 않음, 의존은 기존 행이나 앞선 붙인 행. 그다음 붙인 행만 Prepare(OS 적재·진입
    // 기술)하고 테이블을 기존 행 + 붙인 행으로
    // 바꾼다. 이후 StartPhase·Load·Table·EntryAt이 붙인 행을 포함한다.
    //
    // check가 있으면 해석 뒤·라이브러리를 열기 전에 manifest의 plugins 이름과 targetPlugins를 넘겨
    // 대조한다(Docs/Design/RocksStrata 30.4절 5 ST7b2d — 로더는 플러그인 기술자를 모른다). check는
    // 이 호출 동안 살아 있어야 한다.
    //
    // 전부 또는 아무것도: 실패하면 붙이며 연 라이브러리를 닫고 테이블은 붙이기 전 그대로다(호출자는
    // 엔진 전용으로 계속할 수 있다). report 코드:
    // - WrongThread: 로더 스레드가 아니다.
    // - NotSupported: manifest로 만든 로더가 아니다(정적 테이블 로더·Monolithic).
    // - InvalidState: 이미 붙였거나, 시작했던 모듈·발급한 lease가 있거나, 단계를 돌았다(테이블을
    //   바꾸면 기록 주소가 바뀐다 — Launch가 부트 단계 전에 부른다).
    // - Incompatible·단계 "Plugins": check가 거부했다(문구는 check의 까닭).
    // - NotFound·Incompatible·OsLoadFailed·EntryMissing: TryCreateFromManifest와 같다.
    //
    // 사용 예(Launch — 부트 단계 전):
    //   ModuleLoadReport report;
    //   if (!loader.TryAttachManifest(projectManifestPath, report, &descriptorCheck)) {
    //       Log::Warning(LogLaunch, "Project modules were not loaded ({Code}): {Message}",
    //                    ModuleLoadCodeName(report.code), report.message);
    //   }
    bool TryAttachManifest(StringView manifestPath, ModuleLoadReport& report,
                           ProjectManifestPluginCheck* check = nullptr) noexcept;

    // names의 모듈을 테이블에서 뺀다(Docs/Design/BuildTargets 3.13절 — 프로젝트가 켜지 않은 엔진
    // 플러그인의 모듈). 뺀 모듈은 처음부터 없던 것과 같다: Table·State에 보이지 않고, 단계 실행이
    // 시작하지 않고, Load는 NotFound이며, 설정과 타입도 등록되지 않는다. 테이블에 없는 이름은
    // 건너뛴다. 뺀 행의 수를 돌려준다. 이미 연 공유 라이브러리는 로더가 끝날 때 닫는다.
    //
    // 어떤 모듈도 시작하기 전에, 프로젝트 manifest를 붙인 뒤에 부른다(뺀 뒤의 TryAttachManifest는
    // InvalidState다). 플러그인마다 나누어 여러 번 불러도 된다. 실패하면 테이블은 그대로다. 오류:
    // - WrongThread: 로더 스레드가 아니다.
    // - Busy: 이미 시작했던 모듈이나 발급한 lease가 있거나, 단계를 돌았다.
    // - InvalidArgument: 붙인 프로젝트 행을 빼려 했거나, 남는 행이 없다.
    // - DependencyFailed: 남는 모듈이 뺄 모듈에 의존한다.
    // - 할당 실패는 allocator의 오류다.
    //
    // 사용 예(Launch — 부트 단계 전):
    //   const StringView off[] = {"GltfImporter", "UsdImporter"};
    //   if (auto excluded = loader.TryExcludeModules(off); !excluded) {
    //       Log::Warning(LogLaunch, "Disabled plugins stay loaded: {Error}",
    //                    ErrorCodeName(excluded.Error()));
    //   }
    Result<usize> TryExcludeModules(Span<const StringView> names) noexcept;

    // 붙인 프로젝트 manifest의 행 수다(TryAttachManifest가 성공하기 전에는 0). 붙인 행은 테이블의
    // [ModuleCount() - AttachedModuleCount(), ModuleCount())다.
    usize AttachedModuleCount() const noexcept;

    // 실행 파일 manifest plugins 항목의 수와 이름(manifest 순서)이다. 모듈 없는 프로젝트의 엔진
    // 플러그인 대조에 쓴다(30.4절 5 ST7b2d). manifest로 만든 로더가 아니면 0이다. 이름은 로더와
    // 같이 산다. index는 [0, ManifestPluginCount())다.
    usize ManifestPluginCount() const noexcept;
    StringView ManifestPluginName(usize index) const noexcept;

    // TryCreate 전용이다(UniquePtr::TryMake가 부른다). 직접 부를 수 없다.
    ModuleLoader(CreateTag, Allocator& allocator, ModuleTable table) noexcept;

    // 아직 시작해 있는 모듈을 안쪽 묶음부터 종료 절차로 내린 뒤 모든 수명 객체를 파괴한다. 엔진
    // 묶음 사용자(StartEngineGroup)가 남아 있으면 Fatal이다.
    // SupportsAutomaticShutdown() == false 모듈은 Shutdown 없이 객체만 파괴한다(UE와 같다). 로더
    // 스레드에서 파괴한다. 발급한 lease가 남아 있으면 Fatal이다(lease 해제가 파괴된 기록을 쓰지
    // 않게). 호스트는 파괴 전에 ModulesWithLeases로 남은 lease를 진단해 기록한다. 타입 등록기가
    // 붙어 있으면 그 등록을 되돌리고 모두 뗀다(등록기는 그때까지 살아 있어야 한다).
    ~ModuleLoader() noexcept;

    ModuleLoader(const ModuleLoader&) = delete;
    ModuleLoader& operator=(const ModuleLoader&) = delete;

    // name 모듈을 시작한다. 테이블의 의존을 먼저 의존 순서로 시작하고(MD7), 이미 시작해 있으면 할
    // 일 없이 성공이다. Failed·Stopped 모듈은 처음부터 다시 시도한다. 실패 report(3.4절 코드표):
    // NotFound(테이블에 없음), StartupFailed(이 모듈의 생성·Startup 실패, error에 모듈 오류),
    // DependencyFailed(의존 실패, failed에 처음 실패한 모듈), Cycle(시작 중인 모듈 재적재),
    // WrongThread, ShuttingDown. 실패해도 이미 시작한 의존 모듈은 내리지 않는다 — 호출자가 시작을
    // 중단하고 ShutdownGroup으로 정리한다(3.3절).
    // 성공한 모듈마다 Changed(name, Started)를 시작 순서대로 낸다.
    ModuleLoadReport Load(StringView name) noexcept;

    // 아직 돌지 않은 단계부터 phase까지 차례로 돈다(3.3·3.11절, MD6). 단계마다 현재 묶음을 그
    // 단계의 묶음(LoadingPhaseGroup)으로 바꾸고, 테이블 순서(의존 순서)로 그 단계 값을 가진 행
    // 가운데 요청 시 적재 행(onRequest)이 아닌 행을 Load처럼 시작한다. 이미 시작한 모듈은 할 일이
    // 없다.
    // - 이미 돈 단계를 다시 부르면 할 일 없이 성공이다(UE와 같다).
    // - 실패하면 그 단계를 멈추고 report를 돌려준다(requested는 실패한 단계 이름 — 부른 단계보다
    // 앞일
    //   수 있다, 나머지는 Load와 같다).
    //   그 단계는 돈 것으로 치지 않는다. 이미 시작한 모듈은 내리지 않는다 — 호출자가 그 묶음을
    //   ShutdownGroup으로 내린다.
    // - 로더 스레드가 아니면 WrongThread, 종료 중이면 ShuttingDown report다.
    // - 계약 위반은 Fatal이다: phase가 None이거나, 지금 묶음보다 앞 묶음의 단계를 부르거나(UE는
    //   Error 로그), Load 진행 중이거나 묶음 종료 콜백 안에서 부른다.
    ModuleLoadReport StartPhase(LoadingPhase phase) noexcept;

    // 단계 실행이 phase에서 시작할 모듈의 이름을 테이블 순서로 out 끝에 더한다(요청 시 적재 행은
    // 빼고, 이미 시작한 모듈도 넣는다). 단계를 통째로 돌지 않고 모듈을 하나씩 Load하며 실패를 따로
    // 다루는 호스트가 쓴다(Docs/Design/BuildTargets 3.13절 — 에디터가 셸 뒤에 싣는 플러그인 모듈).
    // 이름은 정적 수명이다(모듈 테이블). None은 아무것도 더하지 않는다. 오류: 할당 실패(그때까지
    // 더한 이름은 남는다).
    //
    // 사용 예:
    //   Array<StringView> names(allocator);
    //   if (loader.AppendPhaseModules(LoadingPhase::PostEngineInit, names)) {
    //       for (const StringView name : names) {
    //           const ModuleLoadReport loaded = loader.Load(name);
    //       }
    //   }
    Result<void> AppendPhaseModules(LoadingPhase phase, Array<StringView>& out) const noexcept;

    // 모듈 시작 관찰자를 건다(빈 관찰자는 푼다). 이전 관찰자를 돌려주므로 거는 쪽이 끝날 때 되돌려
    // 놓는다(중첩 가능). 로더 스레드에서만 부르고 StartPhase 안(관찰자 콜백 포함)에서 부르지
    // 않는다.
    //
    // 사용 예:
    //   const ModuleStartObserver previous = loader.SetStartObserver(observer);
    //   loader.StartPhase(LoadingPhase::PostConfigInit);
    //   (void)loader.SetStartObserver(previous);
    ModuleStartObserver SetStartObserver(const ModuleStartObserver& observer) noexcept {
        const ModuleStartObserver previous = startObserver_;
        startObserver_ = observer;
        return previous;
    }

    // phase를 다 돌았는지다(ShutdownGroup이 그 묶음을 내리면 다시 false다). None은 false다.
    bool PhaseStarted(LoadingPhase phase) const noexcept;

    // 지금 묶음이다. 마지막으로 돈(또는 도는 중인) 단계의 묶음이고, Load로 시작하는 모듈이 여기에
    // 속한다(3.3절). 묶음을 내리면 바깥 묶음으로 돌아간다.
    ModuleGroup CurrentGroup() const noexcept {
        return currentGroup_;
    }

    // 엔진 묶음 사용자를 하나 더한다(MD9 참조 수 — 동시에 여러 Engine). 처음 사용자면
    // StartPhase(PostDefault)로 엔진 앞 단계(PreDefault·Default·PostDefault)를 돈다. 그것이
    // 실패하면 엔진 묶음을 스스로 내리고 사용자 수를 되돌린 뒤 실패 report를 돌려준다. 성공하면
    // 반드시 ShutdownEngineGroup으로 짝을 맞춘다. PostEngineInit은 각 Engine이 StartPhase로 부른다.
    // 로더 스레드가 아니면 WrongThread report다(사용자 수는 그대로). StartPhase와 같은 계약 위반은
    // Fatal이다.
    ModuleLoadReport StartEngineGroup() noexcept;

    // 엔진 묶음 사용자를 하나 뺀다. 마지막 사용자면 엔진 묶음을 내린다(ShutdownGroup(Engine)과 같은
    // 절차). 사용자가 없거나, 로더 스레드가 아니거나, ShutdownGroup과 같은 계약 위반이면 Fatal이다.
    void ShutdownEngineGroup() noexcept;

    // 지금 엔진 묶음 사용자 수다.
    usize EngineGroupUsers() const noexcept {
        return engineUsers_;
    }

    // group과 그보다 안쪽 묶음에서 시작한 모듈을 내린다(MD9, UE UnloadModulesAtShutdown 절차).
    // 1. SupportsAutomaticShutdown() == true인 Started 모듈을 시작 순번의 역순으로 고른다.
    // 2. 고른 모듈 전체의 PreUnload를 먼저 부른다. 이 동안 대상 모듈은 모두 Started로 보인다.
    // 3. 각 모듈의 Shutdown을 역순으로 부르고 수명 객체를 파괴한 뒤 상태를 Stopped로 바꾼다. 모듈은
    //    자기 Shutdown 직전에만 ShuttingDown이 되므로(UE bIsReady), Shutdown 동안 아직 내리지 않은
    //    의존 모듈은 Find로 보인다.
    // Changed는 내지 않는다. 진행 중의 Load는 ShuttingDown이다. Process 묶음을 내리면 그 뒤 모든
    // Load가 ShuttingDown이다(프로세스 종료). 호스트·엔진 묶음은 다시 시작할 수 있다(다음 Engine).
    // 내린 묶음과 안쪽 묶음의 단계는 다시 돌 수 있게 되돌리고 지금 묶음은 바깥 묶음이 된다(엔진
    // 묶음을 내리면 다음 Engine이 엔진 단계를 다시 돈다). 내릴 모듈이 없으면 할 일이 없다. 로더
    // 스레드가 아니거나, Load 진행 중이거나, 묶음 종료 콜백 안에서 부르거나, 엔진 묶음
    // 사용자(StartEngineGroup)가 남아 있으면 Fatal이다.
    void ShutdownGroup(ModuleGroup group) noexcept;

    // name 모듈이 Started인지다. 테이블에 없으면 false다.
    bool IsStarted(StringView name) const noexcept;

    // name 모듈의 상태다. 테이블에 없으면 빈 값이다. 다른 스레드에서는 읽는 순간의 값이다.
    Optional<ModuleState> State(StringView name) const noexcept;

    // name 모듈의 수명 객체다. Started 모듈만 돌려주고, 로더 스레드에서는 Startup 중(Starting)인
    // 모듈도 돌려준다(UE GetModule 규칙). 묶음 종료 중에는 자기 Shutdown이 시작된 모듈부터
    // null이다. 그 밖과 테이블에 없는 이름은 null이다.
    ModuleImplementation* Find(StringView name) const noexcept;

    // Find의 형식 있는 판이다. 검사 없이 static_cast한다(UE GetModuleChecked<T>). T는 그 모듈의
    // 수명 객체 클래스나 그 기반이어야 한다(계약).
    template <class T>
    T* Find(StringView name) const noexcept {
        return static_cast<T*>(Find(name));
    }

    // name 모듈에 발급한 lease 중 살아 있는 수다(3.6절 MD16, 진단용). 테이블에 없으면 0이다.
    usize LeaseCount(StringView name) const noexcept;

    // 테이블의 모듈 수다.
    usize ModuleCount() const noexcept;

    // manifest 로더의 호스트 모듈(manifest 행 host — 실행 파일 모듈) 공유 라이브러리에서 C 기호
    // symbol을 찾는다(3.14절 — Launch가 앱 기술 RocksApplicationDescription을 찾는다). 찾으면
    // true와 주소를 돌려주고, 주소는 lease가 살아 있는 동안 유효하다. 호출자는 로더를 파괴하기 전에
    // lease를 놓는다(남으면 라이브러리를 닫지 못한다). 정적 테이블 로더이거나 호스트 행이 없거나
    // 기호가 없으면 false다.
    bool FindHostSymbol(const char* symbol, void*& address,
                        platform::DynamicLibraryLease& lease) const noexcept;

    // 테이블 index번째 행의 진입 기술이다(정적 테이블은 행의 entry가 돌려준 것, manifest 로더는
    // Prepare가 얻은 것). index가 ModuleCount() 이상이면 Fatal이다.
    const ModuleEntry& EntryAt(usize index) const noexcept;

    // 생성 때 받은 모듈 테이블이다(의존 순서). 설정 등록(HostSettings, 3.10절)이 모든 모듈의
    // registerSettings를 이 순서로 부른다. manifest로 만든 로더(TryCreateFromManifest)의 행은 entry
    // 칸이 null이다 — 진입 기술은 EntryAt으로 읽는다.
    ModuleTable Table() const noexcept {
        return table_;
    }

    // name 모듈의 코드 수명 토큰을 하나 더 발급한다(3.6절 MD16). 모듈 코드·데이터를 가리키는 등록을
    // 잡는 쪽(설정 문맥 등)이 쓴다. 어느 스레드에서든 부를 수 있다. 테이블에 없으면 NotFound다.
    // 로더가 파괴되기 전에 놓아야 한다.
    Result<ModuleLease> AcquireLease(StringView name) noexcept;

    // lease가 남은 모듈의 이름을 names에 앞에서부터 담고(넘치면 버린다) 그런 모듈의 수를 돌려준다
    // (3.10절 남은 lease 진단). 종료 뒤 0이 아니면 모듈 코드를 가리키는 등록이 남았다는 뜻이다.
    // 이름은 정적 수명이다(모듈 테이블).
    usize ModulesWithLeases(Span<StringView> names) const noexcept;

    // 타입 등록기를 붙이고 이미 시작한 모듈의 타입을 시작 순서로 그 등록기에 몰아서
    // 등록한다(3.6·3.10·3.11절 MD15). 등록기는 MaxTypeRegistrars개까지 함께 붙는다(동시에 사는
    // Engine마다 자기 TypeRegistry). 붙은 뒤 시작하는 모듈은 Startup 직전에 붙은 모든 등록기에
    // 등록하고(하나라도 실패하면 이 모듈이 이미 등록한 등록기를 되돌리고 StartupFailed, 단계
    // "RegisterTypes"), Startup이 실패하면 되돌린다. 묶음 종료는 각 모듈의 Shutdown 뒤 모든
    // 등록기에서 그 모듈 타입을 되돌린다. 몰아서 등록하다 실패하면 이번에 등록한 것을 시작 역순으로
    // 되돌리고 붙이지 않은 채 report(StartupFailed, failed에 그 모듈, error에 등록기 오류)를
    // 돌려준다. 로더 스레드가 아니면 WrongThread report다. 같은 등록기가 이미 붙어 있거나, 자리가
    // 없거나, Load 진행 중이거나, 묶음 종료 콜백 안에서 부르면 Fatal이다. registrar는 뗄 때까지
    // 살아 있어야 한다.
    ModuleLoadReport AttachTypeRegistrar(ModuleTypeRegistrar& registrar) noexcept;

    // registrar에 남은 타입 등록을 시작 역순으로 되돌리고 그 등록기를 뗀다. 붙어 있지 않으면 할
    // 일이 없다. 로더 스레드가 아니거나, Load 진행 중이거나, 묶음 종료 콜백 안에서 부르면
    // Fatal이다.
    void DetachTypeRegistrar(ModuleTypeRegistrar& registrar) noexcept;

    // 부른 스레드를 로더 스레드로 바꾼다. 로더를 만든 스레드와 본문을 도는 스레드가 다른
    // 실행(Launch의 메인 스레드 호스트 — Docs/Design/ModuleLoader 3.17절)만 쓴다. 이전 로더
    // 스레드가 로더를 더 쓰지 않는다는 것과 두 스레드의 순서(스레드 시작·Join)는 호출자가 보장한다.
    // 이미 로더 스레드면 바뀌는 것이 없다. Load 진행 중이거나 묶음 종료 콜백 안이면 Fatal이다.
    //
    // 사용 예:
    //   // 새로 띄운 게임 스레드의 첫 동작. 메인 스레드는 Join까지 로더를 쓰지 않는다.
    //   loader.AdoptCurrentThread();
    //   ModuleLoadReport boot = loader.StartPhase(LoadingPhase::EarliestPossible);
    void AdoptCurrentThread() noexcept;

    // 지금 붙어 있는 타입 등록기 수다.
    usize TypeRegistrarCount() const noexcept;

    // 호스트 서비스 테이블이다(3.1절). 로더 스레드에서만 쓴다.
    HostServices& Services() noexcept {
        return services_;
    }

    // 모듈이 시작을 마칠 때(Started) 로더 스레드에서 알린다(UE OnModulesChanged). 묶음 종료 절차로
    // 내릴 때는 알리지 않는다. 구독·해제는 로더 스레드에서 Core Delegate 규칙대로 한다.
    MulticastDelegate<void(StringView, ModuleChange)> Changed;

private:
    friend struct detail::ModuleLoaderTestAccess;

    // 모듈 하나의 기록이다(UE FModuleInfo 대응). 생성 뒤 배열이 자라지 않으므로 주소가
    // 고정된다(lease 계수 주소를 콜백 문맥으로 쓴다). state·object·leases는 다른 스레드가
    // 원자적으로 읽는다.
    struct Record {
        const ModuleTableRow* row = nullptr;
        const ModuleEntry* entry = nullptr;
        // 의존 색인 범위(dependencies_ 안)다.
        usize dependencyStart = 0;
        usize dependencyCount = 0;
        // 수명 객체의 소유권이다. 로더 스레드만 바꾼다.
        UniquePtr<ModuleImplementation> owned;
        // owned의 주소를 다른 스레드에 발행한 값이다(state보다 먼저 쓴다).
        ModuleImplementation* object = nullptr;
        ModuleState state = ModuleState::NotLoaded;
        // Startup에 들어갈 때의 현재 묶음이다.
        ModuleGroup group = ModuleGroup::Process;
        // Startup이 성공한 순번이다. 0이면 시작해 있지 않다.
        uint64 startOrder = 0;
        // 진행 중인 묶음 종료가 이 모듈의 PreUnload를 불렀고 Shutdown이 남았다.
        bool pendingShutdown = false;
        // 이 모듈의 타입을 등록한 등록기 자리의 비트다(registrars_ 색인).
        uint32 registeredSlots = 0;
        // 살아 있는 lease 수다.
        usize leases = 0;
    };

    bool OnLoaderThread() const noexcept;
    // 시작했던 모듈, 발급한 lease, 돈 단계가 하나라도 있는지다(있으면 테이블을 바꿀 수 없다 — 기록
    // 주소가 바뀐다).
    bool WasUsed() const noexcept;
    usize IndexOf(StringView name) const noexcept;
    // resolved가 비어 있지 않으면 행의 entry 칸 대신 그 진입 기술을 쓴다(manifest 테이블 — 같은
    // 색인).
    Result<void> Initialize(ModuleTable table,
                            Span<const ModuleEntry* const> resolved = {}) noexcept;
    bool StartRecord(usize index, ModuleLoadReport& report) noexcept;
    void ShutdownRecords(ModuleGroup group) noexcept;
    bool RunPhase(LoadingPhase phase, ModuleLoadReport& report) noexcept;
    // [nextPhase_, phase] 단계에서 StartPhase가 시작할 모듈 수다(관찰자 phaseBegin).
    usize CountPhaseStarts(LoadingPhase phase) const noexcept;
    bool RejectStart(ModuleLoadReport& report, StringView requested, bool phase) const noexcept;
    void CheckShutdownCall(bool engineGroup) const noexcept;
    bool RegisterRecordTypes(usize index, usize slot, ModuleLoadReport& report) noexcept;
    bool RegisterRecordTypesAll(usize index, ModuleLoadReport& report) noexcept;
    void UnregisterRecordTypes(usize index, usize slot) noexcept;
    void UnregisterRecordTypesAll(usize index) noexcept;
    void UnregisterSlotTypes(usize slot) noexcept;
    usize SlotOf(const ModuleTypeRegistrar& registrar) const noexcept;
    void CheckRegistrarCall() const noexcept;

    Allocator* allocator_;
    // manifest로 만든 로더의 테이블·라이브러리 저장소다(TryCreateFromManifest). 정적 테이블 로더는
    // null이다. 소멸자가 모듈을 모두 내린 뒤에 놓는다.
    UniquePtr<detail::ModuleManifestData> manifest_;
    // 붙인 프로젝트 manifest의 행·라이브러리 저장소다(TryAttachManifest). 행 이름·의존이
    // manifest_를 가리키므로 manifest_보다 먼저 놓는다(소멸자가 순서를 지킨다).
    UniquePtr<detail::ModuleManifestData> attached_;
    // 붙이거나 뺀 뒤의 테이블(기존 행 + 붙인 행 − 뺀 행)과 그 진입 기술이다. table_·기록이 이것을
    // 가리킨다.
    Array<ModuleTableRow> combinedRows_;
    Array<const ModuleEntry*> combinedEntries_;
    HostServices services_;
    ModuleTable table_;
    // 붙은 타입 등록기다. 빈 자리는 null이다.
    ModuleTypeRegistrar* registrars_[MaxTypeRegistrars] = {};
    Array<Record> records_;
    // 모든 행의 의존 색인을 이어 둔 배열이다. 행마다 [dependencyStart, dependencyStart + count)다.
    Array<usize> dependencies_;
    // 로더 스레드의 id다. 다른 스레드가 조회(Find)에서 원자적으로 읽는다.
    uint64 loaderThread_;
    ModuleGroup currentGroup_ = ModuleGroup::Process;
    // 아직 다 돌지 않은 첫 단계다(LoadingPhase 값 순서). None이면 모든 단계를 돌았다.
    LoadingPhase nextPhase_ = LoadingPhase::EarliestPossible;
    // 엔진 묶음 사용자 수다(StartEngineGroup·ShutdownEngineGroup).
    usize engineUsers_ = 0;
    // 다음 시작 순번이다. 0은 시작하지 않은 모듈의 값이다.
    uint64 nextStartOrder_ = 1;
    // 진행 중인 Load 호출 수(Startup 안의 중첩 Load 포함)다. 0이 아니면 ShutdownGroup은 Fatal이다.
    usize loadDepth_ = 0;
    // 모듈 시작 관찰자다(SetStartObserver).
    ModuleStartObserver startObserver_;
    bool shutdownInProgress_ = false;
    bool processShutdown_ = false;
    // TryExcludeModules가 행을 뺐다.
    bool excluded_ = false;
};

} // namespace rocks
