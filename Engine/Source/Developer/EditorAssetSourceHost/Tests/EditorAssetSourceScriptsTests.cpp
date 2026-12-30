#include "EditorAssetSourceHostTestSupport.h"

#include "../../EditorAssetSource/Tests/EditorAssetSourceThreadSupport.h"
#include "../../ScriptLevelHooks/Tests/ScriptLevelHooksTestSupport.h"

#include <AssetRuntime/AssetPrepareService.h>
#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Object/TemporaryRegistryBinder.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

// 에디터 에셋 원천의 Sparks 프로그램 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절):
// 원천은 자기 TypeRegistry로 쿠킹하고, 준비 스레드의 처리기가 임시 Registry에 Sparks 객체를 만든다.
// 쿠킹 일을 넘길 때마다 프로그램 목록을 따라간다: 바뀐 프로그램, 없어진 목록, 읽을 수 없는 목록,
// 에셋 리터럴이 가리키는 에셋의 변화.
namespace rocks::test::editor_asset_source_scripts_tests_file {

using namespace rocks::editor_source_host_test;
using namespace rocks::test::script_level_hooks;
using asset_fixture::ScriptSoftTarget;
using rocks::test::script_world::Logs;

constexpr uint64 ProbeCookContextHigh = 0x4553505243ull;
// Probe를 만들지 못했다는 값이다.
constexpr int64 NoProbe = -1;
constexpr uint64 HostPackId = 7301;

// 호스트가 싣는 모듈(AssetTestFixtures)의 클래스를 잇는 Probe다. ReflectionTestFixtures는 기본값을
// 만들 수 없는 클래스를 일부러 담고 있어 쿠커가 싣지 못한다.
constexpr StringView SourceProgram = R"(class Probe : ScriptSoftTarget {
    @save var Score: int = 2;
}
)";

// 저장한 뒤의 프로그램이다(ProbeManifest를 같이 쓴다).
constexpr StringView ChangedProgram = R"(class Probe : ScriptSoftTarget {
    @save var Score: int = 7;
}
)";

// 링크가 저작 색인을 보는 프로그램이다.
constexpr StringView PackedProgram = R"(class Probe : ScriptSoftTarget {
    @save var Score: int = 5;
    var Pack: Soft<ScriptPack>? = Asset("/Game/P1");
}
)";

constexpr StringView PackedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000001b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Score", "id": "00000000000000000000000000001b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Pack", "id": "00000000000000000000000000001b14", "aliases": [], "retired": false }
] })json";

// 레벨·prefab 처리기처럼 임시 Registry를 묶어 Probe를 만들고 Score를 적은 뒤 기본 쿠킹을 하는
// 처리기다. salt는 설정 키에 들어가므로 올릴 때마다 다시 쿠킹한다(일이 없을 때 바꾼다).
class ProbeCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    void WriteSettingsKey(NuggetKeyWriter& writer, const AssetIndexEntry&) const noexcept override {
        writer.WriteU32(salt);
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        thread = platform::CurrentThreadId();
        types = &context.registry->Types();
        score = NoProbe;
        Allocator& allocator = *context.allocator;
        ObjectRegistry temporary(allocator, *types, {ProbeCookContextHigh, ++contexts});
        WorldBodyRegistryBinding binding("Probe", context.entry->id.value, "cooking");
        if (auto bound = binding.Bind(temporary); !bound) {
            (void)temporary.Shutdown(temporary.OwnerAccess());
            return bound;
        }

        {
            auto probe = temporary.NewObject<ScriptSoftTarget>(temporary.OwnerAccess(), ProbeType);
            FieldValue value(allocator);
            const PathStep step{ScoreId};
            if (probe && PathRead(temporary, temporary.OwnerAccess(), probe.Value().Handle(),
                                  PropertyPath{Span<const PathStep>(&step, 1)}, value)) {
                score = value.signedInteger;
            }
        }

        const auto closed = temporary.Shutdown(temporary.OwnerAccess());
        binding.Release(closed.IsOk());
        ++cooks;
        return CookProcessor::Cook(context);
    }

    uint32 salt = 0;
    // 마지막 쿠킹이 본 것이다(준비 스레드가 쓰고, 시험은 일이 끝난 뒤 읽는다).
    mutable int64 score = NoProbe;
    mutable uint64 thread = 0;
    mutable uint64 contexts = 0;
    mutable uint32 cooks = 0;
    mutable TypeRegistry* types = nullptr;
};

// fixture 등록 칸의 state다.
struct ScriptFixtureState {
    ProbeCookProcessor processor;
    const ScriptClassCookSource* classSource = nullptr;
    uint32 classSourceCalls = 0;
};

Result<void> RegisterProbeProcessor(void* state, CookProcessorTable& table) noexcept {
    return table.Register(TypeIdOf<TestAsset>(),
                          static_cast<ScriptFixtureState*>(state)->processor);
}

EditorSourceMaterialParts NoMaterialParts(void*) noexcept {
    return EditorSourceMaterialParts{};
}

void RecordScriptClasses(void* state, const ScriptClassCookSource* source) noexcept {
    auto& fixture = *static_cast<ScriptFixtureState*>(state);
    fixture.classSource = source;
    ++fixture.classSourceCalls;
}

// 준비 스레드로 쿠킹하는 호스트와 그 프로그램 한 벌이다. 소멸은 호스트 멈춤이 먼저다.
struct ScriptHostScene {
    ScriptHostScene(HookTypes& hookTypes, const char* tag, StringView program,
                    StringView manifest) noexcept
        : types(hookTypes), saved(hookTypes, tag, program, manifest), scene(hookTypes.env, tag),
          files(hookTypes.env.allocator, scene.source.project.files) {
        ModuleLoader& modules = test::ProcessModules();
        ready = saved.written && scene.ready && modules.Load("ScriptWorld").IsOk();
    }

    ~ScriptHostScene() {
        if (service != nullptr && preparer != nullptr) {
            service->DestroyPreparer(*preparer);
        }

        host.Stop();
    }

    EditorAssetSourceHostDesc Desc() noexcept {
        EditorAssetSourceHostDesc desc = scene.Desc();
        desc.files = &files;
        desc.cookProcessors.registerProcessors = &RegisterProbeProcessor;
        desc.cookProcessors.state = &fixture;
        desc.cookProcessors.materialParts = &NoMaterialParts;
        desc.cookProcessors.scriptClasses = &RecordScriptClasses;
        desc.scriptProgram = saved.ListPath();
        desc.plugins = &plugins;
        desc.prepareMode = EditorPrepareMode::Thread;
        return desc;
    }

    bool Start() noexcept {
        if (auto started = host.Start(Desc()); !started) {
            return FailWith("start", ErrorCodeName(started.Error()));
        }

        service = HostScene::Service();
        if (service == nullptr) {
            return FailWith("start", "service");
        }

        auto made = service->CreatePreparer();
        preparer = made ? made.Value() : nullptr;
        return preparer != nullptr;
    }

    // Leaf를 다시 쿠킹한다(salt를 올려 재사용하지 않는다). 준비가 끝나고 실패가 없으면 참이다.
    bool Cook() noexcept {
        ++fixture.processor.salt;
        const uint32 before = fixture.processor.cooks;
        auto begun = preparer->Begin(FixedId(LeafId), LoadPriority::Normal);
        if (!begun) {
            return FailWith("begin", ErrorCodeName(begun.Error()));
        }

        host.Tick();
        EditorAssetSourceTestAccess::WaitPrepared(*host.Source());
        host.Tick();
        const AssetPrepareStatus status = preparer->Status(begun.Value());
        preparer->Release(begun.Value());
        if (status.error != ErrorCode::None) {
            return FailWith("cook", ErrorCodeName(status.error));
        }

        return fixture.processor.cooks == before + 1 || FailWith("cook", "count");
    }

    // program을 컴파일해 같은 목록 자리에 저장한다.
    bool Save(StringView program, StringView manifest) noexcept {
        Compiled compiled(types.env.allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(types.schema.View(), program, "Main.spark", manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* const modules[] = {module};
        return saved.folder.WriteProgram(modules, {});
    }

    bool DeleteList() noexcept {
        const StringView path = saved.ListPath();
        return static_cast<bool>(
            platform::PhysicalFileSystem().Delete(path.Data(), path.ByteCount()));
    }

    bool Reindex() noexcept {
        return static_cast<bool>(
            scene.source.project.index.Rebuild(files, ProjectScene::ReadOptions()));
    }

    HookTypes& types;
    HookProgram saved;
    HostScene scene;
    asset_database_test::LockedFileSystem files;
    ScriptFixtureState fixture;
    // 플러그인을 켜지 않은 프로젝트다.
    ProjectPluginSet plugins;
    EditorAssetSourceHost host;
    AssetPrepareService* service = nullptr;
    AssetPackagePreparer* preparer = nullptr;
    bool ready = false;
};

// 원천의 TypeRegistry는 셸(에셋 세션)의 것이 아니다. 멈추면 등록기가 떨어져 뒤에 싣는 모듈이
// 사라진 TypeRegistry를 부르지 않고, 다시 시작할 수 있다.
TEST(EditorAssetSourceHost_OwnTypes) {
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptHostScene scripts(types, "source-own-types", SourceProgram, ProbeManifest);
    REQUIRE(scripts.ready);
    const uint32 shellTypes = types.env.types.Stats().registeredTypes;
    REQUIRE(scripts.Start());
    REQUIRE(scripts.Cook());
    REQUIRE(scripts.fixture.processor.types != nullptr);
    CHECK(scripts.fixture.processor.types != &types.env.types);
    // Sparks 클래스와 binder는 원천 쪽에만 있다.
    CHECK(types.env.types.Stats().registeredTypes == shellTypes);
    CHECK(types.env.types.GetTemporaryRegistryBinder() == nullptr);
    CHECK(!types.env.types.Acquire(ProbeType));
    {
        auto lease = scripts.fixture.processor.types->Acquire(ProbeType);
        REQUIRE(lease);
        CHECK(HasFlag(lease.Value().Schema().flags, TypeFlags::Script));
    }

    scripts.service->DestroyPreparer(*scripts.preparer);
    scripts.preparer = nullptr;
    scripts.host.Stop();
    CHECK(scripts.fixture.classSource == nullptr);
    CHECK(test::ProcessModules().Load("CurvesTestFixtures").IsOk());
    REQUIRE(scripts.Start());
    CHECK(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 2);
}

// 준비 스레드의 처리기가 Sparks 객체를 만든다. 저장한 프로그램은 다음 쿠킹에 들고, 그대로면 다시
// 세우지 않는다.
TEST(EditorAssetSourceHost_ScriptsFollowProgram) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptHostScene scripts(types, "source-scripts", SourceProgram, ProbeManifest);
    REQUIRE(scripts.ready);
    REQUIRE(scripts.Start());
    // 프로그램은 첫 일을 넘길 때 연다.
    CHECK(scripts.fixture.classSource == nullptr);
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 2);
    CHECK(scripts.fixture.processor.thread != platform::CurrentThreadId());
    const ScriptClassCookSource* const first = scripts.fixture.classSource;
    CHECK(first != nullptr);
    const uint32 calls = scripts.fixture.classSourceCalls;

    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 2);
    CHECK(scripts.fixture.classSource == first);
    CHECK(scripts.fixture.classSourceCalls == calls);

    REQUIRE(scripts.Save(ChangedProgram, ProbeManifest));
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 7);
    CHECK(scripts.fixture.classSource != nullptr);
    // 떼기와 걸기다.
    CHECK(scripts.fixture.classSourceCalls == calls + 2);
    CHECK(ErrorsAre(logs, 0));
}

// 목록이 없으면 프로그램 없이 쿠킹한다. 목록이 생기면 프로그램을 연다. 지우면 다시 없다. 읽을 수
// 없는 목록은 앞 프로그램으로 계속하고, 같은 내용은 한 번만 알린다.
TEST(EditorAssetSourceHost_ScriptsMissingAndBroken) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptHostScene scripts(types, "source-broken", SourceProgram, ProbeManifest);
    REQUIRE(scripts.ready);
    REQUIRE(scripts.DeleteList());
    REQUIRE(scripts.Start());
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == NoProbe);
    CHECK(scripts.fixture.classSource == nullptr);
    CHECK(logs.Warnings() == 0);

    REQUIRE(scripts.Save(SourceProgram, ProbeManifest));
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 2);

    REQUIRE(scripts.saved.folder.WriteList("{ broken"));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scripts.Cook());
        CHECK(scripts.fixture.processor.score == 2);
    }

    CHECK(logs.Contains("the source cooks with the previous program"));
    CHECK(logs.Warnings() == 1);

    // 다른 내용으로 고치면 연다.
    REQUIRE(scripts.Save(ChangedProgram, ProbeManifest));
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 7);

    REQUIRE(scripts.DeleteList());
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == NoProbe);
    CHECK(scripts.fixture.classSource == nullptr);
    CHECK(logs.Warnings() == 1);
}

// 에셋 리터럴은 원천이 읽는 색인으로 링크된다. 없는 에셋이면 원인 Error 하나이고 클래스가 없다.
// 셸이 그 에셋을 만들어 색인이 바뀌면 프로그램이 그대로여도 다음 쿠킹에 링크된다. 상관없는 색인
// 변화는 다시 세우지 않는다.
TEST(EditorAssetSourceHost_ScriptsAssetAnswers) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptHostScene scripts(types, "source-answers", PackedProgram, PackedManifest);
    REQUIRE(scripts.ready);
    REQUIRE(scripts.Start());
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == NoProbe);
    CHECK(logs.Contains("no asset has the path '/Game/P1'"));
    CHECK(ErrorsAre(logs, 1));

    REQUIRE(scripts.scene.source.AddAsset<asset_fixture::ScriptPack>("Content/P1.rasset",
                                                                     HostPackId, {}));
    REQUIRE(scripts.Reindex());
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 5);
    const uint32 calls = scripts.fixture.classSourceCalls;

    REQUIRE(scripts.Reindex());
    REQUIRE(scripts.Cook());
    CHECK(scripts.fixture.processor.score == 5);
    CHECK(scripts.fixture.classSourceCalls == calls);
    CHECK(ErrorsAre(logs, 1));
}

// 프로그램을 주었는데 fixture 등록이 클래스 공급을 받지 않으면 Start가 거절한다(Sparks 클래스의
// 에셋과 키가 조용히 빠진다). 프로그램이 없으면 받는다.
TEST(EditorAssetSourceHost_ScriptsNeedClassSink) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    ScriptHostScene scripts(types, "source-sink", SourceProgram, ProbeManifest);
    REQUIRE(scripts.ready);
    EditorAssetSourceHostDesc desc = scripts.Desc();
    desc.cookProcessors.scriptClasses = nullptr;
    const auto refused = scripts.host.Start(desc);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("the cook processor setup takes no script classes"));
    CHECK(!scripts.host.IsRunning());

    desc = scripts.Desc();
    desc.plugins = nullptr;
    const auto listless = scripts.host.Start(desc);
    CHECK(!listless && listless.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("has a Sparks program but no plugin list"));
    CHECK(!scripts.host.IsRunning());

    desc.scriptProgram = StringView();
    REQUIRE(scripts.host.Start(desc));
    CHECK(scripts.fixture.classSourceCalls == 0);
}

} // namespace rocks::test::editor_asset_source_scripts_tests_file
