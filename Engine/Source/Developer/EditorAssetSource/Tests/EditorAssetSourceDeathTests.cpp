#include "EditorAssetSourceThreadSupport.h"

#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <EditorAssetSource/EditorAssetSourceService.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <string.h>

// 에디터 원천 계약 위반 죽음 시험이다(Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부" — AS5d2a):
// 모르는 handle(범위 밖·놓음·세대 다름·다른 client — Status·Release), handle이 남은 client 파괴,
// 다른 원천의 client 파괴, client가 남은 원천 파괴, 다른 스레드의
// Status·Release·DestroyClient·접근자, listener 계약(22.4.1 AS5e1 — 모르는 토큰·Initialize 전·다른
// 스레드의 RemoveListener, listener가 남은 원천 파괴, listener 안 Release·DestroyClient·
// RemoveListener), 서비스 계약(22.4.1 AS5e2 — Initialize 전 원천, 내주지 않은 준비자 놓기, 준비자가
// 남은 서비스 파괴), Thread 방식에서 일이 있는 동안 Record 읽기(22.4.2 9 AS5f3b). 자식 프로세스
// probe가 Fatal로 끝나고 stderr에 그 문구가 있는지 본다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::test::editor_asset_source_death_tests_file {

using namespace rocks::editor_source_test;

constexpr const char* UnknownHandle = "EditorAssetSourceClient got an unknown prepare handle";
constexpr const char* HandlesRemain = "prepare handles remain";
constexpr const char* ForeignClient = "does not belong to this EditorAssetSource";
constexpr const char* ClientsRemain = "EditorAssetSource destroyed while 1 clients remain";
constexpr const char* OtherThread = "EditorAssetSource used from another thread";
constexpr const char* UnknownToken = "EditorAssetSource got an unknown listener token";
constexpr const char* BeforeInitialize = "EditorAssetSource used before Initialize";
constexpr const char* ListenersRemain = "EditorAssetSource destroyed while 1 listeners remain";
constexpr const char* FromListener = "EditorAssetSource called from a listener";
constexpr const char* ForeignPreparer =
    "AssetPackagePreparer was not created by this EditorAssetSourceService";
constexpr const char* PreparersRemain =
    "EditorAssetSourceService destroyed while 1 preparers remain";
constexpr const char* RecordWhilePreparing = "EditorAssetSource record read while preparing";
constexpr StringView ListenerPrefix = "listener-";
constexpr StringView ServicePrefix = "service-";
// 모르는 토큰을 만들 때 칸 번호에 더하는 값이다.
constexpr uint32 TokenSlotOffset = 7;

// 다른 스레드에서 부를 일이다.
struct OffThreadCall {
    EditorAssetSource* source = nullptr;
    EditorAssetSourceClient* client = nullptr;
    AssetPrepareHandle handle{};
    EditorAssetSourceListenerToken token{};
    StringView scenario{};
};

void RunOffThread(void* context) noexcept {
    auto& call = *static_cast<OffThreadCall*>(context);
    if (call.scenario == StringView("thread-status")) {
        (void)call.client->Status(call.handle);
    } else if (call.scenario == StringView("thread-release")) {
        call.client->Release(call.handle);
    } else if (call.scenario == StringView("thread-destroy")) {
        call.source->DestroyClient(*call.client);
    } else if (call.scenario == StringView("listener-remove-thread")) {
        call.source->RemoveListener(call.token);
    } else {
        (void)call.source->Profile();
    }
}

// Initialize한 원천을 다른 스레드에서 파괴한다.
int DestroySourceOffThread(SourceScene& scene) noexcept {
    auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
    if (!made || !made.Value()->Initialize(scene.Config())) {
        return 4;
    }

    platform::Thread thread;
    if (thread.Start(
            [](void* context) noexcept {
                static_cast<UniquePtr<EditorAssetSource>*>(context)->Reset();
            },
            &made.Value()) != platform::ThreadStatus::Success) {
        return 4;
    }

    (void)thread.Join();
    return 0;
}

// listener 안에서 계약을 어긴다(OnPrepared — Tick 안).
// listener-in-*은 OnPrepared(Tick 안), listener-changed-*는 OnEntriesChanged(Pump 안)다.
class FatalListener final : public EditorAssetSourceListener {
public:
    void OnPrepared(const CookArtifactRequest&) noexcept override {
        Violate("listener-in-release", "listener-in-destroy", "listener-in-remove");
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
        Violate("listener-changed-release", "listener-changed-destroy", "listener-changed-remove");
    }

    void Violate(StringView release, StringView destroy, StringView remove) noexcept {
        if (scenario == release) {
            client->Release(handle);
        } else if (scenario == destroy) {
            source->DestroyClient(*client);
        } else if (scenario == remove) {
            source->RemoveListener(token);
        }
    }

    EditorAssetSource* source = nullptr;
    EditorAssetSourceClient* client = nullptr;
    AssetPrepareHandle handle{};
    EditorAssetSourceListenerToken token{};
    StringView scenario{};
};

// listener 시나리오다. 돌아오면 검출이 빠졌다는 뜻이다(listener-source는 6 — 원천 파괴 때 Fatal).
int RunListenerScenario(SourceScene& scene, StringView scenario) noexcept {
    if (scenario == StringView("listener-remove-uninitialized")) {
        EditorAssetSource idle;
        idle.RemoveListener(EditorAssetSourceListenerToken{0, 1});
        return 0;
    }

    EditorAssetSource source;
    if (!source.Initialize(scene.Config())) {
        return 4;
    }

    FatalListener listener;
    listener.source = &source;
    listener.scenario = scenario;
    auto added = source.AddListener(listener);
    if (!added) {
        return 4;
    }

    const EditorAssetSourceListenerToken token = added.Value();
    listener.token = token;
    if (scenario == StringView("listener-remove-empty")) {
        source.RemoveListener(EditorAssetSourceListenerToken{});
    } else if (scenario == StringView("listener-remove-range")) {
        source.RemoveListener(
            EditorAssetSourceListenerToken{token.slot + TokenSlotOffset, token.generation});
    } else if (scenario == StringView("listener-remove-stale")) {
        source.RemoveListener(token);
        source.RemoveListener(token);
    } else if (scenario == StringView("listener-remove-thread")) {
        OffThreadCall call;
        call.source = &source;
        call.token = token;
        call.scenario = scenario;
        platform::Thread thread;
        if (thread.Start(&RunOffThread, &call) != platform::ThreadStatus::Success) {
            return 4;
        }

        (void)thread.Join();
    } else if (scenario == StringView("listener-source")) {
        return 6;
    } else {
        auto client = source.CreateClient();
        if (!client) {
            return 4;
        }

        auto begun = client.Value()->Begin(FixedId(LeafId), LoadPriority::Normal);
        if (!begun) {
            return 4;
        }

        listener.client = client.Value();
        listener.handle = begun.Value();
        (void)source.Tick();
        TestSink sink(scene.env.allocator);
        (void)client.Value()->Pump(sink, AssetPrepareWork::Deliver);
    }

    return 0;
}

// 서비스 시나리오다. 돌아오면 검출이 빠졌다는 뜻이다(service-remain은 6 — 서비스 파괴 때 Fatal).
int RunServiceScenario(SourceScene& scene, StringView scenario) noexcept {
    if (scenario == StringView("service-uninitialized")) {
        EditorAssetSource idle;
        EditorAssetSourceService service(idle);
        return 0;
    }

    EditorAssetSource source;
    if (!source.Initialize(scene.Config())) {
        return 4;
    }

    EditorAssetSourceService service(source);
    if (scenario == StringView("service-foreign")) {
        // 원천에서 바로 만든 client는 이 서비스가 내준 것이 아니다.
        auto client = source.CreateClient();
        if (!client) {
            return 4;
        }

        service.DestroyPreparer(*client.Value());
    } else if (scenario == StringView("service-other")) {
        EditorAssetSourceService other(source);
        auto preparer = other.CreatePreparer();
        if (!preparer) {
            return 4;
        }

        service.DestroyPreparer(*preparer.Value());
    } else if (scenario == StringView("service-twice")) {
        auto preparer = service.CreatePreparer();
        if (!preparer) {
            return 4;
        }

        service.DestroyPreparer(*preparer.Value());
        service.DestroyPreparer(*preparer.Value());
    } else if (scenario == StringView("service-remain")) {
        if (!service.CreatePreparer()) {
            return 4;
        }

        return 6;
    } else if (scenario == StringView("service-thread")) {
        // 진단 접근자도 원천 스레드 규칙을 따른다.
        platform::Thread thread;
        if (thread.Start(
                [](void* context) noexcept {
                    (void)static_cast<EditorAssetSourceService*>(context)->LivePreparers();
                },
                &service) != platform::ThreadStatus::Success) {
            return 4;
        }

        (void)thread.Join();
    }

    return 0;
}

// Thread 방식에서 준비 스레드가 gate에 멈춘 동안 Record를 읽는다(Fatal로 끝난다). 돌아오면 검출이
// 빠졌으므로 gate를 풀고 정리한 뒤 0이다.
int ReadRecordWhilePreparing(AssetEnv& env) noexcept {
    ThreadScene thread(env, "source-death-thread");
    if (!thread.scene.ready) {
        return 3;
    }

    PrepareGate gate;
    thread.processor.Arm(1, &gate);
    EditorAssetSource source;
    PrepareGateGuard openGate(gate);
    if (!source.Initialize(thread.Config())) {
        return 4;
    }

    auto made = source.CreateClient();
    if (!made) {
        return 4;
    }

    EditorAssetSourceClient& client = *made.Value();
    auto begun = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    if (!begun || !source.Tick() || gate.entered.Wait() != platform::WaitResult::Signaled) {
        gate.release.Signal();
        return 4;
    }

    (void)source.Record();
    gate.release.Signal();
    client.Release(begun.Value());
    source.DestroyClient(client);
    return 0;
}

// 시나리오를 원천 하나·client 둘로 돈다. 돌아오면 검출이 빠졌다는 뜻이다.
int RunScenario(SourceScene& scene, StringView scenario) noexcept {
    if (scenario == StringView("thread-source")) {
        return DestroySourceOffThread(scene);
    }

    if (scenario.ByteCount() > ServicePrefix.ByteCount() &&
        memcmp(scenario.Data(), ServicePrefix.Data(), ServicePrefix.ByteCount()) == 0) {
        return RunServiceScenario(scene, scenario);
    }

    if (scenario.ByteCount() > ListenerPrefix.ByteCount() &&
        memcmp(scenario.Data(), ListenerPrefix.Data(), ListenerPrefix.ByteCount()) == 0) {
        return RunListenerScenario(scene, scenario);
    }

    EditorAssetSource source;
    if (!source.Initialize(scene.Config())) {
        return 4;
    }

    auto first = source.CreateClient();
    auto second = source.CreateClient();
    if (!first || !second) {
        return 4;
    }

    EditorAssetSourceClient& one = *first.Value();
    EditorAssetSourceClient& two = *second.Value();
    auto begun = one.Begin(FixedId(LeafId), LoadPriority::Normal);
    if (!begun) {
        return 4;
    }

    const AssetPrepareHandle handle = begun.Value();
    if (scenario == StringView("status-range")) {
        (void)one.Status(AssetPrepareHandle{handle.index + 7, handle.generation});
    } else if (scenario == StringView("status-released")) {
        one.Release(handle);
        (void)one.Status(handle);
    } else if (scenario == StringView("status-generation")) {
        (void)one.Status(AssetPrepareHandle{handle.index, handle.generation + 1});
    } else if (scenario == StringView("status-client")) {
        (void)two.Status(handle);
    } else if (scenario == StringView("release-range")) {
        one.Release(AssetPrepareHandle{handle.index + 7, handle.generation});
    } else if (scenario == StringView("release-client")) {
        two.Release(handle);
    } else if (scenario == StringView("release-twice")) {
        one.Release(handle);
        one.Release(handle);
    } else if (scenario == StringView("destroy-handles")) {
        source.DestroyClient(one);
    } else if (scenario == StringView("destroy-foreign")) {
        EditorAssetSource other;
        other.DestroyClient(two);
    } else if (scenario == StringView("destroy-twice")) {
        source.DestroyClient(two);
        source.DestroyClient(two);
    } else if (scenario == StringView("source-clients")) {
        one.Release(handle);
        source.DestroyClient(one);
        // two가 남은 채 source가 파괴된다.
        return 6;
    } else {
        OffThreadCall call;
        call.source = &source;
        call.client = &two;
        call.scenario = scenario;
        if (scenario != StringView("thread-destroy")) {
            call.client = &one;
            call.handle = handle;
        }

        platform::Thread thread;
        if (thread.Start(&RunOffThread, &call) != platform::ThreadStatus::Success) {
            return 4;
        }

        (void)thread.Join();
    }

    return 0;
}

int SourceFatalProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    constexpr int ScenarioArgument = 3;
    if (argc <= ScenarioArgument) {
        return 5;
    }

    AssetEnv env;
    if (!env.Ready()) {
        return 2;
    }

    // Thread 장면은 자기 원천 장면을 만든다(같은 env에 장면 둘을 만들지 않는다).
    if (StringView(argv[ScenarioArgument]) == StringView("thread-record")) {
        return ReadRecordWhilePreparing(env);
    }

    SourceScene scene(env, "source-death");
    if (!scene.ready) {
        return 3;
    }

    // source-clients·listener-source·service-remain은 파괴 때 Fatal이다(돌아오면 0 — 검출 빠짐).
    const int result = RunScenario(scene, StringView(argv[ScenarioArgument]));
    return result == 6 ? 0 : result;
}

const bool SourceProbeRegistered =
    rocks::test::RegisterProcessProbe("editor-asset-source", &SourceFatalProbe);

bool SourceProbeFails(const char* scenario, const char* message) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return false;
    }

    const platform::ProcessArgument arguments[] = {
        {"--process-probe", 15}, {"editor-asset-source", 19}, {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 3;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    static char error[4096];
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return false;
    }

    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    const bool abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return abnormal && strstr(error, message) != nullptr;
}

// 모르는 handle은 Status·Release 모두 Fatal이다(범위 밖·놓은 칸·세대 다름·다른 client·두 번 놓기).
TEST(EditorAssetSource_UnknownHandleIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(SourceProbeRegistered);
    for (const char* scenario :
         {"status-range", "status-released", "status-generation", "status-client", "release-range",
          "release-client", "release-twice"}) {
        CHECK(SourceProbeFails(scenario, UnknownHandle));
    }
}

// 수명 위반은 Fatal이다: handle이 남은 client 파괴, 다른 원천·이미 파괴한 client 파괴, client가
// 남은 원천 파괴.
TEST(EditorAssetSource_LifetimeViolationIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(SourceProbeRegistered);
    CHECK(SourceProbeFails("destroy-handles", HandlesRemain));
    CHECK(SourceProbeFails("destroy-foreign", ForeignClient));
    CHECK(SourceProbeFails("destroy-twice", ForeignClient));
    CHECK(SourceProbeFails("source-clients", ClientsRemain));
}

// 값을 돌려주지 않는 함수·접근자·Initialize한 원천의 파괴를 다른 스레드에서 하면 Fatal이다.
TEST(EditorAssetSource_OtherThreadIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(SourceProbeRegistered);
    for (const char* scenario : {"thread-status", "thread-release", "thread-destroy",
                                 "thread-accessor", "thread-source"}) {
        CHECK(SourceProbeFails(scenario, OtherThread));
    }
}

// listener 계약 위반은 Fatal이다: 모르는 토큰(빈 값·범위 밖·지난 세대), Initialize 전·다른 스레드의
// RemoveListener, listener가 남은 원천 파괴, listener 안(OnPrepared·OnEntriesChanged)
// Release·DestroyClient·RemoveListener.
TEST(EditorAssetSource_ListenerViolationIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(SourceProbeRegistered);
    for (const char* scenario :
         {"listener-remove-empty", "listener-remove-range", "listener-remove-stale"}) {
        CHECK(SourceProbeFails(scenario, UnknownToken));
    }

    CHECK(SourceProbeFails("listener-remove-uninitialized", BeforeInitialize));
    CHECK(SourceProbeFails("listener-remove-thread", OtherThread));
    CHECK(SourceProbeFails("listener-source", ListenersRemain));
    for (const char* scenario :
         {"listener-in-release", "listener-in-destroy", "listener-in-remove",
          "listener-changed-release", "listener-changed-destroy", "listener-changed-remove"}) {
        CHECK(SourceProbeFails(scenario, FromListener));
    }
}

// 서비스 계약 위반은 Fatal이다(22.4.1 AS5e2): Initialize 전 원천으로 만들기, 내주지 않은 준비자
// (원천에서 바로 만든 client·다른 서비스가 내준 것·이미 놓은 것) 놓기, 준비자가 남은 서비스 파괴,
// 다른 스레드에서 LivePreparers.
TEST(EditorAssetSource_ServiceViolationIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(SourceProbeRegistered);
    CHECK(SourceProbeFails("service-uninitialized", BeforeInitialize));
    for (const char* scenario : {"service-foreign", "service-other", "service-twice"}) {
        CHECK(SourceProbeFails(scenario, ForeignPreparer));
    }

    CHECK(SourceProbeFails("service-remain", PreparersRemain));
    CHECK(SourceProbeFails("service-thread", OtherThread));
}

// Thread 방식에서 일이 있는 동안 Record를 읽으면 Fatal이다(준비 스레드가 기록을 쓴다).
TEST(EditorAssetSource_ThreadRecordWhilePreparingIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(SourceProbeRegistered);
    CHECK(SourceProbeFails("thread-record", RecordWhilePreparing));
}

} // namespace rocks::test::editor_asset_source_death_tests_file
