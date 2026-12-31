#pragma once

#include <AssetCooker/CookScriptProgramFile.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetImportArguments.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetDatabase/DisabledPluginImporters.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ProjectPluginModules.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <ReflectionText/TextDiagnostics.h>
#include <Task/WorkerScheduler.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks {

class ModuleLoader;

} // namespace rocks

// 에셋 명령(asset-*)의 공용 도구다(Docs/Design/AssetSystem 13절): 출력 쓰기, 실패 줄,
// 프로젝트 찾기·열기, 색인 읽기 옵션.
namespace rocks::commandlet_host {

// 출력 한 줄의 인라인 byte 수다(넘으면 allocator로 자란다).
constexpr usize LineBytes = 512;

inline Result<int32> Write(CommandletOutput& output, CommandletStream stream, StringView text,
                           int32 code) noexcept {
    auto written = output.write(output.context, stream, text);
    return written ? Result<int32>::Success(code) : Result<int32>::Failure(written.Error());
}

// "<command>: <서식>\n"을 표준 오류에 쓰고 code로 돌려준다.
template <class... TArgs>
Result<int32> Fail(CommandletOutput& output, Allocator& allocator, StringView command, int32 code,
                   StringView format, const TArgs&... args) noexcept {
    StringBuilder<LineBytes> text(allocator);
    if (auto formatted = text.TryAppendFormat("{}: ", command); !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto formatted = text.TryAppendFormat(format, args...); !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto formatted = text.TryAppend("\n"); !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Write(output, CommandletStream::Error, text.View(), code);
}

// 세션이 여는 범위다(Docs/Design/AssetSystem 4.7절 1·10.4절 "EC2 구현 세부" 4).
enum class AssetSessionScope : uint8 {
    // 프로젝트와 엔진(`/Game`·`/Engine`)과 켜진 플러그인이다.
    Project,
    // 엔진만(`/Engine` — 프로젝트를 찾지 않는다, `asset-cook --engine`)이다. Root·Config·
    // Intermediate·Saved가 엔진 디렉터리의 것이다.
    EngineOnly
};

// 옵션의 프로젝트(없으면 현재 디렉터리에서 위로 찾은 것)와 엔진 디렉터리(engineDirectory —
// AssetCommandContext의 시험 재정의, 비면 FindEngineDirectory: `--engine-dir` 전역 재정의를
// 따른다)로 layout을 연다(Docs/Design/AssetSystem 4.7절 1·4.8절 1 — 마운트 `/Game`·`/Engine`과
// 프로젝트가 켠 플러그인의 `/<플러그인>`). 플러그인 기술자나 해석이 틀리면 오류다(플러그인 없이
// 열지 않는다). 엔진 디렉터리를 찾지 못하면 오류다(조용히 `/Engine` 없이 열지 않는다). 실패하면
// 오류를 출력하고 그 종료 코드를 failure에 둔다. scope가 EngineOnly면 project를 보지 않고 엔진 전용
// 배치를 연다.
ROCKS_ASSETCOMMANDLETS_API bool
OpenProject(CommandletOutput& output, Allocator& allocator, StringView command, StringView project,
            StringView engineDirectory, ProjectLayout& layout, Result<int32>& failure,
            AssetSessionScope scope = AssetSessionScope::Project) noexcept;

// `--mount=<이름>` 값의 마운트를 layout에서 찾아 mount에 둔다(4.8절 6 — 이름은 앞 '/' 없이 `Game`·
// `Engine`·플러그인 이름, 대소문자 무시). 없으면 있는 이름을 나열한 줄을 쓰고 failure에 종료 코드
// 2를 두고 거짓이다(할당·출력 쓰기 실패는 그 오류).
ROCKS_ASSETCOMMANDLETS_API bool FindMountOption(CommandletOutput& output, Allocator& allocator,
                                                StringView command, const ProjectLayout& layout,
                                                StringView name, AssetMount& mount,
                                                Result<int32>& failure) noexcept;

// 에디터 패키지 색인·열기의 읽기 옵션이다(에디터 종류, 이 엔진의 버전 — 더 새 엔진의 패키지는
// NewerVersion).
ROCKS_ASSETCOMMANDLETS_API PackageReadOptions IndexReadOptions() noexcept;

// 세션의 임포터 등록이다(7.1절 18 A2f1b — 타입 등록 뒤·서비스 만들기 전에 부른다): table(세션
// TypeRegistry에 묶인 표)에 임포터를 등록하고 토큰을 tokens에 둔다(세션이 서비스 뒤에 해제한다).
// 실패하면 그 오류로 명령이 실패한다. 제품은 실제 임포터를(A5 텍스처), 시험은 시험 임포터를 준다.
// 플러그인의 임포터는 여기서 등록하지 않는다. OpenSession이 등록부(AssetImporterSetRegistry)에서
// 프로젝트가 켠 플러그인의 묶음을 등록한다(Docs/Design/BuildTargets 3.15절 BD68).
struct AssetImporterSetup {
    Result<void> (*registerImporters)(void* state, AssetImporterTable& table,
                                      Array<AssetImporterRegistration>& tokens) noexcept = nullptr;
    void* state = nullptr;
};

// 세션의 에셋 타입 hook 등록이다(Docs/Design/AssetSystem 12.12절 — 설정 정규화 hook 등, 임포터
// 등록과 같은 때): table(세션 hook 표)에 hook을 등록하고 토큰을 tokens에 둔다(세션이 표보다 먼저
// 해제한다). 실패하면 그 오류로 명령이 실패한다. 제품은 제품 hook 묶음 RegisterProductTypeHooks를
// 건다(ProductAssetHooks 모듈 — 에디터 셸과 같은 묶음, Docs/Design/RocksStrata 22장 STD42).
struct AssetTypeHookSetup {
    Result<void> (*registerHooks)(void* state, AssetTypeHookTable& table,
                                  Array<AssetTypeHookRegistration>& tokens) noexcept = nullptr;
    void* state = nullptr;
};

struct EditSession;

// 색인 검색의 파일 읽기를 나눌 worker 수다(Docs/Design/AssetSystem 7.1절 16 A2d2 — 패키지
// 5만 개 측정에서 3개가 가장 빨랐고 더 늘리면 느려졌다).
inline constexpr uint32 CommandletScanWorkers = 3;

// 쿠킹 처리기 안 병렬(텍스처 블록 압축 — AssetSystem 12.17.9 4) worker 수 상한이다(WorkerScheduler
// 상한). worker 수는 min(논리 프로세서 − 1, 이 값)이다(셰이더 컴파일 관리자와 같은 규칙).
inline constexpr uint32 CommandletCookWorkersMax = 64;

// asset-cook의 쿠킹 처리기 등록이다(Docs/Design/AssetSystem 12.14절 — 표를 만든 뒤 부른다):
// table(기본 처리기를 fallback으로 둔 세션 표)에 처리기를 등록한다. 처리기는 state가 소유하고 명령
// 동안 산다. 실패하면 그 오류로 명령이 실패한다. 없으면 기본 처리기만 쓴다. releaseTypes는 등록에
// 성공한 명령이 끝날 때, 세션의 TypeRegistry가 없어지기 전에 부른다: state가 명령보다 오래 살면
// 처리기가 기억한 TypeLease를 여기서 놓는다(놓을 것이 없으면 null이어도 된다). 제품은 텍스처·정적
// 메시·스킨 메시·physics asset·애니메이션 클립·사운드 클립·SoundGraph·WaveTable bank·커브 표·
// 레벨·prefab·레벨 조명·게임 기능 데이터·능력 효과·머티리얼·머티리얼 인스턴스 처리기 묶음을 건다
// (ProductCookProcessors 모듈 — 명령 실행 파일은 전역 머티리얼 원천 연결을 더한 감싸개, RocksStrata
// 39장).
// prepare(선택)는 등록 바로 앞에 불린다. 쿠킹하는 프로젝트를 알아야 하는 처리기에 열린 세션을 준다
// (Docs/Design/Abilities 3.6절 — 태그 원본의 자리). 세션은 명령과 함께 사라지므로 등록이 끝난
// 뒤에는 쓰지 않는다. 실패하면 등록하지 않고 그 오류로 명령이 실패한다.
struct AssetCookProcessorSetup {
    Result<void> (*registerProcessors)(void* state, CookProcessorTable& table) noexcept = nullptr;
    void* state = nullptr;
    Result<void> (*prepare)(void* state, const EditSession& session) noexcept = nullptr;
    void (*releaseTypes)(void* state) noexcept = nullptr;
};

// asset-cook의 Sparks 쿠킹 준비다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D10,
// Docs/Design/SparksRelease.ko.md 4절): `--sparks-program=<목록>`이 하나라도 있으면 처리기 등록
// 뒤·CookProject 전에 begin(state, 세션, 목록 절대 경로들 — 받은 순서, 프로세스 설정 문맥 — null
// 가능, programs, reason)을 부르고, begin이 성공했으면 명령 끝에 end(state)를 부른다. begin은 세션
// hook 표에 레벨 binder를, 레벨 처리기에 클래스 키 공급을 걸고(제품 호스트 — CommandletHost),
// cooked에 쿠킹 결과에 실을 묶음과 그것이 가리키는 에셋을 준다(end까지 살아 있다). begin 실패는
// 명령 실패이고 begin이 자기 준비를 되돌린 뒤 reason에 영어 한 줄을 적는다(없으면 빈 글자). begin이
// 없으면 옵션은 사용법 오류다.
struct AssetCookScriptOutput {
    // 구분마다 하나인 프로그램 묶음이다(CookProjectRequest::scriptPrograms).
    Span<const CookScriptProgramFile> programs{};
    // 묶음의 에셋 리터럴이다(CookProjectRequest::scriptProgramAssets).
    Span<const AssetId> assets{};
};

struct AssetCookScriptSetup {
    Result<void> (*begin)(void* state, EditSession& session, Span<const StringView> programFiles,
                          config::ConfigContext* settings, AssetCookScriptOutput& cooked,
                          StringBuilderBase& reason) noexcept = nullptr;
    void (*end)(void* state) noexcept = nullptr;
    void* state = nullptr;
};

// 에셋 명령의 문맥이다(commandlet_host::Run이 건다): 작업 메모리와 Launch의 프로세스 모듈 로더,
// 에셋 타입 모듈 이름(비면 AssetTypeModules 전부 — 시험은 fixture 모듈), 임포터 등록, 타입 hook
// 등록, 임포트 예약 인자 번역기(12.12절 — 없으면 예약 인자는 사용법 오류), 쿠킹 처리기 등록.
struct AssetCommandContext {
    Allocator* allocator = nullptr;
    ModuleLoader* modules = nullptr;
    StringView typeModule{};
    AssetImporterSetup importers{};
    AssetTypeHookSetup typeHooks{};
    AssetImportTranslator importTranslator{};
    AssetCookProcessorSetup cookProcessors{};
    // asset-cook `--sparks-program`의 준비다(없으면 그 옵션은 사용법 오류).
    AssetCookScriptSetup cookScripts{};
    // 프로세스 설정 문맥이다(호스트 HostSettings — 부팅에 실패했거나 시험이면 null). asset-cook은
    // 처리기 등록 전에 쿠킹 프로젝트의 `Config/Engine.json5`을 이 문맥의 Project 층으로 넣는다
    // (Docs/Design/PhysicsModule 7.1.30절 PH6e3c — 처리기가 실행 중 장면과 같은 프로젝트 설정으로
    // 굽게). null이면 넣지 않는다.
    config::ConfigContext* settings = nullptr;
    // 엔진 디렉터리 재정의다(비면 FindEngineDirectory — 제품 호스트 CommandletHost는 두지 않는다).
    // 명령 시험이 임시 엔진 디렉터리를 넣어 실제 저장소 `Engine/Saved`를 건드리지 않게
    // 한다(10.3.1절 A4f4 4번).
    StringView engineDirectory{};
    // 명령이 띄우는 worker 풀(색인 검색, 쿠킹 처리기)마다의 worker 수 상한이다. 0이면 띄우지 않고
    // 직렬로 한다(결과가 같다). 같은 명령을 수천 번 부르는 시험은 0으로 둔다: 풀을 만들고 닫는
    // 시간이 명령 자체보다 길고, 할당을 세는 Allocator를 여러 스레드가 부르지 않게 된다.
    uint32 workerLimit = CommandletCookWorkersMax;
};

// 대입 진단 줄의 진단 이름이다(AS 13절 `<command>: <진단>: <경로>: <설명>`). 숨김 열거자 입력
// (HiddenEnumerator — 저장 값으로만 유효한 값)은 에셋 설정 진단 InvalidSetting으로 낸다
// (Docs/Design/AssetSystem 12.8절, ReflectionExtensions "A5가 InvalidSetting으로 바꾼다"). 그 밖은
// ReflectionText 이름 그대로다.
ROCKS_ASSETCOMMANDLETS_API StringView
AssetTextDiagnosticName(reflection_text::TextDiagnosticCode code) noexcept;

// 공통 옵션 --wait=<초>의 상한이다(하루 — 밖이면 사용법 오류).
inline constexpr uint32 MaxWaitSeconds = 86400;
inline constexpr uint32 MillisecondsPerSecond = 1000;

// --wait 값(10진 숫자만, 0–MaxWaitSeconds)을 밀리초로 푼다. 비어 있으면 0이다. 형식·범위 위반은
// false다.
ROCKS_ASSETCOMMANDLETS_API bool ParseWaitMilliseconds(StringView text, uint32& out) noexcept;

// 명령행 경로를 절대 경로로 바꾼다(상대 경로는 현재 작업 디렉터리 기준 — asset-import 원본·
// asset-import-unreal 묶음, ProjectLayout과 같은 규칙). 절대 경로는 그대로 복사한다.
// workingFailed(null 가능)는 작업 디렉터리를 읽지 못해 실패했는지다(호출자가 메시지를 고른다).
// 오류: 작업 디렉터리 읽기 실패(그 파일 오류), 경로 합치기 오류(Path::MakeAbsolute), 할당 실패.
ROCKS_ASSETCOMMANDLETS_API Result<String>
AbsoluteCommandPath(Allocator& allocator, StringView path, bool* workingFailed = nullptr) noexcept;

// `--wait` 마감 시각 하나에서 남은 밀리초다(두 잠금이 대기를 나눠 쓴다 — Docs/Design/AssetSystem
// 10.3.1절 A4f4 1번): startNanoseconds부터 nowNanoseconds까지 지난 시간을 waitMilliseconds에서
// 빼고, 다 썼으면 0이다(now가 start보다 앞이면 지난 시간 0). 값은 단조
// 시계(platform::MonotonicNanoseconds)다.
ROCKS_ASSETCOMMANDLETS_API uint32 RemainingWaitMilliseconds(uint32 waitMilliseconds,
                                                            uint64 startNanoseconds,
                                                            uint64 nowNanoseconds) noexcept;

// 에셋 Registry의 문맥 id다(명령 하나의 에디터 집합).
inline constexpr ContextId CommandletAssetContext{0x524f434b41535345ull, 1};

// 명령 하나의 실행 상태다: 프로젝트·타입·서비스.
// 명령 하나 동안의 검색 scheduler다. worker 수는 CommandletScanWorkers이고 workerLimit
// (AssetCommandContext::workerLimit)를 넘지 않는다. 0이거나 시작하지 못하거나(스레드 생성 실패)
// 논리 프로세서가 하나면 Get이 null이고 검색은 직렬이다(결과가 같다). allocator는 여러 스레드의
// 동시 호출을 받는다 (프로세스 기본 allocator).
class ROCKS_ASSETCOMMANDLETS_API ScanScheduler {
public:
    explicit ScanScheduler(Allocator& allocator,
                           uint32 workerLimit = CommandletCookWorkersMax) noexcept;
    ~ScanScheduler() noexcept;
    ScanScheduler(const ScanScheduler&) = delete;
    ScanScheduler& operator=(const ScanScheduler&) = delete;

    WorkerScheduler* Get() noexcept {
        return started_ ? &scheduler_ : nullptr;
    }

private:
    WorkerScheduler scheduler_;
    bool started_ = false;
};

// 명령 하나 동안의 쿠킹 처리기 scheduler다(검색용 ScanScheduler와 따로 — 그 worker 수는 IO 검색에
// 맞춘 3이다). worker 수는 workerLimit(AssetCommandContext::workerLimit)를 넘지 않는다. 0이거나
// 시작하지 못하거나 논리 프로세서가 하나면 Get이 null이고 압축은 직렬이다(결과가 같다). allocator는
// 여러 스레드의 동시 호출을 받는다(프로세스 기본 allocator).
class ROCKS_ASSETCOMMANDLETS_API CookWorkScheduler {
public:
    explicit CookWorkScheduler(Allocator& allocator,
                               uint32 workerLimit = CommandletCookWorkersMax) noexcept;
    ~CookWorkScheduler() noexcept;
    CookWorkScheduler(const CookWorkScheduler&) = delete;
    CookWorkScheduler& operator=(const CookWorkScheduler&) = delete;

    WorkerScheduler* Get() noexcept {
        return started_ ? &scheduler_ : nullptr;
    }

private:
    WorkerScheduler scheduler_;
    bool started_ = false;
};

struct EditSession {
    explicit EditSession(const AssetCommandContext& command) noexcept
        : context(&command), layout(*command.allocator),
          scan(*command.allocator, command.workerLimit), plugins(*command.allocator),
          types(*command.allocator, *command.modules, command.typeModule),
          hooks(*command.allocator, types.Types()), hookTokens(*command.allocator),
          importers(*command.allocator, types.Types()), importerTokens(*command.allocator),
          disabledImporters(*command.allocator), warnings(*command.allocator),
          diagnostics(*command.allocator) {
    }

    const AssetCommandContext* context;
    ProjectLayout layout;
    // 서비스(색인)보다 먼저 만들고 나중에 없앤다(서비스가 빌린다).
    ScanScheduler scan;
    // 프로젝트가 켠 플러그인 모듈이다(OpenSession이 채운다 — types가 이름을 빌리므로 types보다 먼저
    // 선언한다, Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항 b).
    ProjectPluginModules plugins;
    AssetTypeSession types;
    AssetTypeHookTable hooks;
    // hook 등록 토큰이다(표보다 먼저 사라진다 — 선언 순서).
    Array<AssetTypeHookRegistration> hookTokens;
    // 임포터 표와 등록 토큰이다(토큰이 표보다, 서비스가 둘보다 먼저 사라진다).
    AssetImporterTable importers;
    Array<AssetImporterRegistration> importerTokens;
    // 프로젝트가 끈 플러그인의 임포터다(Docs/Design/BuildTargets 3.15절 BD68). 가져오기에는 쓰지
    // 않고 어느 플러그인을 켜야 하는지 알리는 데만 쓴다.
    DisabledPluginImporters disabledImporters;
    UniquePtr<AssetService> service;
    AssetDatabaseLock lock;
    Array<EditorWarning> warnings;
    reflection_text::TextDiagnostics diagnostics;
};

// 편집 경고마다 `<명령>: <코드>: <대상>: warning <종류> (related <id>)` 한 줄을 표준 오류에 쓴다
// (AliasResolved·AliasRemoved는 경로 줄). 종료 코드는 0이다. 오류: 출력 쓰기 실패·할당 실패.
ROCKS_ASSETCOMMANDLETS_API Result<int32>
WriteWarnings(CommandletOutput& output, Allocator& allocator, StringView command,
              const Array<EditorWarning>& warnings) noexcept;

// 실패를 쓰고 1을 돌려준다: 대입 진단이 있으면 그 줄들, 없으면 에셋 진단 한 줄(`<명령>: <코드>:
// <target>: <설명>`)이다. error가 OutOfMemory면 쓰지 않고 그 오류로 실패한다.
ROCKS_ASSETCOMMANDLETS_API Result<int32>
WriteFailure(CommandletOutput& output, Allocator& allocator, StringView command, StringView target,
             const reflection_text::TextDiagnostics& diagnostics, const AssetDiagnostic& failure,
             ErrorCode error) noexcept;

// 에셋을 가리키는 인수(논리 경로나 AssetId)의 패키지 id를 id에 둔다. 경로는 세션의 색인에서
// 찾고, 없으면 별칭으로 찾아 경고 줄(AliasResolved)을 쓴다. 그래서 옮긴 에셋의 옛 경로도 된다.
// AssetId는 색인에 있는지 보지 않는다(여는 쪽이 NotFound를 낸다). 거짓이면 `<명령>:
// <코드>: <argument>: <이유>` 줄을 쓰고 failure에 종료 코드 1을 두었다(할당·출력 쓰기 실패는 그
// 오류).
//
// 예:
//   AssetId level;
//   if (!ResolveAssetArgument(output, allocator, "level-data-drop", session, args.level, level,
//                             failure)) { return failure; }
ROCKS_ASSETCOMMANDLETS_API bool ResolveAssetArgument(CommandletOutput& output, Allocator& allocator,
                                                     StringView command, const EditSession& session,
                                                     StringView argument, AssetId& id,
                                                     Result<int32>& failure) noexcept;

// 레벨에 놓는 타입을 가졌지만 에셋 타입 모듈(AssetTypeModules)만으로는 올라온다고 볼 수 없는
// 모듈이다. 레벨에 놓는 Actor나 Component를 가진 모듈을 새로 만들면 여기와
// AssetCommandlets.Build.cs의 의존에 더한다. 빠지면 그 타입이 있는 레벨이 읽기 전용으로 열려,
// 레벨을 여는 명령이 거절한다.
inline constexpr StringView LevelTypeModules[] = {"Ai", "EnginePlume", "ScriptWorld",
                                                  "WorldStreaming"};

// 레벨을 여는 명령이 레벨을 열기 전에 부른다. commandModule(명령 자신의 타입이 있는 모듈)과
// LevelTypeModules를 시작해 그 타입을 세션에 등록한다. 거짓이면 `<명령>: <코드>: <모듈>: cannot
// start the module` 줄을 쓰고 failure에 종료 코드 1을 두었다(할당·출력 쓰기 실패는 그 오류).
//
// 예:
//   if (!StartLevelTypeModules(output, allocator, "bake-lighting", session, "Ignis", failure)) {
//       return failure;
//   }
ROCKS_ASSETCOMMANDLETS_API bool StartLevelTypeModules(CommandletOutput& output,
                                                      Allocator& allocator, StringView command,
                                                      const EditSession& session,
                                                      StringView commandModule,
                                                      Result<int32>& failure) noexcept;

// 쓰기 명령이 끝날 때 색인 캐시를 쓴다(Docs/Design/AssetSystem 7.1절 16). 실패는 경고
// CacheNotWritten 한 줄과 0이다(캐시는 정확성에 필요 없다 — 할당 실패만 실행 오류).
ROCKS_ASSETCOMMANDLETS_API Result<int32> FlushCache(CommandletOutput& output, Allocator& allocator,
                                                    StringView command,
                                                    EditSession& session) noexcept;

// 프로젝트가 켠 플러그인 모듈을 plugins에 모은다(OpenSession과 세션 없이 타입만 여는
// asset-load-cooked <대상>이 쓴다). 이 실행 파일에 없는 모듈은 `<명령>: warning: <모듈>: ...` 줄을
// 쓰고, 없는 Developer 모듈(scope가 RuntimeAndDeveloper일 때)은 `<명령>: note: ...` 줄을 쓰고
// 계속한다. 거짓이면 `<명령>: <코드>: <경로>: <이유>` 줄을 쓰고 failure에 종료 코드를 두었다
// (할당·출력 쓰기 실패는 그 오류).
ROCKS_ASSETCOMMANDLETS_API bool
CollectPluginModules(CommandletOutput& output, Allocator& allocator, StringView command,
                     const ProjectLayout& layout, const ModuleLoader& modules,
                     ProjectPluginModules& plugins, Result<int32>& failure,
                     PluginModuleScope scope = PluginModuleScope::Runtime) noexcept;

// 프로젝트를 열고(write면 바로 잠그고 — 색인은 잠금 아래에서 만든다) 타입을 등록하고 서비스를
// 만든다. engineDirectory는 OpenProject와 같다. 실패하면 `<명령>: <코드>: <대상>: <설명>` 줄을 쓰고
// failure에 종료 코드를 둔다.
ROCKS_ASSETCOMMANDLETS_API bool
OpenSession(CommandletOutput& output, Allocator& allocator, StringView command, StringView project,
            StringView engineDirectory, StringView wait, bool write, EditSession& session,
            Result<int32>& failure, AssetSessionScope scope = AssetSessionScope::Project) noexcept;

} // namespace rocks::commandlet_host
