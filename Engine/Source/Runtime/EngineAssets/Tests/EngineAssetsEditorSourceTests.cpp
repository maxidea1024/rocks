#include "../../AssetRuntime/Tests/PrepareTestSupport.h"
#include "EngineAssetsTestSupport.h"

#include <AssetRuntime/AssetPrepareService.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

// EngineAssets 에디터 원천 모드 시험이다(Docs/Design/AssetSystem 22.4.1 AS5e2): 프로세스 모듈
// 로더에 가짜 AssetPrepareService(디스크 장면의 매니페스트 머리·루트, AS5b 손 준비자)를 올리고
// 엔진을 띄운다. 원천 모드 시작(Info 로그·editorSource·서비스 머리·서명 없음·asset.cooked_root·
// asset.runtime_profile 무시 로그), 요청 → 준비 → 로드, 종료 때 DestroyPreparer 정확히 한 번
// (AssetManager 뒤), asset.editor_source=false면 매니페스트 모드와 Info 로그, 서비스 없으면 지금
// 그대로, CreatePreparer 실패·AssetManager 초기화 실패·할당 실패의 정리를 본다.
namespace rocks::test::engine_assets_editor_source_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_assets_test;
using rocks::test::config::DevelopmentRules;

// 구현의 로그 템플릿이다(문구가 같아야 한다).
constexpr const char* SourceStartedLog =
    "EngineAssets reads assets from the editor package source '{Root}', profile '{Profile}'";
constexpr const char* SourceIgnoredLog =
    "EngineAssets ignores the editor package source (asset.editor_source=false)";
constexpr const char* RootIgnoredLog =
    "asset.cooked_root {Root} is ignored in editor package source mode";
constexpr const char* ProfileIgnoredLog =
    "asset.runtime_profile {Profile} is ignored in editor package source mode";
// 원천 모드가 무시하는 설정 값이다(쓰였다면 초기화가 실패한다 — 루트 없음·프로필 다름).
constexpr StringView IgnoredRoot = "rocks-editor-source-ignored-root";
constexpr StringView IgnoredProfile = "Mac";

// 가짜 준비자 서비스다: 매니페스트 머리(항목 없음)와 디스크 장면 루트를 주고, 준비자는 손
// 준비자 하나(장면 1·2·3을 알고 Begin하면 바로 쿠킹 끝)다. 부른 횟수와 놓을 때의 상태를 남긴다.
class FakePrepareService final : public AssetPrepareService {
public:
    explicit FakePrepareService(DiskScene& disk) noexcept
        : header(disk.env.allocator), root(disk.Root()) {
        FillManifestHeader(header);
        preparer.scene = &disk.scene;
        preparer.allocator = &disk.env.allocator;
        preparer.Know({1, 2, 3});
        preparer.autoCook = true;
    }

    const CookedManifest& Manifest() const noexcept override {
        return header;
    }

    StringView CookedRoot() const noexcept override {
        return root;
    }

    Result<AssetPackagePreparer*> CreatePreparer() noexcept override {
        ++creates;
        if (createError != ErrorCode::None) {
            return Result<AssetPackagePreparer*>::Failure(createError);
        }

        return Result<AssetPackagePreparer*>::Success(&preparer);
    }

    void DestroyPreparer(AssetPackagePreparer& given) noexcept override {
        ++destroys;
        destroyedOwn = &given == &preparer;
        // AssetManager가 먼저 끝났으면 그 준비 handle이 모두 놓였다.
        liveAtDestroy = preparer.live;
    }

    TestPreparer preparer;
    CookedManifest header;
    StringView root;
    ErrorCode createError = ErrorCode::None;
    uint32 creates = 0;
    uint32 destroys = 0;
    bool destroyedOwn = false;
    uint32 liveAtDestroy = 0;
};

// 프로세스 모듈 로더에 서비스를 기반 형식으로 올리고 소멸 때 내린다(Engine보다 먼저 선언한다).
class RegisteredPrepareService {
public:
    explicit RegisteredPrepareService(AssetPrepareService& service) noexcept
        : service_(service),
          registered_(
              test::ProcessModules().Services().Register<AssetPrepareService>(service).IsOk()) {
    }

    ~RegisteredPrepareService() {
        if (registered_) {
            CHECK(test::ProcessModules().Services().Unregister<AssetPrepareService>(service_));
        }
    }

    RegisteredPrepareService(const RegisteredPrepareService&) = delete;
    RegisteredPrepareService& operator=(const RegisteredPrepareService&) = delete;

    bool Registered() const noexcept {
        return registered_;
    }

private:
    AssetPrepareService& service_;
    bool registered_;
};

// asset.* CVar를 등록하고 쿠킹 루트·프로필·asset.editor_source를 넣은 뒤 시작을 마친다.
bool PrepareSourceSettings(config::ConfigContext& context, StringView root, StringView profile,
                           StringView editorSource) noexcept {
    return RegisterEngineAssetsSettings(context).IsOk() &&
           context.AddAssignment(config::ConfigLayer::Session, "test", "asset.cooked_root", root)
               .IsOk() &&
           context
               .AddAssignment(config::ConfigLayer::Session, "test", "asset.runtime_profile",
                              profile)
               .IsOk() &&
           context
               .AddAssignment(config::ConfigLayer::Session, "test", "asset.editor_source",
                              editorSource)
               .IsOk() &&
           context.Sync().IsOk() && context.CompleteStartup().IsOk();
}

// 첫 기록 메시지에 text가 있는지다.
bool LoggedWith(LogLevel level, const char* messageTemplate, StringView text) noexcept {
    return StringView(CapturedLogs.Message(level, messageTemplate))
        .Contains(text, StringComparison::CaseSensitive);
}

// 원천 모드 시작: 매니페스트는 서비스 머리(같은 객체 — 서명 없음), 쿠킹 루트는 서비스 루트,
// 프로필은 머리 profileId다. 설정된 asset.cooked_root·asset.runtime_profile은 무시하고 각각 Info
// 로그를 남긴다. 시작 Info 로그는 원천 문구다(매니페스트 모드 문구 없음). 프레임 밖 LoadBlocking은
// 준비자에 물어(Begin) 준비한 항목으로 디스크에서 로드한다. 종료하면 준비자를 AssetManager 뒤에
// 정확히 한 번 놓는다(그때 남은 준비 handle 없음).
TEST(EngineAssets_EditorSourceStarts) {
    ManualEngineAssetsLogs logs;
    LogInstallScope installed(logs.logs);
    DiskScene disk("editor-source");
    REQUIRE(disk.Write());
    FakePrepareService service(disk);
    RegisteredPrepareService registration(service);
    REQUIRE(registration.Registered());
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareSourceSettings(fixture.Context(), IgnoredRoot, IgnoredProfile, "true"));
    logs.Pump();
    CapturedLogs.Reset();
    SystemAllocator allocator;
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    {
        Engine engine(allocator);
        REQUIRE(engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr)));
        EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
        REQUIRE(assets != nullptr);
        CHECK(&assets->Manifest() == &service.header);
        CHECK(assets->CookedRoot() == disk.Root());
        CHECK(assets->RuntimeProfile() == "Windows");
        const EngineAssetsStats stats = assets->Stats();
        CHECK(stats.editorSource);
        // 원천 모드는 에셋 언어를 걸지 않는다(Localization 6.5절 LZ5d4 — LZ5d5).
        CHECK(stats.assetCultureChanges == 0 && stats.assetCultureFailures == 0);
        CHECK(!stats.contentSigned && stats.contentVersion == 0);
        CHECK(service.creates == 1 && service.destroys == 0);
        CHECK(assets->Manager().Loader().EntryCount() == 0);
        // 원천 모드에는 언어별 판의 짝 테이블이 없어 그룹 언어를 고를 수 없다(Localization 6.5절).
        CHECK(assets->SetAssetGroupCulture("Voice", "ko").Error() == ErrorCode::Unsupported);
        logs.Pump();
        CHECK(CapturedLogs.Count(LogLevel::Info, SourceStartedLog) == 1);
        CHECK(LoggedWith(LogLevel::Info, SourceStartedLog, disk.Root()));
        CHECK(LoggedWith(LogLevel::Info, SourceStartedLog, "profile 'Windows'"));
        CHECK(CapturedLogs.Count(LogLevel::Info, StartedLog) == 0);
        CHECK(CapturedLogs.Count(LogLevel::Info, SourceIgnoredLog) == 0);
        CHECK(CapturedLogs.Count(LogLevel::Info, RootIgnoredLog) == 1);
        CHECK(LoggedWith(LogLevel::Info, RootIgnoredLog, IgnoredRoot));
        CHECK(CapturedLogs.Count(LogLevel::Info, ProfileIgnoredLog) == 1);
        CHECK(LoggedWith(LogLevel::Info, ProfileIgnoredLog, IgnoredProfile));

        {
            auto lease =
                assets->Manager().LoadBlocking(RequestOf(1), "EngineAssetsEditorSourceTests");
            REQUIRE(lease);
            CHECK(lease.Value().Asset() == FixedId(1));
        }

        CHECK(service.preparer.begins == 1);
        CHECK(service.preparer.pumps != 0);
        CHECK(assets->Manager().Loader().FindEntryIndex(FixedId(2)) != AssetLoaderNoEntry);
        // 준비 handle을 하나 남긴 채 끝낸다(쿠킹을 멈춘 요청 — AssetManager 종료가 놓는다).
        service.preparer.autoCook = false;
        auto pending = assets->Manager().RequestAsset(RequestOf(3));
        REQUIRE(pending);
        CHECK(service.preparer.live == 1);
        pending.Value() = LoadTicket();
        CHECK(engine.Shutdown());
        CHECK(service.destroys == 1);
    }

    CHECK(service.destroys == 1);
    CHECK(service.destroyedOwn);
    CHECK(service.liveAtDestroy == 0);
    CHECK(service.preparer.contractViolations == 0);
}

// asset.editor_source=false면 서비스가 있어도 매니페스트 모드다(Info 로그 하나, 준비자를 만들지
// 않음, 매니페스트 시작 로그). 서비스가 없으면 CVar가 참이어도 매니페스트 모드이고 원천 Info 로그가
// 없다. 매니페스트 모드의 에셋 언어는 서비스가 있어도(Sandbox `--editor-source`에 원천 끔) 텍스트
// 공급자를 따른다(Localization 6.5절 LZ5d5 — 판정은 서비스가 아니라 EngineConfig::editor, 원문
// 공급자의 en도 처음 건 언어로 센다).
TEST(EngineAssets_EditorSourceDisabledOrAbsent) {
    ManualEngineAssetsLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    SourceTextContextProvider text;
    const TextContextProviderScope installedText(&text);
    for (const bool withService : {true, false}) {
        DiskScene disk(withService ? "editor-source-off" : "editor-source-none");
        REQUIRE(disk.Write());
        FakePrepareService service(disk);
        UniquePtr<RegisteredPrepareService> registration;
        if (withService) {
            auto made = UniquePtr<RegisteredPrepareService>::TryMake(allocator, service);
            REQUIRE(made && made.Value()->Registered());
            registration = Move(made.Value());
        }

        AssetConfigFixture fixture(DevelopmentRules());
        REQUIRE(PrepareSourceSettings(fixture.Context(), disk.Root(), "Windows",
                                      withService ? "false" : "true"));
        logs.Pump();
        CapturedLogs.Reset();
        Engine engine(allocator);
        REQUIRE(engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr)));
        EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
        REQUIRE(assets != nullptr);
        CHECK(!assets->Stats().editorSource);
        CHECK(&assets->Manifest() != &service.header);
        CHECK(!assets->Manifest().entries.IsEmpty());
        CHECK(service.creates == 0);
        logs.Pump();
        CHECK(CapturedLogs.Count(LogLevel::Info, SourceIgnoredLog) == (withService ? 1u : 0u));
        CHECK(CapturedLogs.Count(LogLevel::Info, StartedLog) == 1);
        CHECK(CapturedLogs.Count(LogLevel::Info, SourceStartedLog) == 0);
        CHECK(CapturedLogs.Count(LogLevel::Info, RootIgnoredLog) == 0);
        CHECK(assets->Stats().assetCultureChanges == 1);
        REQUIRE(engine.RunFrame());
        CHECK(assets->Stats().assetCultureChanges == 1);
        CHECK(assets->Stats().assetCultureFailures == 0);
        CHECK(engine.Shutdown());
        CHECK(service.destroys == 0);
    }
}

// CreatePreparer 실패는 초기화 실패다(그 오류, "asset preparer" 단계 Error 로그, 놓을 준비자 없음).
// AssetManager 초기화 실패(머리 profileId 빈 값 — 매니페스트 검증 InvalidArgument)는 만든 준비자를
// 정확히 한 번 놓는다(엔진이 Subsystem을 파괴해도 다시 놓지 않는다).
TEST(EngineAssets_EditorSourceInitializeFailures) {
    ManualEngineAssetsLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    for (const bool failCreate : {true, false}) {
        DiskScene disk(failCreate ? "editor-source-create" : "editor-source-manager");
        REQUIRE(disk.Write());
        FakePrepareService service(disk);
        if (failCreate) {
            service.createError = ErrorCode::OutOfMemory;
        } else {
            service.header.profileId.Clear();
        }

        RegisteredPrepareService registration(service);
        REQUIRE(registration.Registered());
        AssetConfigFixture fixture(DevelopmentRules());
        REQUIRE(PrepareSourceSettings(fixture.Context(), IgnoredRoot, IgnoredProfile, "true"));
        logs.Pump();
        CapturedLogs.Reset();
        {
            Engine engine(allocator);
            const auto initialized =
                engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr));
            REQUIRE(!initialized);
            CHECK(initialized.Error() ==
                  (failCreate ? ErrorCode::OutOfMemory : ErrorCode::InvalidArgument));
            CHECK(engine.State() == EngineState::Failed);
            logs.Pump();
            CHECK(CapturedLogs.Count(LogLevel::Error, InitFailedLog) == 1);
            CHECK(LoggedWith(LogLevel::Error, InitFailedLog,
                             failCreate ? "at asset preparer:" : "at asset manager:"));
            CHECK(CapturedLogs.Count(LogLevel::Info, SourceStartedLog) == 0);
        }

        CHECK(service.creates == 1);
        CHECK(service.destroys == (failCreate ? 0u : 1u));
        CHECK(service.destroyedOwn == !failCreate);
    }
}

// 할당 실패: 엔진 allocator의 모든 할당 지점에서 원천 모드 초기화는 OutOfMemory로 실패하고, 만든
// 준비자는 모두 놓는다(만들기 수 = 놓기 수). 쿠킹 루트·프로필 문자열 복사 실패는 각 단계 이름으로
// 기록한다. 실패를 넣지 않으면 원천 모드로 시작한다.
TEST(EngineAssets_EditorSourceAllocationFailures) {
    ManualEngineAssetsLogs logs;
    LogInstallScope installed(logs.logs);
    DiskScene disk("editor-source-allocation");
    REQUIRE(disk.Write());
    FakePrepareService service(disk);
    RegisteredPrepareService registration(service);
    REQUIRE(registration.Registered());
    SystemAllocator system;
    test::NFailAllocator failing(system);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    uint32 failures = 0;
    uint32 rootFailures = 0;
    uint32 profileFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetConfigFixture fixture(DevelopmentRules());
        REQUIRE(PrepareSourceSettings(fixture.Context(), IgnoredRoot, IgnoredProfile, "true"));
        logs.Pump();
        CapturedLogs.Reset();
        bool failed = false;
        bool started = false;
        {
            Engine engine(failing);
            failing.FailOnAttempt(attempt);
            const auto initialized =
                engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr));
            failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (initialized) {
                EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
                REQUIRE(assets != nullptr);
                started = assets->Stats().editorSource;
                CHECK(engine.Shutdown());
            } else {
                CHECK(initialized.Error() == ErrorCode::OutOfMemory);
                CHECK(engine.State() == EngineState::Failed);
            }
        }

        CHECK(service.destroys == service.creates);
        logs.Pump();
        rootFailures +=
            LoggedWith(LogLevel::Error, InitFailedLog, "at cooked root: OutOfMemory") ? 1 : 0;
        profileFailures +=
            LoggedWith(LogLevel::Error, InitFailedLog, "at runtime profile: OutOfMemory") ? 1 : 0;
        if (!failed) {
            CHECK(started);
            break;
        }

        ++failures;
    }

    CHECK(failures > 1);
    CHECK(rootFailures >= 1);
    CHECK(profileFailures >= 1);
    CHECK(service.preparer.contractViolations == 0);
}

} // namespace rocks::test::engine_assets_editor_source_tests_file
