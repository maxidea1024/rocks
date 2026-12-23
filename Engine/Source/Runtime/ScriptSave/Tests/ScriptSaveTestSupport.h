#pragma once

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <SaveGame/SaveData.generated.h>
#include <SaveGame/SaveGame.module.generated.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <SaveGame/Tests/SaveGameTestSupport.h>
#include <SaveGameTestFixtures/AbstractSave.generated.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Subsystem.h>
#include <World/World.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include <WorldSave/WorldSaveSubsystem.h>

// Sparks `Saves` 시험의 공용 장면이다(Docs/Design/SaveGame.ko.md 8절): 실제 컴파일러로 만든
// 프로그램을 실제 Engine(ScriptGame·SaveGame Subsystem)에서 돌려 시험 폴더의 파일까지 왕복한다.
// 시나리오마다 스크립트 하나가 GameStarted에서 차례로 하고 결과를 필드에 적는다. 파일 일이
// 끝났는지는 Flush로 정한다(시간 기다림이 없다).
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::script_save_test {

using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;

constexpr double Frame = 1.0 / 60.0;
// 시나리오 하나가 끝날 때까지 돌리는 프레임 상한이다(기다림마다 한두 프레임이다).
constexpr uint32 MaxFrames = 64;
// 표시 회수와 GC가 끝나기에 넉넉한 프레임 수다(ScriptSaveCollectInterval의 몇 배).
constexpr uint32 CollectFrames = 256;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "SavesWithWorld", "id": @{Actor.savesWithWorld_}, "type": "bool", "access": "readWrite" } ] },
{ "name": "SaveData", "id": @{SaveData}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "DataVersion", "id": @{SaveData:DataVersion}, "overridable": true, "const": true, "returns": "uint32" },
  { "name": "OnLoaded", "id": @{SaveData:OnLoaded}, "overridable": true, "parameters": [ { "name": "storedVersion", "type": "uint32" } ] } ] },
{ "name": "AbstractSave", "id": @{AbstractSave}, "kind": "object", "base": "SaveData" },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ], "functions": [
  { "name": "SpawnActor", "id": "00000000535753410000005350415701", "parameters": [ { "name": "type", "type": "Class<Actor>" }, { "name": "at", "type": "Transform" } ], "returns": "Result<Actor>", "effects": [ "spawn" ] } ] }
] })";

// 모든 시나리오가 함께 쓰는 앞부분이다. Runner의 `CodeOf`는 오류를 수로 바꾼다.
constexpr StringView SaveClass = R"(class HeroSave : SaveData {
    @save var Coins: int = 5;
    @edit(Min: 0, Max: 1000) var Health: int = 50;
    var Stored: int = -1;
    var SeenHealth: int = -1;

    fn Add(amount: int) { Coins += amount; }
    fn SetHealth(value: int) { Health = value; }
    override fn DataVersion(): uint32 { return 3; }
    override fn OnLoaded(storedVersion: uint32) {
        Stored = int(storedVersion);
        SeenHealth = Health;
    }
}

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.NotFound) { return 1; }
    if (error == Error.InvalidArgument) { return 2; }
    if (error == Error.LoadFailed) { return 3; }
    if (error == Error.Unsupported) { return 4; }
    if (error == Error.Failed) { return 5; }
    return 9;
}
)";
constexpr int64 CodeNone = 0;
constexpr int64 CodeNotFound = 1;
constexpr int64 CodeInvalidArgument = 2;
constexpr int64 CodeLoadFailed = 3;
constexpr int64 CodeUnsupported = 4;
constexpr int64 CodeFailed = 5;

// 게임 중에 저장할 상자를 만드는 Runner 메서드다. 본문이 부를 때만 넣는다(`Chest`는 부르는 시험의
// 클래스 묶음이 선언한다). 스크립트에는 클래스 값을 만드는 식이 없어 맵이 `ChestKind`를 채운다.
constexpr StringView PlaceChestMethod = R"(
    fn PlaceChest() {
        if (let kind = ChestKind) {
            let placed = World.SpawnActor(kind, Transform(Location: vec3(10.0, 20.0, 0.0)));
            if (let actor = placed.Value) {
                if (let chest = actor as? Chest) {
                    chest.SavesWithWorld = true;
                    chest.Fill();
                }
            }
        }
    }
)";

// 결과 필드 여섯 개(A–F)와 Done, 저장 객체 Data를 가진 Actor다. {BODY}가 시나리오다.
constexpr StringView RunnerHead = R"(
class Runner : Actor {
    var A: int = -1;
    var B: int = -1;
    var C: int = -1;
    var D: int = -1;
    var E: int = -1;
    var F: int = -1;
    var Done: int = 0;
    var Data: HeroSave? = null;
    var ChestKind: Class<Actor>? = null;
)";
constexpr StringView WaitingHandler = R"(
    @skipWhileBusy
    on World.GameStarted() {
)";
constexpr StringView PlainHandler = R"(
    on World.GameStarted() {
)";
constexpr StringView RunnerTail = R"(
        Done = 1;
    }
)";

constexpr TypeId RunnerType{0, 0xa01};
constexpr Guid FieldA{0, 0xa11};
constexpr Guid FieldB{0, 0xa12};
constexpr Guid FieldC{0, 0xa13};
constexpr Guid FieldD{0, 0xa14};
constexpr Guid FieldE{0, 0xa15};
constexpr Guid FieldF{0, 0xa16};
constexpr Guid FieldDone{0, 0xa17};
constexpr Guid FieldData{0, 0xa18};
constexpr Guid FieldChestKind{0, 0xa1c};

// 안정 ID manifest의 항목 하나다. manifest는 선언된 것과 정확히 맞아야 하므로 선언이 소스에 있는
// 프로그램에만 넣는다.
struct ManifestEntry {
    StringView declaration;
    StringView kind;
    StringView name;
    StringView id;
};

constexpr ManifestEntry ManifestEntries[] = {
    {"class Runner ", "type", "Game/Main.Runner", "00000000000000000000000000000a01"},
    {"var A:", "field", "Game/Main.Runner.A", "00000000000000000000000000000a11"},
    {"var B:", "field", "Game/Main.Runner.B", "00000000000000000000000000000a12"},
    {"var C:", "field", "Game/Main.Runner.C", "00000000000000000000000000000a13"},
    {"var D:", "field", "Game/Main.Runner.D", "00000000000000000000000000000a14"},
    {"var E:", "field", "Game/Main.Runner.E", "00000000000000000000000000000a15"},
    {"var F:", "field", "Game/Main.Runner.F", "00000000000000000000000000000a16"},
    {"var Done:", "field", "Game/Main.Runner.Done", "00000000000000000000000000000a17"},
    {"var Data:", "field", "Game/Main.Runner.Data", "00000000000000000000000000000a18"},
    {"class HeroSave ", "type", "Game/Main.HeroSave", "00000000000000000000000000000a02"},
    {"var Coins:", "field", "Game/Main.HeroSave.Coins", "00000000000000000000000000000a21"},
    {"var Health:", "field", "Game/Main.HeroSave.Health", "00000000000000000000000000000a22"},
    {"var Stored:", "field", "Game/Main.HeroSave.Stored", "00000000000000000000000000000a23"},
    {"var SeenHealth:", "field", "Game/Main.HeroSave.SeenHealth",
     "00000000000000000000000000000a24"},
    {"var Big:", "field", "Game/Main.HeroSave.Big", "00000000000000000000000000000a25"},
    {"var Low:", "field", "Game/Main.HeroSave.Low", "00000000000000000000000000000a26"},
    {"var Small:", "field", "Game/Main.HeroSave.Small", "00000000000000000000000000000a27"},
    {"struct Box ", "type", "Game/Main.Box", "00000000000000000000000000000a03"},
    {"var Hero:", "field", "Game/Main.Box.Hero", "00000000000000000000000000000a31"},
    {"var Listed:", "field", "Game/Main.Runner.Listed", "00000000000000000000000000000a19"},
    {"var Named:", "field", "Game/Main.Runner.Named", "00000000000000000000000000000a1a"},
    {"class Chest ", "type", "Game/Main.Chest", "00000000000000000000000000000a04"},
    {"var Hits:", "field", "Game/Main.Chest.Hits", "00000000000000000000000000000a41"},
    {"var SeenHits:", "field", "Game/Main.Chest.SeenHits", "00000000000000000000000000000a42"},
    {"var Boxed:", "field", "Game/Main.Runner.Boxed", "00000000000000000000000000000a1b"},
    {"var ChestKind:", "field", "Game/Main.Runner.ChestKind", "00000000000000000000000000000a1c"},
};

const WorldSubsystemType ScriptWorldOnly[] = {ScriptWorldSubsystem::Type()};
const EngineSubsystemType WithSaves[] = {SaveGameSubsystem::Type(), ScriptGameSubsystem::Type()};
const WorldSubsystemType ScriptWorldAndSaves[] = {ScriptWorldSubsystem::Type(),
                                                  WorldSaveSubsystem::Type()};
const EngineSubsystemType WithWorldSaves[] = {
    SaveGameSubsystem::Type(), WorldSaveEngineSubsystem::Type(), ScriptGameSubsystem::Type()};
const EngineSubsystemType WithoutSaves[] = {ScriptGameSubsystem::Type()};

inline Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::SaveGameTestFixtures::RegisterModuleTypes(modules);
}

inline bool HasText(StringView text, StringView part) noexcept {
    return text.Find(part, StringComparison::CaseSensitive) != StringView::NotFound;
}

inline ObjectHandle spawnedRunner;

inline Result<void> SpawnRunner(World& world, PreparedLevel*, void*) noexcept {
    auto spawned = world.SpawnActor(RunnerType);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    spawnedRunner = spawned.Value();
    return Result<void>::Success();
}

// Warning 이상 기록이 없는지다. 있으면 첫 기록의 글을 실패 출력에 낸다.
inline bool NothingLogged(Logs& logs) noexcept {
    return logs.Warnings() == 0 || FailWith("unexpected log", CapturedWarnings.messages[0]);
}

// 시나리오 프로그램을 실제 컴파일러로 만들어 쓰는 시험 폴더다. 저장 폴더도 이 안이다.
struct ProgramFolder : rocks::test::script_game::ProgramFolderFiles {
    explicit ProgramFolder(const char* tag) noexcept
        : ProgramFolderFiles("script-save", tag), types(allocator), modules(types, allocator),
          schema(allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterScriptWorldTypes(modules).IsOk() &&
                     generated::SaveGame::RegisterModuleTypes(modules).IsOk() &&
                     RegisterFixtureTypes(modules).IsOk() &&
                     ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema);
    }

    ~ProgramFolder() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    // body는 GameStarted 안의 시나리오, extra는 Runner의 나머지 멤버다.
    bool Write(StringView body, StringView extra = {}, StringView saveClass = SaveClass) noexcept {
        if (!made || !registered) {
            return FailWith("folder", schema.View());
        }

        StringBuilder<4096> program(allocator);
        // 재진입 정책은 기다리는 핸들러에만 쓸 수 있다.
        program.Append(saveClass).Append(RunnerHead);
        program.Append(HasText(body, "await") ? WaitingHandler : PlainHandler);
        program.Append(body).Append(RunnerTail).Append(extra);
        // `World`는 World 객체의 메서드에서만 보이므로 자유 함수가 아니라 Runner의 메서드로 넣는다.
        if (HasText(body, "PlaceChest()")) {
            program.Append(PlaceChestMethod);
        }

        program.Append("}\n");
        StringBuilder<4096> manifest(allocator);
        manifest.Append("{ \"schema\": 1, \"entries\": [");
        StringView separator = "\n";
        for (const ManifestEntry& entry : ManifestEntries) {
            if (!HasText(program.View(), entry.declaration)) {
                continue;
            }

            manifest.Append(separator).Append("{ \"kind\": \"").Append(entry.kind);
            manifest.Append("\", \"name\": \"").Append(entry.name);
            manifest.Append("\", \"id\": \"").Append(entry.id);
            manifest.Append("\", \"aliases\": [], \"retired\": false }");
            separator = ",\n";
        }

        manifest.Append("\n] }");
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), program.View(), "Main.spark", manifest.View());
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* written[] = {module};
        return WriteProgram(written, {});
    }

    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<2048> schema;
    bool registered = false;
};

// 레벨 에셋으로 여는 맵이다. 주면 World 상태를 담는 subsystem도 넣는다.
struct AssetMap {
    MapPrepare prepare = nullptr;
    MapPopulate populate = nullptr;
    void* context = nullptr;
};

// Engine과 게임 한 벌이다. 저장 폴더는 saveFolder다.
struct Game {
    Game(StringView programFile, StringView saveFolder, bool withSaves = true,
         AssetMap map = {}) noexcept {
        spawnedRunner = ObjectHandle();
        const bool asset = map.prepare != nullptr;
        game.worldSubsystems = asset ? Span<const WorldSubsystemType>(ScriptWorldAndSaves)
                                     : Span<const WorldSubsystemType>(ScriptWorldOnly);
        game.timeStep = {Frame, 0.25, 8};
        game.defaultMap.name = "Arena";
        game.defaultMap.populate = &SpawnRunner;
        nextMap.name = "Harbor";
        nextMap.populate = &SpawnRunner;
        for (MapDesc* desc : {&game.defaultMap, &nextMap}) {
            if (asset) {
                desc->prepare = map.prepare;
                desc->prepareContext = map.context;
                desc->populate = map.populate;
                desc->populateContext = map.context;
            }
        }

        engineConfig.modules = &rocks::test::ProcessModules();
        engineConfig.registerModuleTypes = &RegisterFixtureTypes;
        engineConfig.subsystems = asset       ? Span<const EngineSubsystemType>(WithWorldSaves)
                                  : withSaves ? Span<const EngineSubsystemType>(WithSaves)
                                              : Span<const EngineSubsystemType>(WithoutSaves);
        engineConfig.fixedFrameDeltaSeconds = Frame;
        auto made = UniquePtr<rocks::test::config::ConfigFixture>::TryMake(
            allocator, rocks::test::config::DevelopmentRules());
        if (!made) {
            return;
        }

        settings = Move(made.Value());
        rocks::config::ConfigContext& context = settings->Context();
        configured = RegisterScriptGameSettings(context) && RegisterSaveGameSettings(context) &&
                     context.AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                           "script.program_file", programFile) &&
                     context.AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                           "save.directory", saveFolder) &&
                     context.Sync() && context.CompleteStartup();
        engineConfig.settings = &context;
    }

    ~Game() {
        Stop();
        engine.Reset();
        client.Reset();
    }

    void Stop() noexcept {
        if (started) {
            started = false;
            CHECK(engine->Shutdown().IsOk());
        }
    }

    bool Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!configured || !madeClient || !madeEngine) {
            return FailWith("start", "configuration or allocation");
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        engineConfig.client = client.Get();
        auto initialized = engine->Initialize(engineConfig);
        started = initialized.IsOk();
        startError = started ? "" : ErrorCodeName(initialized.Error());
        return started || refused ? started : FailWith("start", startError);
    }

    World* Current() noexcept {
        return engine->GetSubsystem<ScriptGameSubsystem>()->Session().BoundWorld();
    }

    bool Travel() noexcept {
        auto opened = client->WithInstance(
            [this](GameInstance& instance) noexcept { return instance.OpenWorld(nextMap); });
        return opened ? true : FailWith("travel", ErrorCodeName(opened.Error()));
    }

    // 받아 둔 파일 일을 끝내고 한 프레임 돈다.
    bool Step() noexcept {
        SaveGameSubsystem* const saves = engine->GetSubsystem<SaveGameSubsystem>();
        return (saves == nullptr || saves->Flush().IsOk()) && engine->RunFrame();
    }

    bool Steps(uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            if (!Step()) {
                return FailWith("step", "RunFrame");
            }
        }

        return true;
    }

    // 시나리오가 끝까지 갈 때까지 돈다.
    bool Finish(uint32 frames = MaxFrames) noexcept {
        for (uint32 at = 0; at < frames; ++at) {
            if (!Step()) {
                return FailWith("finish", "RunFrame");
            }

            if (Int(FieldDone) == 1) {
                return true;
            }
        }

        return FailWith("finish", "the scenario did not reach its end");
    }

    int64 Int(Guid id) noexcept {
        FieldValue value(allocator);
        return Read(id, value) ? value.signedInteger : -999;
    }

    // Runner.Data가 가리키는 객체다.
    ObjectHandle Data() noexcept {
        FieldValue value(allocator);
        return Read(FieldData, value) ? value.reference : ObjectHandle{};
    }

    bool Read(Guid id, FieldValue& value) noexcept {
        World* const world = Current();
        if (world == nullptr) {
            return FailWith("read", "no current World");
        }

        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), spawnedRunner,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? true : FailWith("read", ErrorCodeName(read.Error()));
    }

    SystemAllocator allocator;
    UniquePtr<rocks::test::config::ConfigFixture> settings;
    GameInstanceConfig game;
    MapDesc nextMap;
    EngineConfig engineConfig;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    StringView startError;
    bool configured = false;
    bool started = false;
    // 시작이 거부되는 것이 맞는 시험이다.
    bool refused = false;
};

} // namespace rocks::script_save_test
