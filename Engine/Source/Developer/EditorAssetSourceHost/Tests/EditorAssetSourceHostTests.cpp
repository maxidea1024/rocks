#include "EditorAssetSourceHostTestSupport.h"

#include <AssetRuntime/AssetPrepareService.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>

// 에디터 에셋 원천 호스트 시험이다(Docs/Design/RocksStrata 39.4절 ES2): 시작·멈춤과 서비스 표,
// 단계별 시작 실패와 정리, 원천 전용 표와 구독자, Tick 오류 로그 한 번.
namespace rocks::test::editor_asset_source_host_tests_file {

using namespace rocks::editor_source_host_test;

// 서비스 단계 실패 시험이 먼저 올려 두는 준비 서비스다(불리면 안 된다).
class OccupyingPrepareService final : public AssetPrepareService {
public:
    const CookedManifest& Manifest() const noexcept override {
        platform::Fatal("OccupyingPrepareService::Manifest must not be called");
    }

    StringView CookedRoot() const noexcept override {
        platform::Fatal("OccupyingPrepareService::CookedRoot must not be called");
    }

    Result<AssetPackagePreparer*> CreatePreparer() noexcept override {
        platform::Fatal("OccupyingPrepareService::CreatePreparer must not be called");
    }

    void DestroyPreparer(AssetPackagePreparer&) noexcept override {
        platform::Fatal("OccupyingPrepareService::DestroyPreparer must not be called");
    }
};

EditorAssetSourceStats HostSourceStats(EditorAssetSourceHost& host) noexcept {
    EditorAssetSourceStats stats;
    CHECK(host.Source() != nullptr);
    if (host.Source() == nullptr) {
        return stats;
    }

    CHECK(host.Source()->Describe(stats));
    return stats;
}

// 시작·멈춤: Start는 원천을 Initialize하고 서비스를 올린다(구독자 없음 — Info, DB 잠금은 놓음).
// 서비스로 만든 준비자의 Begin은 HasPendingWork를 참으로 하고 Tick이 쿠킹한다. Stop은 서비스를
// 내리고 원천을 놓는다. 다시 Start된다.
TEST(EditorAssetSourceHost_StartStop) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    HostScene scene(env, "source-host-start");
    REQUIRE(scene.ready);
    EditorAssetSourceHost host;
    CHECK(!host.IsRunning() && host.Source() == nullptr && !host.HasPendingWork());
    host.Tick();
    host.Stop();

    REQUIRE(host.Start(scene.Desc()));
    CHECK(host.IsRunning() && host.Source() != nullptr && !host.HasMaterialBundles());
    CHECK(host.Source()->IsInitialized());
    CHECK(host.Source()->CookedRoot().EndsWith("/Saved/EditorCooked/Windows",
                                               StringComparison::CaseSensitive));
    CHECK(logs.Count(LogLevel::Info, "Material shader bundles are not supplied",
                     "no shader type registry") == 1);
    CHECK(logs.Count(LogLevel::Info, "The editor asset source is ready at", "device 'Vulkan'") ==
          1);
    CHECK(scene.DatabaseLockFree());
    CHECK(HostSourceStats(host).listeners == 0);
    AssetPrepareService* service = HostScene::Service();
    REQUIRE(service != nullptr);
    CHECK(service->CookedRoot() == host.Source()->CookedRoot());

    auto preparer = service->CreatePreparer();
    REQUIRE(preparer);
    auto villain = preparer.Value()->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    CHECK(host.HasPendingWork());
    host.Tick();
    CHECK(!host.HasPendingWork());
    CHECK(HostSourceStats(host).cookedRecords == 1);
    CHECK(preparer.Value()->Status(villain.Value()).error == ErrorCode::None);
    preparer.Value()->Release(villain.Value());
    service->DestroyPreparer(*preparer.Value());

    host.Stop();
    CHECK(!host.IsRunning() && host.Source() == nullptr && HostScene::Service() == nullptr);
    CHECK(scene.source.SourceLockFree());
    host.Stop();

    REQUIRE(host.Start(scene.Desc()));
    CHECK(HostScene::Service() != nullptr);
    host.Stop();
    CHECK(HostScene::Service() == nullptr);
}

// 시작 실패: 필수 칸·실행 중 다시 Start(arguments), 잘못된 프로필(configuration — 파일·칸
// 로그), 프로필에 없는 장치 backend·다른 잠금 객체가 쥔 DB 잠금(source), 이미 있는 준비
// 서비스(service). 실패마다 서비스가 없고 잡은 것을 놓아 다시 Start가 된다.
TEST(EditorAssetSourceHost_StartFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    HostScene scene(env, "source-host-failures");
    REQUIRE(scene.ready);
    EditorAssetSourceHost host;

    // 필수 칸.
    EditorAssetSourceHostDesc missing = scene.Desc();
    missing.settings = nullptr;
    auto failed = host.Start(missing);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    missing = scene.Desc();
    missing.deviceShaderFormat = StringView();
    failed = host.Start(missing);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    missing = scene.Desc();
    missing.engineConfigDirectory = StringView();
    failed = host.Start(missing);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "no engine configuration directory") == 1);
    // 등록부를 준 fixture 등록에 머티리얼 재료가 없다.
    shader::ShaderTypeRegistry shaderTypes(env.allocator);
    REQUIRE(shaderTypes.Freeze());
    missing = scene.Desc();
    missing.shaderTypes = &shaderTypes;
    missing.cookProcessors.materialParts = nullptr;
    failed = host.Start(missing);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "could not start at arguments (InvalidArgument)") == 4);
    CHECK(!host.IsRunning() && HostScene::Service() == nullptr);

    // 실행 중 다시 Start는 실행 중인 원천을 건드리지 않는다.
    REQUIRE(host.Start(scene.Desc()));
    failed = host.Start(scene.Desc());
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "already running") == 1);
    CHECK(host.IsRunning() && HostScene::Service() != nullptr);
    host.Stop();

    // 잘못된 프로필 파일(JSON 문법).
    logs.Clear();
    REQUIRE(scene.WriteProfile("{\"graphicsBackends\": "));
    failed = host.Start(scene.Desc());
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "configuration was rejected: engine target profile",
                     "field json") == 1);
    CHECK(logs.Count(LogLevel::Error, "could not start at configuration") == 1);
    CHECK(!host.IsRunning() && HostScene::Service() == nullptr);
    REQUIRE(scene.WriteProfile(HostProfileText));

    // 장치 backend가 호스트 프로필에 없다.
    logs.Clear();
    EditorAssetSourceHostDesc other = scene.Desc();
    other.deviceBackend = "D3D12";
    failed = host.Start(other);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "The device backend 'D3D12' is not in the host profile",
                     "'Windows'") == 1);
    CHECK(logs.Count(LogLevel::Error, "could not start at source") == 1);
    CHECK(scene.source.SourceLockFree() && HostScene::Service() == nullptr);

    // 다른 잠금 객체가 DB 잠금을 쥐었다(다른 프로세스·셸 쓰기 범위).
    logs.Clear();
    {
        AssetDatabaseLock held;
        REQUIRE(held.Acquire(scene.source.project.layout, 0));
        failed = host.Start(scene.Desc());
        CHECK(!failed && failed.Error() == ErrorCode::Busy);
        CHECK(logs.Count(LogLevel::Error, "Another process uses the asset database of") == 1);
        CHECK(logs.Count(LogLevel::Error, "could not start at source (Busy)") == 1);
    }

    // 이미 다른 준비 서비스가 있다: 원천을 놓는다.
    logs.Clear();
    OccupyingPrepareService occupying;
    REQUIRE(test::ProcessModules().Services().Register<AssetPrepareService>(occupying));
    failed = host.Start(scene.Desc());
    CHECK(!failed && failed.Error() == ErrorCode::AlreadyRegistered);
    CHECK(logs.Count(LogLevel::Error, "could not start at service") == 1);
    CHECK(!host.IsRunning() && scene.source.SourceLockFree());
    CHECK(HostScene::Service() == &occupying);
    CHECK(test::ProcessModules().Services().Unregister<AssetPrepareService>(occupying));

    // 실패 뒤 다시 Start가 된다. 성공한 Start 뒤 DB 잠금은 풀려 있다.
    REQUIRE(host.Start(scene.Desc()));
    CHECK(scene.DatabaseLockFree());
    host.Stop();
}

// 원천 전용 표: 등록 칸은 호스트가 만든 표로 불린다(원천 시험 장면의 표와 다른 객체). 셰이더 타입
// 등록부를 주면 구독자가 붙고(listener 하나) 머티리얼 재료를 등록 state에서 받는다.
TEST(EditorAssetSourceHost_SourceOnlyTables) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    HostScene scene(env, "source-host-tables");
    REQUIRE(scene.ready);
    EditorAssetSourceHost host;
    REQUIRE(host.Start(scene.Desc()));
    CHECK(scene.fixture.hookCalls == 1 && scene.fixture.processorCalls == 1);
    CHECK(scene.fixture.hookTable != nullptr && scene.fixture.hookTable != &scene.source.hooks);
    CHECK(scene.fixture.processorTable != nullptr &&
          scene.fixture.processorTable != &scene.source.project.processors);
    // 구독자가 없으면 재료를 받기만 하고 쓰지 않는다.
    CHECK(!host.HasMaterialBundles());
    host.Stop();

    shader::ShaderTypeRegistry shaderTypes(env.allocator);
    REQUIRE(shaderTypes.Freeze());
    EditorAssetSourceHostDesc desc = scene.Desc();
    desc.shaderTypes = &shaderTypes;
    const uint32 partsBefore = scene.fixture.partsCalls;
    REQUIRE(host.Start(desc));
    CHECK(scene.fixture.partsCalls == partsBefore + 1);
    CHECK(scene.fixture.hookCalls == 2 && scene.fixture.processorCalls == 2);
    CHECK(host.HasMaterialBundles());
    CHECK(HostSourceStats(host).listeners == 1);
    host.Stop();
    CHECK(HostScene::Service() == nullptr);
}

// Tick 오류 로그: 원천이 고장 상태(쿠킹 뒤 닫기 실패)가 되면 Tick 오류가 이어져도 Error는 한
// 번이다.
TEST(EditorAssetSourceHost_TickLogsOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    HostScene scene(env, "source-host-tick");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceHostDesc desc = scene.Desc();
    desc.sourceAllocator = &failing;
    bool broken = false;
    for (uint64 attempt = 1; !broken; ++attempt) {
        REQUIRE(attempt < 100000);
        scene.source.project.files.Remove(SourceRecord);
        EditorAssetSourceHost host;
        REQUIRE(host.Start(desc));
        AssetPrepareService* service = HostScene::Service();
        REQUIRE(service != nullptr);
        auto preparer = service->CreatePreparer();
        REQUIRE(preparer);
        auto villain = preparer.Value()->Begin(FixedId(VillainId), LoadPriority::Normal);
        auto leaf = preparer.Value()->Begin(FixedId(LeafId), LoadPriority::Low);
        REQUIRE(villain && leaf);
        logs.Clear();
        failing.FailFromAttempt(attempt);
        host.Tick();
        failing.DisableFailure();
        broken = logs.Count(LogLevel::Error, "could not prepare packages") != 0;
        if (broken) {
            // 원천이 고장 상태라 이후 Tick도 같은 오류다(일시 실패가 아니다 — 원천 Tick 오류는
            // 고장 상태에서만 난다).
            CHECK(logs.Count(LogLevel::Error, "could not close opened packages",
                             "the source is broken") == 1);
            CHECK(logs.Count(LogLevel::Error, "could not prepare packages (OutOfMemory)") == 1);
            host.Tick();
            host.Tick();
            CHECK(logs.Count(LogLevel::Error, "could not prepare packages") == 1);
            CHECK(host.Source()->Tick().Error() == ErrorCode::OutOfMemory);
        } else {
            CHECK(logs.Count(LogLevel::Error, "the source is broken") == 0);
        }

        preparer.Value()->Release(villain.Value());
        preparer.Value()->Release(leaf.Value());
        service->DestroyPreparer(*preparer.Value());
        host.Stop();
    }
}

} // namespace rocks::test::editor_asset_source_host_tests_file
