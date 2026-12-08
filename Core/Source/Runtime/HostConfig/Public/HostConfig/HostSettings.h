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
//   4) ApplyCommandLine    --set=<target>=<value>(Session 층), --device-profile=<이름> 기억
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
// 기술자 파일 이름이다(FindProjectDirectory). 사용자 층은 Standard 모드에서
// `<UserData>/<프로젝트 이름>/Config`다(UserDataDirectory — Windows Roaming AppData, macOS Library/
// Application Support). Sandbox·RocksCommandlet처럼 프로젝트가 없는 도구는 봉인 모드다.
//
// 수명: LogHost·TraceController·엔진보다 오래 산다(LogHost::Stop이 변경 알림을 뺀다). 프로세스에
// 하나다(문맥이 프로세스 기본 문맥이므로 둘을 함께 살리면 두 번째 Initialize가 AlreadyExists다).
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
};

// 이 실행 파일의 플랫폼 이름이다("Windows"·"Mac"·"IOS"·"Android" — 플랫폼 층 폴더 이름).
ROCKS_HOSTCONFIG_API StringView HostPlatformName() noexcept;

// 플랫폼 기기 특성(DeviceTraitNames::Platform = platform, SystemMemoryMiB =
// platform::QueryPhysicalMemory)을 traits에 쓴다. 오류: 메모리 조회 실패 Unsupported(플랫폼 이름은
// 이미 썼다), 할당 실패.
Result<void> CollectPlatformDeviceTraits(StringView platform,
                                         config::DeviceTraits& traits) noexcept;

// start 폴더부터 위로 올라가며 프로젝트 기술자(`<이름>.rocksproject` 파일)를 가진 첫 폴더를 찾는다.
// directory에 그 폴더(구분자 '/'), name에 기술자 이름(확장자 제외)을 쓴다. 기술자가 여럿이면 이름
// byte 순서로 첫 것이다. 오류: 없으면 NotFound, 파일 시스템 오류(FileErrorCode), 할당 실패.
ROCKS_HOSTCONFIG_API Result<void> FindProjectFrom(StringView start, String& directory,
                                                  String& name) noexcept;

// 호스트의 프로젝트 인자를 푼다(위로 올라가지 않는다 — 사람이 준 경로 그대로). argument가
// `<이름>.rocksproject` 파일이면 그 폴더와 이름, 폴더면 그 폴더와 그 안 기술자 이름(여럿이면 이름
// byte 순서로 첫 것)이다. directory는 구분자 '/'이고 끝 '/'가 없다(루트·드라이브 루트는 그대로).
//
// 사용 예(Rocks Strata 위치 인자 — Docs/Design/RocksStrata 22.4절 1):
//   String directory(allocator), name(allocator);
//   if (auto resolved = ResolveProjectArgument("D:/Games/Scene", directory, name); !resolved) { ...
//   }
//
// 오류: 빈 인자 InvalidArgument, 기술자 파일·폴더가 없거나 폴더에 기술자가 없으면 NotFound, 파일
// 시스템 오류(FileErrorCode), 할당 실패.
ROCKS_HOSTCONFIG_API Result<void> ResolveProjectArgument(StringView argument, String& directory,
                                                         String& name) noexcept;

// 실행 파일 폴더부터 FindProjectFrom을 한다(게임·에디터 실행 파일). 오류: 실행 파일 경로를 얻지
// 못하면 그 오류, 그 밖은 FindProjectFrom과 같다.
Result<void> FindProjectDirectory(String& directory, String& name) noexcept;

// 사용자 층 뿌리 폴더(platform::StandardDirectory::UserData — 구분자 '/')를 out에 쓴다. 오류:
// 조회 실패(FileErrorCode), 할당 실패.
ROCKS_HOSTCONFIG_API Result<void> UserDataDirectory(String& out) noexcept;

// 실행 파일 위쪽 폴더에서 `Engine/Config` 폴더를 가진 첫 폴더를 찾아 그 `Engine` 경로를 out에 NUL로
// 끝내 쓴다(빌드 출력이 저장소·설치 폴더 안에 있다). SetEngineDirectoryOverride가 있으면 그
// 경로다(Docs/Design/AssetSystem 4.7절 1 — `--engine-dir`). 반환: 경로 byte 수. 오류: 찾지 못하면
// NotFound, 실행 파일 경로를 얻지 못하면 그 파일 상태의 오류, out이 작으면 CapacityExceeded.
ROCKS_HOSTCONFIG_API Result<usize> FindEngineDirectory(Span<char> out) noexcept;

// SetEngineDirectoryOverride가 받는 경로의 byte 상한이다.
inline constexpr usize MaxEngineDirectoryOverrideBytes = 4095;

// FindEngineDirectory의 프로세스 전역 재정의를 둔다(빈 directory는 지운다 — 다시 실행 파일 기준).
// 명령줄 `--engine-dir=<경로>`를 호스트가 시작 때 한 번 건다(Docs/Design/AssetSystem 4.7절 1 —
// 콘텐츠·셰이더·형식 정의·설정이 모두 같은 엔진을 보게). 경로는 그대로 복사하고 검사하지 않는다.
// 스레드: FindEngineDirectory를 부르는 다른 스레드가 없을 때(시작) 부른다. 오류: 경로가
// MaxEngineDirectoryOverrideBytes를 넘으면 CapacityExceeded(재정의는 그대로).
//
// 사용 예:
//   if (auto set = SetEngineDirectoryOverride("D:/Rocks/Engine"); !set) { return set; }
ROCKS_HOSTCONFIG_API Result<void> SetEngineDirectoryOverride(StringView directory) noexcept;

class ROCKS_HOSTCONFIG_API HostSettings {
public:
    explicit HostSettings(Allocator& allocator) noexcept;
    ~HostSettings() noexcept;

    HostSettings(const HostSettings&) = delete;
    HostSettings& operator=(const HostSettings&) = delete;

    // 1) 문맥을 만들고 타입·설정을 등록하고 프로세스 기본 문맥으로 정한다. 오류: 등록·초기화의
    // 오류, 다른 문맥이 이미 프로세스 기본이면 AlreadyExists(기록한다).
    Result<void> Initialize(const HostSettingsOptions& options) noexcept;

    // 2) 층 파일을 읽는다. 오류: LoadConfigFiles의 오류(진단을 기록한다).
    Result<void> LoadFiles() noexcept;

    // 3) Engine branch 파일 하나를 layer로 넣는다. 오류: 파일 읽기는 그 파일 상태의 오류,
    // AddLayerText의 오류(진단을 기록한다).
    Result<void> AddFile(config::ConfigLayer layer, StringView branch, const char* path) noexcept;

    // 4) 명령줄 --set을 넣고 --device-profile=<이름>을 기억한다(5단계가 쓴다). 오류:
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
