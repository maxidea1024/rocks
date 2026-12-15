#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetSource.h"

#include <AssetRuntime/AssetPrepareService.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorAssetSourceHost/EditorAssetSourceHostDesc.h>
#include <EditorAssetSourceHost/EditorAssetSourceProject.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/Test.h>

// 셸 에디터 에셋 원천 시험이다(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.4절 ES4a):
// 프로젝트가 없거나 설정 문맥이 없으면 이유 Info 한 번과 원천 없음(서비스 표 그대로·Error 없음),
// 원천 문맥 상수 둘이 셸 EditorAssetContext와 다름. 원천이 실제로 도는 길은 셸 self-test가 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_source_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::EditorAssetContext;
using editor::EditorNotifications;
using editor::ShellAssetSource;

namespace {

// 원천이 꺼진 이유별 Info 문장이다(ShellAssetSource::Start).
constexpr StringView AssetSourceOffNoProject =
    "The editor asset source is off: there is no project";
constexpr StringView AssetSourceOffNoSettings =
    "The editor asset source is off: the shell has no settings context";

// EditorFramework Info 중 expected 문장과 모든 Error를 센다.
class AssetSourceLogSink final : public RuntimeLogSink {
public:
    explicit AssetSourceLogSink(StringView expected) noexcept : expected_(expected) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error) {
            ++errors;
        } else if (event.level == LogLevel::Info && event.category == "EditorFramework" &&
                   event.message == expected_) {
            ++offInfos;
        }

        return Result<void>::Success();
    }

    uint32 offInfos = 0;
    uint32 errors = 0;

private:
    StringView expected_;
};

// 원천 시험의 수동 로그 시스템이다.
struct AssetSourceLogs {
    explicit AssetSourceLogs(StringView expected) noexcept
        : sink(expected), logs(allocator, MakeConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    SystemAllocator allocator;
    AssetSourceLogSink sink;
    LogSystem logs;
    bool started = false;
};

// 원천을 시작해 보고 꺼진 채인지 본다(이유 Info 한 번, Error 없음, 서비스 표 그대로).
void CheckAssetSourceOff(AssetEnv& env, SessionScene& scene, config::ConfigContext* settings,
                         StringView expected) noexcept {
    ModuleLoader& modules = test::ProcessModules();
    const AssetPrepareService* before = modules.Services().Find<AssetPrepareService>();
    AssetSourceLogs logs(expected);
    CHECK(logs.started);
    if (!logs.started) {
        return;
    }

    LogInstallScope installed(logs.logs);
    EditorNotifications notifications;
    ShellAssetSource source(env.allocator, modules, scene.session, env.types, env.names,
                            notifications);
    source.Start(settings, graphics::Backend::D3D12);
    CHECK(!source.IsRunning());
    CHECK(!source.HasPendingWork());
    source.Tick();
    (void)logs.logs.Pump();
    CHECK(logs.sink.offInfos == 1);
    CHECK(logs.sink.errors == 0);
    CHECK(modules.Services().Find<AssetPrepareService>() == before);
}

} // namespace

TEST(ShellAssetSource_OffWithoutProject) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-asset-source-engine-only", "shell-asset-source-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env, true));
    REQUIRE(scene.session.IsEngineOnly());
    // 설정 문맥이 없어도 프로젝트 없음이 먼저다.
    CheckAssetSourceOff(env, scene, nullptr, AssetSourceOffNoProject);
}

TEST(ShellAssetSource_OffWithoutSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-asset-source-project", "shell-asset-source-project-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(!scene.session.IsEngineOnly());
    CheckAssetSourceOff(env, scene, nullptr, AssetSourceOffNoSettings);
}

TEST(ShellAssetSource_Contexts) {
    CHECK(!(EditorAssetSourceContext == EditorAssetContext));
    CHECK(!(EditorAssetSourceProjectContext == EditorAssetContext));
}

} // namespace shell_asset_source_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
