#include <AssetRuntime/CookedManifest.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/SignalBus/SignalBusSound.generated.h>
#include <AudioAssets/SignalBus/SignalBusSound.h>
#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/App/ProcessCommandLine.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAssets/Tests/EngineAssetsTestSupport.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SparksTools/SparksCommand.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <stdio.h>

// 언어 문서의 예제와 엔진 멤버 확인용 스크립트(EngineExamples)를 빌드가 만든 엔진 schema로 컴파일해
// 실제 Engine에서 돌린다(Docs/Design/ScriptRuntime/53-EI12.ko.md 53.3절 a-D6·53.5절): 손으로 쓴
// 시험 schema가 가리던 빠진 선언, host 선언 파일과 C++ 정의의 어긋남을 찾는다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_engine_example_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
constexpr StringView ExamplesFolder = "Source/Runtime/ScriptGame/Tests/EngineExamples";

// EngineExamples/Game/Game.rocksids.json의 ID다.
constexpr TypeId MemberProbeType{0x2f858152754446c8ull, 0x9c521ef531b6a73cull};
constexpr Guid ProbeStepsId{0x653f7e28a55e4cbcull, 0x88b05e3daf7862e9ull};
constexpr Guid ProbeFailuresId{0xf43e8eaa0ba74284ull, 0x989e51965934de46ull};
constexpr TypeId SwingDoorType{0xf1d1169c68064f51ull, 0xbb2198a1249a34b4ull};
constexpr Guid DoorOpenedId{0x54e402cbee2e4064ull, 0x82e2d74d6dfe4d1full};
constexpr Guid DoorYawId{0x074b8268c98f42beull, 0xa0507c5ef6ec7f0full};

// 컴파일러 명령의 출력을 모은다(실패 때 그대로 보인다).
class CollectedOutput final : public sparks::tools::CommandOutput {
public:
    explicit CollectedOutput(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> WriteOutput(StringView more) noexcept override {
        text.Append(more);
        return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                : Result<void>::Success();
    }

    Result<void> WriteError(StringView more) noexcept override {
        return WriteOutput(more);
    }

    StringBuilder<1024> text;
};

// 예제 폴더와 이 실행 파일을 만든 빌드의 binding schema 폴더(`<실행 파일 폴더>/../Metadata`)다.
struct ExamplePaths {
    ExamplePaths() noexcept
        : sources(allocator), schemas(allocator), tags(allocator), actions(allocator) {
        char engine[4096];
        auto found = FindEngineDirectory(Span<char>(engine));
        if (!found || !ProcessCommandLine::IsCaptured()) {
            return;
        }

        const StringView root(engine, found.Value());
        auto executable = Path::Parent(ProcessCommandLine::Get().ExecutablePath());
        ready = executable && Join(root, ExamplesFolder, sources) &&
                Join(executable.Value(), "../Metadata", schemas) &&
                Join(sources.View(), "Config/Tags", tags) &&
                Join(sources.View(), "Config/InputActions", actions);
    }

    bool Join(StringView folder, StringView name, String& out) noexcept {
        auto joined = Path::Join(allocator, folder, name);
        if (!joined) {
            return false;
        }

        out = Move(joined.Value());
        return true;
    }

    SystemAllocator allocator;
    String sources;
    String schemas;
    String tags;
    String actions;
    bool ready = false;
};

// 예제 패키지를 folder의 프로그램으로 빌드한다. 진단이 있으면 그 글을 보이고 거짓이다.
bool BuildExamples(const ExamplePaths& paths, const test::script_game::ProgramFolderFiles& folder,
                   Allocator& allocator) noexcept {
    CollectedOutput output(allocator);
    const StringView arguments[] = {"build",
                                    "--schema",
                                    paths.schemas.View(),
                                    "--out",
                                    StringView(folder.root, folder.rootBytes),
                                    "--program",
                                    folder.listPath.View(),
                                    paths.sources.View()};
    const int32 code =
        sparks::tools::RunCommand(allocator, platform::PhysicalFileSystem(), arguments, output);
    return code == sparks::tools::ExitSuccess ? true : FailWith("build", output.text.View());
}

ObjectHandle spawnedProbe;
ObjectHandle spawnedDoor;

Result<void> SpawnExamples(World& world, PreparedLevel*, void*) noexcept {
    auto probe = world.SpawnActor(MemberProbeType);
    if (!probe) {
        return Result<void>::Failure(probe.Error());
    }

    auto door = world.SpawnActor(SwingDoorType);
    if (!door) {
        return Result<void>::Failure(door.Error());
    }

    spawnedProbe = probe.Value();
    spawnedDoor = door.Value();
    return Result<void>::Success();
}

const WorldSubsystemType ExampleWorldSubsystems[] = {ScriptWorldSubsystem::Type()};
// 예제가 리터럴로 쓰는 에셋의 쿠킹 장면이다. 게임은 이 폴더에서 에셋을 찾는다.
struct ExampleContent {
    static constexpr uint64 DoorOpenSound = 4;

    explicit ExampleContent(const char* tag) noexcept : disk(tag), sound(env.allocator) {
        ready = Write();
    }

    bool Write() noexcept {
        if (!env.Ready() || !RegisterAudioAssetsTypes(env.modules)) {
            return FailWith("content", "audio asset types");
        }

        ObjectRegistry& source = *env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        auto package =
            NewPackage(source, access, asset_test::FixedId(DoorOpenSound), PackageKind::Cooked);
        if (!package ||
            asset_test::Make<SignalBusSound>(source, GeneratedType<SignalBusSound>::Id(),
                                             package.Value().Handle(), "")
                .IsNull()) {
            return FailWith("content", "sound package");
        }

        sound = asset_test::Write(env.allocator, source, package.Value().Handle(),
                                  asset_test::CookedOptions());
        disk.scene.Add(DoorOpenSound).cookedPackage = sound.View();
        if (sound.IsEmpty() || !disk.Write(false)) {
            return FailWith("content", "cooked files");
        }

        Array<uint8> manifest(env.allocator);
        return (disk.scene.EntryOf(DoorOpenSound).pathHint.TryAssign("/Game/Audio/DoorOpen") &&
                WriteCookedManifest(env.allocator, disk.scene.manifest, manifest) &&
                disk.WriteManifestBytes(manifest.View())) ||
               FailWith("content", "manifest");
    }

    engine_assets_test::DiskScene disk;
    asset_test::AssetEnv env;
    Array<uint8> sound;
    bool ready = false;
};

// 예제 프로그램을 읽는 Engine·GameInstance 한 벌이다.
struct ExampleGame {
    ExampleGame(const ExamplePaths& paths, StringView programFile, const char* tag) noexcept
        : content(tag) {
        spawnedProbe = ObjectHandle();
        spawnedDoor = ObjectHandle();
        tagFolder = paths.tags.View();
        actionFolder = paths.actions.View();
        game.worldSubsystems = ExampleWorldSubsystems;
        game.timeStep = {Frame, 0.25, 8};
        game.defaultMap.name = "Examples";
        game.defaultMap.populate = &SpawnExamples;
        game.actionNameDirectories = Span<const StringView>(&actionFolder, 1);
        engineConfig.modules = &rocks::test::ProcessModules();
        engineConfig.registerModuleTypes = &engine_assets_test::RegisterFixtureTypes;
        engineConfig.subsystems = subsystems;
        engineConfig.fixedFrameDeltaSeconds = Frame;
        engineConfig.tagDirectories = Span<const StringView>(&tagFolder, 1);
        auto made = UniquePtr<engine_assets_test::AssetConfigFixture>::TryMake(
            allocator, rocks::test::config::DevelopmentRules());
        if (made) {
            settings = Move(made.Value());
            rocks::config::ConfigContext& context = settings->Context();
            const auto assign = [&context](StringView name, StringView value) noexcept {
                return context
                    .AddAssignment(rocks::config::ConfigLayer::Session, "test", name, value)
                    .IsOk();
            };
            configured = content.ready && RegisterScriptGameSettings(context).IsOk() &&
                         RegisterEngineAssetsSettings(context).IsOk() &&
                         assign("asset.cooked_root", content.disk.Root()) &&
                         assign("asset.runtime_profile", "Windows") &&
                         assign("script.program_file", programFile) && context.Sync().IsOk() &&
                         context.CompleteStartup().IsOk();
            engineConfig.settings = &context;
        }
    }

    ~ExampleGame() {
        if (started) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    bool Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return FailWith("start", "allocation");
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        engineConfig.client = client.Get();
        auto initialized = engine->Initialize(engineConfig);
        started = initialized.IsOk();
        return started ? true : FailWith("start", ErrorCodeName(initialized.Error()));
    }

    ScriptSession& Session() noexcept {
        return engine->GetSubsystem<ScriptGameSubsystem>()->Session();
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            if (!engine->RunFrame()) {
                return FailWith("frame", "RunFrame");
            }
        }

        return true;
    }

    // object의 필드 id를 읽는다.
    bool Read(ObjectHandle object, Guid id, FieldValue& out) noexcept {
        World* world = Session().BoundWorld();
        if (world == nullptr) {
            return FailWith("read", "no current World");
        }

        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, out);
        return read ? true : FailWith("read", ErrorCodeName(read.Error()));
    }

    SystemAllocator allocator;
    ExampleContent content;
    const EngineSubsystemType subsystems[2] = {EngineAssetsSubsystemType(),
                                               ScriptGameSubsystem::Type()};
    StringView tagFolder;
    StringView actionFolder;
    UniquePtr<engine_assets_test::AssetConfigFixture> settings;
    GameInstanceConfig game;
    EngineConfig engineConfig;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    bool configured = false;
    bool started = false;
};

// id의 32자 소문자 hex가 schemas 폴더의 선언 파일(`*.sparkbind.json5`) 가운데 하나에 있는지다.
bool IsDeclared(Guid id, Span<const String> declarations) noexcept {
    char text[33];
    snprintf(text, sizeof(text), "%016llx%016llx", static_cast<unsigned long long>(id.high),
             static_cast<unsigned long long>(id.low));
    for (const String& file : declarations) {
        if (file.View().Contains(StringView(text, 32), StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

} // namespace

// 예제 전체가 빌드의 schema로 진단 없이 컴파일되고, 실제 bridge를 모두 넣은 session에 링크되고,
// 게임 World에서 돈다. 멤버 확인 스크립트는 틀린 검사마다 Error 로그를 남긴다.
TEST(ScriptEngineExamples_CompileLinkAndRun) {
    ExamplePaths paths;
    REQUIRE(paths.ready);
    test::script_game::ProgramFolderFiles folder("engine-examples", "run");
    REQUIRE(folder.made);
    REQUIRE(BuildExamples(paths, folder, paths.allocator));

    Logs logs;
    ExampleGame harness(paths, folder.listPath.View(), "examples-run");
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    REQUIRE(harness.Frames(3));

    FieldValue failures(harness.allocator);
    REQUIRE(harness.Read(spawnedProbe, ProbeFailuresId, failures));
    CHECK(failures.signedInteger == 0);
    FieldValue steps(harness.allocator);
    REQUIRE(harness.Read(spawnedProbe, ProbeStepsId, steps));
    CHECK(steps.signedInteger > 0);
    // 세 프레임이면 문이 도는 중이다.
    FieldValue turning(harness.allocator);
    REQUIRE(harness.Read(spawnedDoor, DoorYawId, turning));
    CHECK(turning.float64 > 1.0 && turning.float64 < 89.0);

    // 문은 0.1초(여섯 프레임)를 기다린 뒤 다 열린다.
    REQUIRE(harness.Frames(12));
    FieldValue opened(harness.allocator);
    REQUIRE(harness.Read(spawnedDoor, DoorOpenedId, opened));
    CHECK(opened.signedInteger == 1);
    FieldValue yaw(harness.allocator);
    REQUIRE(harness.Read(spawnedDoor, DoorYawId, yaw));
    CHECK(yaw.float64 > 89.999 && yaw.float64 < 90.001);
    CHECK(logs.Errors() == 0);
}

// C++가 정의한 host 함수·이벤트는 모두 선언 파일에 있다(선언을 빠뜨리면 스크립트가 쓸 수 없다).
// 거꾸로 선언한 것이 C++에 없거나 모양이 다르면 위 시험의 EveryHostMember가 링크되지 않는다.
TEST(ScriptEngineExamples_HostDefinitionsAreDeclared) {
    ExamplePaths paths;
    REQUIRE(paths.ready);
    Array<String> declarations(paths.allocator);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    for (const StringView module :
         {StringView("ScriptRuntime"), StringView("ScriptWorld"), StringView("ScriptPrefab"),
          StringView("ScriptAudio"), StringView("ScriptRendering"), StringView("ScriptInput"),
          StringView("ScriptStreaming"), StringView("ScriptTerrain")}) {
        StringBuilder<512> path(paths.allocator);
        path.AppendFormat("{}/{}.sparkbind.json5", paths.schemas.View(), module);
        platform::File file;
        REQUIRE(file.Open(files, path.View().Data(), path.View().ByteCount(),
                          platform::FileOpenMode::ReadExisting));
        uint64 size = 0;
        Array<uint8> bytes(paths.allocator);
        REQUIRE(file.Size(size));
        REQUIRE(bytes.TryResize(static_cast<usize>(size)));
        REQUIRE(file.ReadExact(bytes.Data(), bytes.Size()).status);
        REQUIRE(file.Close());
        String text(paths.allocator);
        REQUIRE(
            text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        REQUIRE(declarations.TryPushBack(Move(text)));
    }

    // `Error`의 case는 VmScriptError의 값 순서다. 어긋나면 스크립트가 다른 오류를 본다.
    const StringView errors = declarations[0].View();
    usize from = errors.Find("cases:", StringComparison::CaseSensitive);
    REQUIRE(from != StringView::NotFound);
    for (uint64 value = 0; value <= static_cast<uint64>(sparks::VmScriptError::Failed); ++value) {
        const usize open = errors.Find("\"", StringComparison::CaseSensitive,
                                       StringSearchDirection::FromStart, from);
        REQUIRE(open != StringView::NotFound);
        const usize close = errors.Find("\"", StringComparison::CaseSensitive,
                                        StringSearchDirection::FromStart, open + 1);
        REQUIRE(close != StringView::NotFound);
        CHECK(errors.SliceBytes(open + 1, close - open - 1) ==
              sparks::VmScriptErrorName(static_cast<sparks::VmScriptError>(value)));
        from = close + 1;
    }

    const usize more =
        errors.Find("\"", StringComparison::CaseSensitive, StringSearchDirection::FromStart, from);
    CHECK(more == StringView::NotFound ||
          more > errors.Find("]", StringComparison::CaseSensitive, StringSearchDirection::FromStart,
                             from));

    test::script_game::ProgramFolderFiles folder("engine-examples", "declared");
    REQUIRE(folder.made);
    REQUIRE(BuildExamples(paths, folder, paths.allocator));
    ExampleGame harness(paths, folder.listPath.View(), "examples-declared");
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptRuntime* runtime = harness.Session().Runtime();
    REQUIRE(runtime != nullptr);
    const ScriptHost& host = runtime->Host();
    CHECK(host.HostFunctionCount() > 0);
    for (usize at = 0; at < host.HostFunctionCount(); ++at) {
        const ScriptHostDefinition definition = host.HostFunctionAt(at);
        if (!IsDeclared(definition.id, declarations.View())) {
            CHECK(FailWith("undeclared host function", definition.name));
        }
    }

    CHECK(host.HostEventCount() > 0);
    for (usize at = 0; at < host.HostEventCount(); ++at) {
        const ScriptHostDefinition definition = host.HostEventAt(at);
        if (!IsDeclared(definition.id, declarations.View())) {
            CHECK(FailWith("undeclared host event", definition.name));
        }
    }
}

} // namespace script_engine_example_tests_file
