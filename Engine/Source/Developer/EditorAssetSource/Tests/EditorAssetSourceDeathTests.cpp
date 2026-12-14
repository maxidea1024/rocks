#include "EditorAssetSourceTestSupport.h"

#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <initializer_list>
#include <string.h>

// 에디터 원천 계약 위반 죽음 시험이다(Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부" — AS5d2a):
// 모르는 handle(범위 밖·놓음·세대 다름·다른 client — Status·Release), handle이 남은 client 파괴,
// 다른 원천의 client 파괴, client가 남은 원천 파괴, 다른 스레드의
// Status·Release·DestroyClient·접근자. 자식 프로세스 probe가 Fatal로 끝나고 stderr에 그 문구가
// 있는지 본다.
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace editor_asset_source_death_tests_file {

using namespace rocks::editor_source_test;

constexpr const char* UnknownHandle = "EditorAssetSourceClient got an unknown prepare handle";
constexpr const char* HandlesRemain = "prepare handles remain";
constexpr const char* ForeignClient = "does not belong to this EditorAssetSource";
constexpr const char* ClientsRemain = "EditorAssetSource destroyed while 1 clients remain";
constexpr const char* OtherThread = "EditorAssetSource used from another thread";

// 다른 스레드에서 부를 일이다.
struct OffThreadCall {
    EditorAssetSource* source = nullptr;
    EditorAssetSourceClient* client = nullptr;
    AssetPrepareHandle handle{};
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

// 시나리오를 원천 하나·client 둘로 돈다. 돌아오면 검출이 빠졌다는 뜻이다.
int RunScenario(SourceScene& scene, StringView scenario) noexcept {
    if (scenario == StringView("thread-source")) {
        return DestroySourceOffThread(scene);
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

    SourceScene scene(env, "source-death");
    if (!scene.ready) {
        return 3;
    }

    // source-clients는 원천 파괴 때 Fatal이다(돌아오면 0 — 검출 빠짐).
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

} // namespace editor_asset_source_death_tests_file

using namespace editor_asset_source_death_tests_file;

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
