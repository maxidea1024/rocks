#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/ContentSignature.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/CookedPackageIo.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <Localization/CultureTag.h>
#include <Platform/AsyncFile.h>
#include <Task/WorkerScheduler.h>

// 게임 엔진에 에셋 런타임을 붙이는 Subsystem이다(Docs/Design/AssetSystem 11.8절 — A1e).
// 게임이 소유하는 AssetManager 하나를 만들고, 매 프레임 World Tick 전에 Pump하며, 프레임 끝에 에셋
// 객체 Registry GC를 한 조각 진행하고, 엔진 종료 순서 안에서 끝낸다. 설정은 `asset.*` CVar다.
//
// 원천 모드(22.4.1 AS5e2): 호스트가 모듈 로더 서비스로 AssetPrepareService(에디터 원천)를 올렸고
// `asset.editor_source`가 참이면 쿠킹 매니페스트를 읽지 않고 그 서비스의 매니페스트 머리·쿠킹
// 루트·준비자로 AssetManager를 만든다(요청한 에디터 패키지를 그때 쿠킹해 읽는다). 서비스는 이
// Engine을 끝내고 파괴한 뒤 내린다(실패한 Initialize·Deinitialize 없는 파괴도 준비자를 놓는다).
//
// 사용 예(게임 실행 파일):
//   const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
//   EngineConfig config;
//   config.subsystems = subsystems;
//   config.settings = &hostSettings.Context();     // 필수 — asset.* CVar를 읽는다
//   ...
//   AssetManager& assets = engine.GetSubsystem<EngineAssetsSubsystem>()->Manager();
//   LoadTicket ticket = assets.RequestAsset(request).Value();
//
// 종료 계약(11.8절 6): lease·티켓·scope·명령 handle 객체는 이 Subsystem의 정리 전에 소멸해야 한다 —
// World가 쥔 것은 World 파괴가, EngineClient는 OnEngineShutdown까지(OnEngineStart가 실패를 돌려주면
// OnEngineShutdown이 불리지 않으므로 그 반환 전에), EngineLoopHooks는 CompleteInFlightWork까지, 이
// Subsystem에 의존하는 다른 Subsystem은 자기 Deinitialize까지 놓는다. 남으면 AssetManager 파괴가
// platform::Fatal이다.
namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

class AssetPrepareService;
class StringBuilderBase;

namespace engine_assets_detail {
class AssetCultureGroups;
} // namespace engine_assets_detail

// `asset.*` CVar와 에셋 그룹 언어 설정(AssetCultureGroupSettings)을 등록한다(모듈
// RegisterSettings가 부르고, 호스트 없이 설정 문맥을 만드는 시험도 부른다). 두 번 불러도 된다.
// 문맥의 TypeRegistry에 EngineAssets 모듈의 타입이 있어야 한다(호스트는 HostSettings가 먼저
// 등록한다). 오류는 ConfigContext::Register·RegisterSettings와 같다(타입이 없으면 NotFound).
ROCKS_ENGINEASSETS_API Result<void>
RegisterEngineAssetsSettings(config::ConfigContext& context) noexcept;

// 쿠킹 루트를 정한다(11.8절 3, 10.3.1절 A4f4 5번): configured가 비지 않았으면 그것, 비었고
// engineOnlyDirectory가 있으면 `<engineOnlyDirectory>/Saved/Cooked/<runtimeProfile>`(엔진 전용 실행
// — `asset-cook --engine`의 쿠킹 루트), 아니면 executableDir + "/Cooked"다. out 뒤에 붙인다. 오류:
// 쓸 값이 없으면(executableDir까지 빔) InvalidArgument, 할당 실패.
ROCKS_ENGINEASSETS_API Result<void>
ResolveCookedRoot(StringView configured, StringView engineOnlyDirectory, StringView runtimeProfile,
                  StringView executableDir, String& out) noexcept;

// configured가 비지 않았으면 그것, 비었으면 빌드 플랫폼의 기본 실행 프로파일 id(Windows·Mac·
// Android — 10절 TargetProfile)다.
ROCKS_ENGINEASSETS_API StringView ResolveRuntimeProfile(StringView configured) noexcept;

// 실행 파일 경로에서 디렉터리 부분이다('/'·'\\' 마지막 구분자 앞, 없으면 빈 값).
ROCKS_ENGINEASSETS_API StringView ExecutableDirectoryOf(StringView executablePath) noexcept;

// 관측 값이다(시험·도구 — 11.8절 5).
struct EngineAssetsStats {
    // 이번 실행에서 끝난 에셋 Registry GC cycle 수다.
    uint64 gcCycles = 0;
    // Busy(열린 생성 트랜잭션·Borrow)로 GC 조각을 건너뛴 프레임 수다.
    uint64 gcBusySkips = 0;
    // 실패한 Pump 수다(처음 한 번만 Error — 실패는 되돌아오지 않는다, 종료 뒤 등).
    uint64 pumpFailures = 0;
    // 실패한 GC 조각 수(Busy 제외 — 매번 기록)다.
    uint64 gcFailures = 0;
    // 엔진 GC scheduler를 넘겨 병렬 표식으로 돌린 GC 조각 수다(엔진 gcWorkers가 0이면 0).
    uint64 gcParallelSteps = 0;
    // GC 수집 요청 대기 중인지다(Discard한 패키지의 RootRef를 놓았고 아직 cycle이 끝나지 않음).
    bool gcPending = false;
    // 끝난 cycle 뒤에도 Discard된 객체가 남아 재시도 시간을 세는 중인지다(11.8절 5).
    bool lingering = false;
    // 로더 worker scheduler의 worker 수다(asset.loader.workers — 초기화 뒤).
    uint32 loaderWorkers = 0;
    // 서명 봉투로 시작했는지와 그 contentVersion이다(ContentSigning.ko.md 7절 4 — 초기화 뒤).
    bool contentSigned = false;
    uint64 contentVersion = 0;
    // 에디터 원천 모드로 시작했는지다(22.4.1 AS5e2 — 초기화 뒤).
    bool editorSource = false;
    // 언어별 판을 다시 고른 횟수(AssetManager::SetAssetCulture — 텍스트 언어나 그룹 언어가 바뀜, 한
    // 프레임에 여럿이 바뀌어도 한 번)와 고르지 못한 횟수다(Docs/Design/Localization 6.5절
    // LZ5d4·LZ11 — 프레임 시작의 실패는 Warning 한 번씩, 앞 언어 그대로). 처음 건 언어도 바꾼
    // 횟수에 든다(원문 공급자의 en 포함 — 표는 원본 그대로여도). 에디터 Engine과 원천
    // 모드는 걸지 않아 둘 다 0이다(LZ5d5). SetAssetGroupCulture의 실패는 돌려주는 오류로만 알린다.
    uint64 assetCultureChanges = 0;
    uint64 assetCultureFailures = 0;
};

class ROCKS_ENGINEASSETS_API EngineAssetsSubsystem final : public EngineSubsystem {
public:
    // allocator는 쿠킹 루트·프로파일 문자열의 저장소다(Subsystem 생성 정보가 엔진 allocator를
    // 준다).
    explicit EngineAssetsSubsystem(Allocator& allocator) noexcept;
    EngineAssetsSubsystem(const EngineAssetsSubsystem&) = delete;
    EngineAssetsSubsystem& operator=(const EngineAssetsSubsystem&) = delete;
    // 부분 초기화에도 안전하다(만든 것만 역순으로 끝낸다).
    ~EngineAssetsSubsystem() override;

    // 콘텐츠 서명 신뢰 정보를 등록한다(ContentSigning.ko.md 7절 3 — 신뢰 공개키·최소 버전·scope는
    // 실행 파일 안에 있어야 한다). 그 뒤 초기화하는 엔진과 HostCookedTexts::Open이 쓴다 — 호스트는
    // StartHostTextService보다 먼저 등록한다(어느 스레드에서 불러도 되고 등록은
    // 원자적이다 — 이미 초기화한 엔진은 영향이 없다). trust와 그 키 배열은 그 엔진들보다 오래
    // 살아야 한다. nullptr은 해제다(쿠킹 루트에 서명 봉투가 있으면 초기화가 InvalidArgument로
    // 실패한다).
    //
    // 사용 예(게임 진입점 — 빌드 규칙이 생성할 신뢰 목록 대신):
    //   static const TrustedContentKey keys[] = {{keyId, publicKey}};
    //   static ContentTrust trust{keys, 7, MakeContentScope("MyGame", "live").Value()};
    //   EngineAssetsSubsystem::SetContentTrust(&trust);
    static void SetContentTrust(const ContentTrust* trust) noexcept;

    // 엔진 전용 실행(Sandbox 등 — 프로젝트 없이 엔진 쿠킹 결과를 쓰는 실행)의 엔진 디렉터리를 둔다
    // (10.3.1절 A4f4 5번): `asset.cooked_root`가 비면 쿠킹 루트가
    // `<engineDirectory>/Saved/Cooked/<실행 프로파일>`이다. 빈 값이면 해제다(실행 파일 기준으로
    // 돌아간다). 프로세스 값이라 여러 Engine이 함께 본다(UE FPaths::EngineDir처럼).
    //
    // 수명·순서: 엔진 Initialize 전에만 부른다(Initialize가 한 번 읽어 쿠킹 루트를 복사한다).
    // engineDirectory의 byte는 이 프로세스에서 엔진들이 Initialize를 마칠 때까지 살아 있어야 한다.
    // 포장된 게임·프로젝트 실행은 부르지 않는다.
    //
    // 사용 예(엔진 전용 호스트):
    //   if (auto found = FindEngineDirectory(Span<char>(engineDir)); found) {
    //       EngineAssetsSubsystem::SetEngineOnlyDirectory(StringView(engineDir, found.Value()));
    //   }
    static void SetEngineOnlyDirectory(StringView engineDirectory) noexcept;

    // 11.8절 4의 순서로 만든다. 실패하면 만든 것을 역순으로 되돌리고 그 오류를 돌려준다(기록 한
    // 번). 매니페스트는 쿠킹 루트에 서명 봉투(CookedManifest.rsig)가 있으면 그것만 읽어 검증한다.
    // 없으면 Release 구성은 NotFound로 실패하고, 그 밖의 구성은 Warning 한 번 뒤
    // CookedManifest.rman을 읽는다(ContentSigning.ko.md 7절 4). 원천 모드는 매니페스트를 읽지 않고
    // 서비스의 것을 빌리며 `asset.cooked_root`·`asset.runtime_profile`은 무시한다(설정돼 있으면
    // Info 로그). 오류: 엔진 설정 문맥 없음 InvalidArgument, 에셋 그룹 설정의 잘못(빈 이름·같은
    // 이름·두 번 적은 타입·`none`·에셋이 아닌 클래스 InvalidArgument, 모르는 타입 NotFound), 봉투가
    // 있는데 신뢰 정보 없음
    // InvalidArgument, 봉투 검증(ContentNotTrusted / AuthenticationFailed 등), 쿠킹 루트 결정·
    // 매니페스트 읽기(없으면 NotFound)·검증(CorruptPackage 진단)·IO context 시작·scheduler 시작·
    // 준비자 만들기(서비스 CreatePreparer)·AssetManager 초기화(프로파일 다름 IncompatibleCook 등)의
    // 오류, 할당 실패.
    Result<void> Initialize(Engine& engine) noexcept override;
    // 에셋 언어를 텍스트 언어에 맞춘 뒤(Docs/Design/Localization 6.5절 LZ5d4 — 에디터 Engine·원천
    // 모드는 맞추지 않는다, LZ5d5) World Tick 전 Pump(11.8절 5).
    void OnFrameBegin(Engine& engine) noexcept override;
    // 에셋 객체 Registry GC 한 조각(11.8절 5).
    void OnFrameEnd(Engine& engine) noexcept override;
    // AssetManager::Shutdown(11.8절 6 — 대기 callback에 ShuttingDown, 진행 중 IO·worker 대기).
    Result<void> CompleteInFlightWork(Engine& engine) noexcept override;
    // AssetManager 파괴와 실행기·IO 종료(11.8절 6).
    void Deinitialize(Engine& engine) noexcept override;

    // 초기화 뒤 유효하다(게임 스레드).
    AssetManager& Manager() noexcept {
        return *manager_;
    }

    // 에셋 그룹(AssetCultureGroupSettings::groups)의 언어를 바꾼다(Docs/Design/Localization 6.5절
    // LZ11 — UE SetCurrentAssetGroupCulture). 다음 로드부터 그 그룹의 타입은 culture의 판을 쓰고,
    // 그 판이 없으면 원본이다. 빈 값이면 다시 화면 언어를 따른다. 이미 로드한 에셋은 그대로다. 화면
    // 언어가 바뀌어도 남고, 그 그룹의 설정이 바뀌면 설정 값이 된다. 설정에는 저장하지 않는다 —
    // 플레이어의 선택을 저장하려면 설정 `Engine.AssetCultureGroups.cultures`를 바꾼다. 그룹 이름은
    // ASCII 대소문자를 가리지 않는다. 게임 스레드에서 부른다.
    //
    // 사용 예(음성 언어 옵션):
    //   if (auto changed = assets.SetAssetGroupCulture("Voice", "en"); !changed) { ... }
    //
    // 오류(실패하면 그대로다): 초기화 전 InvalidArgument, 다른 스레드 WrongThread, 언어별 판을 쓰지
    // 않는 에디터 Engine·원천 모드 Unsupported, 모르는 그룹 NotFound, 태그 문법 InvalidArgument,
    // 표에 없는 언어 Unsupported, 너무 긴 태그 CapacityExceeded, AssetManager::SetAssetCulture의
    // 오류(할당 실패 등).
    Result<void> SetAssetGroupCulture(StringView group, StringView culture) noexcept;

    // 에셋 그룹이 쓰는 언어다. 따로 고르지 않았으면 화면 언어, 텍스트 언어를 아직 보지 못했으면
    // 원문 언어다. 게임 스레드에서 부른다. 오류: 초기화 전 InvalidArgument, 모르는 그룹 NotFound.
    //
    // 사용 예: auto voice = assets.AssetGroupCulture("Voice");   // "en"
    Result<CultureTag> AssetGroupCulture(StringView group) const noexcept;

    // 이 Subsystem을 쥔 Engine이다(EngineBlockingSection을 여는 쪽이 쓴다). Initialize 뒤에 부른다.
    Engine& OwnerEngine() const noexcept {
        return *engine_;
    }

    // 결정된 쿠킹 루트와 실행 프로파일이다(초기화 뒤).
    StringView CookedRoot() const noexcept {
        return cookedRoot_.View();
    }

    StringView RuntimeProfile() const noexcept {
        return profile_.View();
    }

    // 읽은(서명 확인을 마친) 쿠킹 매니페스트다(원천 모드는 서비스의 매니페스트 머리 — 항목 없음).
    // 초기화 뒤 Deinitialize까지 유효하다. 셰이더 쪽이 backend 표·artifact 표(FindArtifact)를
    // 여기서 읽는다(Docs/Design/AssetSystem 10.3절 8항).
    const CookedManifest& Manifest() const noexcept {
        return *manifestView_;
    }

    EngineAssetsStats Stats() const noexcept {
        return stats_;
    }

private:
    // Initialize의 두 갈래다: 쓸 매니페스트·쿠킹 루트·프로파일을 정한다(원천 모드는 서비스에서
    // 빌리고, 매니페스트 모드는 설정으로 루트를 정해 봉투·rman을 읽는다). 실패하면 걸린 단계 이름을
    // stage에 쓰고 오류를 돌려준다(Initialize가 기록하고 Teardown한다).
    Result<void> InitializeEditorSource(AssetPrepareService& service,
                                        StringBuilderBase& stage) noexcept;
    Result<void> InitializeCookedManifest(AssetDiagnostic& diagnostic,
                                          StringBuilderBase& stage) noexcept;
    // 만든 것을 역순으로 끝낸다(Deinitialize·초기화 실패·소멸).
    void Teardown() noexcept;
    void StepGarbageCollection() noexcept;
    // 에셋 그룹 설정을 읽고 설정 변경을 구독한다(Localization 6.5절 LZ11). 오류: 그룹 설정의
    // 잘못(Error 로그 뒤 그 오류), 할당 실패.
    Result<void> InitializeCultureGroups() noexcept;
    // 언어별 판을 쓰는 Engine인지다: 에디터 Engine(EngineConfig::editor)과 원천 모드(준비자 — 판
    // 짝이 없다)는 아니다(LZ5d5).
    bool UsesAssetCulture() const noexcept;
    // 텍스트 언어와 그룹 언어를 에셋 언어로 건다(Initialize 끝과 프레임 시작, 게임 스레드). 바뀐
    // 것이 없으면 아무것도 하지 않고, 여럿이 바뀌어도 표를 한 번만 짓는다.
    void SyncAssetCulture() noexcept;
    // 기본 텍스트 공급자(DefaultTextContextProvider)의 문맥 언어가 바뀌었으면 건다(LZ5d4 — 걸었으면
    // 참). 공급자가 없거나 문맥 revision이 그대로면 거짓이다. 공급자가 중간에 없어지면 마지막
    // 언어를 그대로 둔다. 걸지 못한 언어는 다른 언어가 올 때까지 다시 하지 않는다.
    bool FollowTextCulture() noexcept;
    // culture와 지금 그룹 언어로 해석 표를 짓고, 지었으면 그룹 언어를 확정한다.
    Result<void> SelectAssetVersions(const CultureTag& culture) noexcept;
    // 그룹에 들지 않은 에셋의 언어다(아직 건 텍스트 언어가 없으면 원문 언어).
    CultureTag TextAssetCulture() const noexcept;

    Engine* engine_ = nullptr;
    Allocator* allocator_ = nullptr;
    String cookedRoot_;
    String profile_;
    // 원천 모드의 서비스와 그것이 준 준비자다(빌림 — Teardown이 AssetManager 뒤에 준비자를 놓는다).
    // 서비스는 이 Subsystem의 Teardown(Deinitialize·초기화 실패·소멸) 뒤까지 살아야 한다 — 호스트가
    // Engine을 끝내고 파괴한 뒤 서비스를 내린다.
    AssetPrepareService* service_ = nullptr;
    AssetPackagePreparer* preparer_ = nullptr;
    // 쓰는 매니페스트다(매니페스트 모드는 manifest_, 원천 모드는 서비스 Manifest()).
    const CookedManifest* manifestView_ = nullptr;
    // 생성 순서대로 선언한다(역순 소멸 — 11.8절 4).
    UniquePtr<CookedManifest> manifest_;
    platform::AsyncIoContext io_;
    bool ioStarted_ = false;
    UniquePtr<AsyncCookedPackageIo> files_;
    // 스트리밍 bulk 범위 IO다(AssetSystem 20.6 1 — 같은 io_).
    UniquePtr<AsyncStreamedBulkIo> streamedFiles_;
    UniquePtr<WorkerScheduler> scheduler_;
    UniquePtr<WorkerSchedulerLoaderWorker> worker_;
    UniquePtr<AssetManager> manager_;
    EngineAssetsStats stats_;
    // cycle 도중 RootRef를 놓은 패키지가 있었는지다(끝난 뒤 한 번 더 돈다).
    bool releasedDuringCycle_ = false;
    // lingering 동안 흐른 엔진 프레임 시간(delta 합, 초)이다.
    double lingerSeconds_ = 0.0;
    // 마지막으로 본 텍스트 문맥 revision(0은 아직 없음)과 건 에셋 언어(처음은 빈 값 — 원본)다.
    uint64 textRevision_ = 0;
    CultureTag assetCulture_;
    // 마지막으로 걸지 못한 언어다(같은 언어의 재게시에 다시 하지 않는다 — 다른 언어가 오면 지운다).
    String failedCulture_;
    // 에셋 그룹의 언어와, 그 설정을 구독한 문맥·구독이다(설정이 바뀌었는지는 Sync가 표시한다).
    UniquePtr<engine_assets_detail::AssetCultureGroups> cultureGroups_;
    config::ConfigContext* cultureSettings_ = nullptr;
    DelegateHandle settingsSynced_{};
    bool groupSettingsChanged_ = false;
    // Initialize를 부른 스레드다.
    uint64 ownerThread_ = 0;
};

// 엔진 Subsystem 목록에 넣는 생성 정보다.
ROCKS_ENGINEASSETS_API EngineSubsystemType EngineAssetsSubsystemType() noexcept;

} // namespace rocks

// 다른 모듈(게임·시험)이 GetSubsystem<EngineAssetsSubsystem>()으로 찾으므로 모듈 사이에 같은 키를
// export한다(World/Subsystem.h SubsystemKeyOf, Docs/Design/BuildTargets 3.8절 BS8e).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::EngineAssetsSubsystem, ROCKS_ENGINEASSETS_API)
