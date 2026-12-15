#include "EditorAssetSourceDeathSupport.h"
#include "EditorAssetSourceThreadSupport.h"

#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <EditorAssetSource/EditorAssetSourceService.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>

// Thread 방식 OnPrepared(준비 스레드) 안에서 값을 돌려주지 않는 원천 함수를 부르면 Fatal이다
// (Docs/Design/AssetSystem 22.4.2 6·9 AS5f4): Status·Release·DestroyClient·RemoveListener·
// 접근자(Profile·Settings·Header·CookedRoot·Record)·DeliveredEntries·서비스 LivePreparers. 모두
// 스레드 검사가 먼저라 RemoveListener도 기다리지 않고(교착 없음) Fatal이다. 자식 프로세스 probe가
// Fatal로 끝나고 stderr에 그 문구가 있는지 본다.
namespace rocks::test::editor_asset_source_thread_death_tests_file {

using namespace rocks::editor_source_test;

constexpr const char* ThreadProbeMode = "editor-asset-source-thread";

// OnPrepared에서 정한 함수를 부른다(준비 스레드 — 다른 스레드다).
class PreparedViolation final : public EditorAssetSourceListener {
public:
    void OnPrepared(const CookArtifactRequest&) noexcept override {
        if (scenario == StringView("prepared-status")) {
            (void)client->Status(handle);
        } else if (scenario == StringView("prepared-release")) {
            client->Release(handle);
        } else if (scenario == StringView("prepared-destroy")) {
            source->DestroyClient(*spare);
        } else if (scenario == StringView("prepared-remove")) {
            source->RemoveListener(token);
        } else if (scenario == StringView("prepared-profile")) {
            (void)source->Profile();
        } else if (scenario == StringView("prepared-settings")) {
            (void)source->Settings();
        } else if (scenario == StringView("prepared-header")) {
            (void)source->Header();
        } else if (scenario == StringView("prepared-root")) {
            (void)source->CookedRoot();
        } else if (scenario == StringView("prepared-record")) {
            (void)source->Record();
        } else if (scenario == StringView("prepared-delivered")) {
            (void)client->DeliveredEntries();
        } else if (scenario == StringView("prepared-service")) {
            (void)service->LivePreparers();
        }
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
    }

    StringView scenario{};
    EditorAssetSource* source = nullptr;
    EditorAssetSourceService* service = nullptr;
    EditorAssetSourceClient* client = nullptr;
    EditorAssetSourceClient* spare = nullptr;
    AssetPrepareHandle handle{};
    EditorAssetSourceListenerToken token{};
};

// Leaf 하나를 준비 스레드로 넘긴다. OnPrepared가 Fatal로 끝내야 한다 — 돌아오면 검출이 빠졌으므로
// 정리한 뒤 0이다.
int RunPreparedScenario(AssetEnv& env, StringView scenario) noexcept {
    ThreadScene thread(env, "source-thread-death");
    if (!thread.scene.ready) {
        return 3;
    }

    PreparedViolation listener;
    listener.scenario = scenario;
    EditorAssetSource source;
    if (!source.Initialize(thread.Config())) {
        return 4;
    }

    auto token = source.AddListener(listener);
    if (!token) {
        return 4;
    }

    EditorAssetSourceService service(source);
    auto made = source.CreateClient();
    auto spare = source.CreateClient();
    if (!made || !spare) {
        return 4;
    }

    EditorAssetSourceClient& client = *made.Value();
    auto begun = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    if (!begun) {
        return 4;
    }

    listener.source = &source;
    listener.service = &service;
    listener.client = &client;
    listener.spare = spare.Value();
    listener.handle = begun.Value();
    listener.token = token.Value();
    if (!source.Tick()) {
        return 4;
    }

    EditorAssetSourceTestAccess::WaitPrepared(source);
    (void)source.Tick();
    client.Release(begun.Value());
    source.DestroyClient(client);
    source.DestroyClient(*spare.Value());
    source.RemoveListener(token.Value());
    return 0;
}

int ThreadFatalProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    constexpr int ScenarioArgument = 3;
    if (argc <= ScenarioArgument) {
        return 5;
    }

    AssetEnv env;
    if (!env.Ready()) {
        return 2;
    }

    return RunPreparedScenario(env, StringView(argv[ScenarioArgument]));
}

const bool ThreadProbeRegistered =
    rocks::test::RegisterProcessProbe(ThreadProbeMode, &ThreadFatalProbe);

// OnPrepared(준비 스레드) 안의 값을 돌려주지 않는 함수는 모두 "used from another thread" Fatal이다.
TEST(EditorAssetSource_ThreadPreparedCallsAreFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ThreadProbeRegistered);
    for (const char* scenario :
         {"prepared-status", "prepared-release", "prepared-destroy", "prepared-remove",
          "prepared-profile", "prepared-settings", "prepared-header", "prepared-root",
          "prepared-record", "prepared-delivered", "prepared-service"}) {
        CHECK(ProbeFails(ThreadProbeMode, scenario, OtherThreadFatal));
    }
}

} // namespace rocks::test::editor_asset_source_thread_death_tests_file
