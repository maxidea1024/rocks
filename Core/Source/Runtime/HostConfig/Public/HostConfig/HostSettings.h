#pragma once

#include <Config/ConfigContext.h>
#include <Config/ConfigReload.h>
#include <Config/DeviceProfiles.h>
#include <Config/DeviceTraits.h>
#include <Core/Text/String.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ModuleRegistration.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
// 엔진 폴더 찾기(FindEngineDirectory — 엔진 설정 층의 뿌리)다. Launch도 쓰므로 Projects에 있다.
#include <Projects/EngineDirectory.h>

// 호스트의 설정 부트다(Docs/Design/ConfigSystem.ko.md 5.3절). 한 프로세스(게임·에디터·Sandbox·
// RocksCommandlet)의 설정 문맥 하나를 만들고, 그 문맥이 쓰는 타입 등록·모듈 등록·객체 Registry를
// 소유한다. 엔진은 이 문맥을 빌려 쓴다(EngineConfig::settings).
//
// 부트 순서(호스트가 이 순서로 부른다):
//   1) Initialize          모듈 타입(TraceControl + options.registerModuleTypes)과 설정 등록
//                          (log.*, trace.*·TracePresets, options.registerSettings). 파일보다
//                          먼저다. 문맥을 프로세스 기본 문맥으로 정한다(묶음 없는 스레드의
//                          CVar `Set`이 간다 — CVarSystem 6.2절).
//   2) LoadFiles           엔진·프로젝트(·플랫폼·사용자) 층 파일(LoadConfigFiles)
//   3) AddFile             호스트가 받은 추가 파일(예: Sandbox --config, Project 층)
//   4) AddSessionAssignment 호스트 코드 대입(Session 층 — 선택, 명령줄 앞)
//      ApplyCommandLine    --set=<target>=<value>(Session 층), --device-profile=<이름> 기억
//   5) CompleteStartup     Sync → 기기 프로필 적용 → Sync → 시작 완료
//                          (부팅 값 — BootCVar인 log.mode·log.file.*·trace.pool.* 등 — 고정)
//   그다음 LogHost 설치 → trace 세션 → 엔진 루프(프레임마다 Sync).
// 실패는 이 객체가 진단과 함께 한 번 기록한다(LogHost 설치 전이면 비상 경로 stderr). 호출자는 다시
// 기록하지 않는다.
//
// 기기 특성(DeviceTraits)은 Initialize가 플랫폼 특성(플랫폼 이름·시스템 메모리)으로 채운다. 그래픽
// 장치를 만든 호스트는 DeviceTraits()에 GPU 특성(DeviceCaps)을 더하고 ApplyDeviceTraits를 부른다
// (기기 프로필·품질 묶음을 다시 적용 — 다음 Sync, 시작 뒤라 StartupOnly 값은 바뀌지 않는다).
//
// 프로젝트 폴더·사용자 층(게임·에디터 실행 파일 — Docs/Design/ConfigSystem.ko.md 5.4절): 프로젝트
// 폴더는 실행 파일 위쪽에서 프로젝트 기술자(`*.rocksproject`)를 가진 첫 폴더이고 프로젝트 이름은 그
// 기술자 파일 이름이다(Projects 모듈 FindProjectDirectory). 사용자 층은 Standard 모드에서
// `<UserData>/<프로젝트 이름>/Config`다(UserDataDirectory — Windows Roaming AppData, macOS Library/
// Application Support). Sandbox·RocksCommandlet처럼 프로젝트가 없는 도구는 봉인 모드다.
//
// 수명: LogHost·TraceController·엔진보다 오래 산다(LogHost::Stop이 변경 알림을 뺀다). 프로세스
// 기본 문맥은 하나다(processDefault가 참인 둘을 함께 살리면 두 번째 Initialize가 AlreadyExists다).
// 둘째 호스트 문맥(Strata Tryout 설정 문맥 — Docs/Design/RocksStrata 39장 STD218)은
// processDefault = false로 만들고 명시 묶음으로만 읽는다. 둘째 문맥의 Initialize·CompleteStartup·
// Sync는 게시하므로 묶음 없이 부르면 호출 스레드가 그 문맥에 묶인다 — boot는 첫 문맥 snapshot 묶음
// (cvar::SnapshotBinding) 안에서, 그 문맥으로 엔진을 돌리는 범위는 cvar::ContextLaneBinding 안에서
// 한다(ConfigSystem 5.4절 개정 19).
// 스레드: 만든 스레드(게임 스레드)에서만 쓴다.
namespace rocks {

struct HostSettingsOptions {
    // 설정 문맥 옵션의 디렉터리·모드다(ConfigContextOptions와 같은 뜻). view는 Initialize가
    // 복사한다.
    config::ConfigMode mode = config::ConfigMode::Sealed;
    StringView engineDir{};
    StringView projectDir{};
    StringView projectName{};
    StringView userDataDir{};
    StringView savedDir{};
    // 출시 규칙에서도 콘솔 입력을 받는다(ConfigContextOptions::allowConsoleInRelease 그대로). 게임
    // 안 콘솔을 출시 빌드에도 넣는 타깃이 자기 코드에서 켠다(Docs/Design/GameConsole.ko.md 3장).
    bool allowConsoleInRelease = false;
    // 플랫폼 이름(플랫폼 층 폴더·기기 프로필의 플랫폼)이다. 비면 HostPlatformName()이다.
    StringView platform{};
    // 호스트·게임 모듈의 리플렉션 타입 등록(선택)이다. TraceControl 다음에 부른다.
    Result<void> (*registerModuleTypes)(ModuleRegistration&) noexcept = nullptr;
    // 프로세스 모듈 로더다(필수, Docs/Design/ModuleLoader 3.10절 MD22·3.14절 — 없으면
    // Initialize가 InvalidArgument). Initialize는 설정 파일을 읽기 전에 로더 표의 순서(의존 순서)로
    // 모든 모듈의 registerSettings(모듈 수명 객체의 static RegisterSettings — log.*·trace.*·기기
    // 프로필 등)를 부르고 각 모듈의 lease를 설정 문맥에 맡긴다(ConfigContext::RetainModule — 로더는
    // HostSettings보다 오래 살아야 한다). 그래서 늦게 시작하는 모듈의 CVar도
    // CompleteStartup·ReportUnresolved 전에 등록된다. 호스트는
    // launch::ApplicationContext::Modules(), 시험은 test::ProcessModules()를 넘긴다.
    ModuleLoader* modules = nullptr;
    // 호스트 고유의 설정 등록(선택)이다. 모듈 설정 등록 다음, 파일보다 먼저 부른다.
    Result<void> (*registerSettings)(config::ConfigContext&) noexcept = nullptr;
    // 품질 조합 검증 규칙(선택 — ConfigContext::SetQualityValidation, 기기 특성은 HostSettings의
    // DeviceTraits)이다. 빌린다: HostSettings보다 오래 살아야 한다.
    Span<const config::QualityGroupRule> qualityRules{};
    Span<const config::QualityBudgetRule> qualityBudgets{};
    // 참이면 문맥을 프로세스 기본 문맥으로 정한다(묶음 없는 스레드의 Set이 이 문맥에 간다).
    // 거짓이면 그 단계를 건너뛴다 — 한 프로세스의 둘째 호스트
    // 문맥이다(Docs/Design/ConfigSystem.ko.md 5.4절 개정 18). 그 문맥은 명시 묶음으로만 읽고, 묶음
    // 없는 쓰기는 계속 기본 문맥으로 간다.
    bool processDefault = true;
    // 이 객체가 여는 이름 pool의 한도다(바깥 pool이 없을 때 — Docs/Design/RocksStrata 40.12절
    // SN1a: 에디터 셸은 설정·에셋·편집 World·Tryout이 이 pool 하나를 나누므로 넉넉히 준다). 바깥
    // pool이 있으면 기본값이어야 한다(아니면 Initialize가 InvalidArgument — 한도는 pool 소유자가
    // 정했다).
    NamePoolConfig names;
};

// 이 실행 파일의 플랫폼 이름이다("Windows"·"Mac"·"IOS"·"Android" — 플랫폼 층 폴더 이름).
ROCKS_HOSTCONFIG_API StringView HostPlatformName() noexcept;

// 플랫폼 기기 특성(DeviceTraitNames::Platform = platform, SystemMemoryMiB =
// platform::QueryPhysicalMemory)을 traits에 쓴다. 오류: 메모리 조회 실패 Unsupported(플랫폼 이름은
// 이미 썼다), 할당 실패.
Result<void> CollectPlatformDeviceTraits(StringView platform,
                                         config::DeviceTraits& traits) noexcept;

// 사용자 층 뿌리 폴더(platform::StandardDirectory::UserData — 구분자 '/')를 out에 쓴다. 오류:
// 조회 실패(FileErrorCode), 할당 실패.
ROCKS_HOSTCONFIG_API Result<void> UserDataDirectory(String& out) noexcept;

class ROCKS_HOSTCONFIG_API HostSettings {
public:
    // sharedNames(선택)는 설정 Registry·문맥이 쓸 바깥 이름 pool이다(Docs/Design/RocksStrata
    // 40.12절 SN1a — 에디터 셸의 Tryout 설정이 셸 pool을 나눠 Name 값을 그대로 옮긴다). 빌림이고 이
    // 객체보다 오래 살며 이미 Initialize된 pool이어야 한다(닫지 않는다). 없으면 자기 pool을 연다.
    explicit HostSettings(Allocator& allocator, NamePool* sharedNames = nullptr) noexcept;
    ~HostSettings() noexcept;

    HostSettings(const HostSettings&) = delete;
    HostSettings& operator=(const HostSettings&) = delete;

    // 1) 문맥을 만들고 타입·설정을 등록하고 프로세스 기본 문맥으로 정한다(processDefault가 거짓이면
    // 정하지 않는다). 오류: 등록·초기화의 오류, processDefault가 참인데 다른 문맥이 이미 프로세스
    // 기본이면 AlreadyExists(기록한다).
    Result<void> Initialize(const HostSettingsOptions& options) noexcept;

    // 2) 층 파일을 읽는다. 오류: LoadConfigFiles의 오류(진단을 기록한다).
    Result<void> LoadFiles() noexcept;

    // 3) Engine branch 파일 하나를 layer로 넣는다. 오류: 파일 읽기는 그 파일 상태의 오류,
    // AddLayerText의 오류(진단을 기록한다).
    Result<void> AddFile(config::ConfigLayer layer, StringView branch, const char* path) noexcept;

    // 4a) 호스트가 코드로 주는 Session 층 대입 하나다(Docs/Design/ConfigSystem.ko.md 5.4절 개정 20
    // — 명령줄 앞, 봉인 전이어야 부팅 값에 들어간다). source는 쓰는 쪽 이름(진단·덤프 출처)이고
    // target·value는 --set과 같은 표기다. 오류: AddAssignment의 오류(target·원인을 기록한다).
    //
    // 사용 예(Strata Tryout 설정 문맥):
    //   REQUIRE(settings.LoadFiles());
    //   REQUIRE(settings.AddSessionAssignment("strata.shell", "script.program_file", path));
    //   REQUIRE(settings.ApplyCommandLine(arguments));
    Result<void> AddSessionAssignment(StringView source, StringView target,
                                      StringView value) noexcept;

    // 4b) 명령줄 --set을 넣고 --device-profile=<이름>을 기억한다(5단계가 쓴다). 오류:
    // AddCommandLineAssignments의 오류(진단을 기록한다).
    Result<void> ApplyCommandLine(Span<const StringView> arguments) noexcept;

    // 5) 큐를 적용하고, 기기 프로필(ApplyDeviceProfile — 명령줄·프로젝트·규칙·플랫폼 기본)을 적용해
    // 다시 Sync한 뒤 시작을 끝낸다. 프로필 정의 오류는 기록하고 시작은 계속한다. 품질
    // 묶음(CVarGroup) 펼침과 조합 검증(options.qualityRules — 기기 특성으로 펼칠 등급을 낮춘다)은
    // 이 Sync들이 한다. 오류: Sync·CompleteStartup·적용의 호출 오류(기록한다).
    Result<void> CompleteStartup() noexcept;

    // 기기 특성이다(Initialize가 플랫폼 특성을 채운다). 호스트는 GPU 특성을 더한 뒤
    // ApplyDeviceTraits를 부른다. 전제: Initialize 성공 — 아니면 Fatal.
    config::DeviceTraits& DeviceTraits() noexcept;

    // 지금 기기 특성으로 기기 프로필을 다시 적용하고 품질 조합 검증도 다시 하게 한다(다음 Sync에
    // 바뀐다). 오류: 적용의 호출 오류(기록한다).
    Result<void> ApplyDeviceTraits() noexcept;

    // 마지막 기기 프로필 선택이다.
    const config::DeviceProfileSelection& DeviceProfile() const noexcept {
        return profile_;
    }

    // 설정 파일 hot reload를 켠다(개발 빌드 — ConfigFileReloader, 엔진·프로젝트·사용자 Config 폴더
    // 감시). 이후 Sync(엔진 프레임 sync 지점)마다 바뀐 파일을 적용한다. 출시 규칙이면 아무것도 하지
    // 않고 Unsupported다(기록하지 않는다). 오류: 그 밖의 ConfigFileReloader::Start 오류(기록한다).
    Result<void> StartHotReload() noexcept;

    // 설정 문맥이다. 전제: Initialize 성공 — 아니면 Fatal.
    config::ConfigContext& Context() noexcept;

    ModuleRegistration& Modules() noexcept {
        return modules_;
    }

private:
    static RegistryOptions MakeOptions(NamePool& names) noexcept;
    // 모든 모듈의 registerSettings를 모듈 표 순서로 부른다(HostSettingsOptions::modules).
    Result<void> RegisterModuleSettings(ModuleLoader& modules) noexcept;
    // 설정 struct를 등록할 수 있는 모듈(registerSettings와 registerTypes가 둘 다 있는 모듈)과 그
    // 의존 closure의 자기 타입을 이 레지스트리에 등록한다(Docs/Design/ModuleLoader 3.10절 보강 —
    // Engine 모듈의 설정 struct). 이미 등록한 타입은 멱등으로 지나간다.
    Result<void> RegisterSettingsModuleTypes(ModuleLoader& modules) noexcept;
    // 거부를 진단과 함께 기록한다(진단은 비운다).
    void ReportRejected(StringView what, ErrorCode error) noexcept;
    // 남은 Warning 진단(오래된 사용자 파일의 버린 키 등)을 Warning 로그로 남기고 진단을 비운다.
    void ReportWarnings() noexcept;
    // Sync하고 남은 Error·Warning 진단을 기록한다(what은 단계 이름).
    Result<void> SyncAndReport(StringView what) noexcept;

    Allocator& allocator_;
    TypeRegistry types_;
    ModuleRegistration modules_;
    // RegisterSettingsModuleTypes가 모듈마다 등록한 기록과 그 모듈 이름(등록 순서 — 역순으로
    // 놓는다)이다.
    ModuleTypeRegistrations settingsModuleTypes_;
    Array<StringView> settingsTypeModules_;
    NamePool names_;
    // 바깥 pool이다(있으면 names_는 열지 않는다).
    NamePool* sharedNames_ = nullptr;
    ObjectRegistry objects_;
    UniquePtr<config::ConfigContext> context_;
    // 문맥보다 먼저 파괴한다(sync hook을 뺀다).
    UniquePtr<config::ConfigFileReloader> reloader_;
    config::DeviceTraits traits_;
    config::DeviceProfileSelection profile_;
    String profileArgument_;
    Span<const config::QualityGroupRule> qualityRules_{};
    Span<const config::QualityBudgetRule> qualityBudgets_{};
    bool namesReady_ = false;
};

} // namespace rocks
