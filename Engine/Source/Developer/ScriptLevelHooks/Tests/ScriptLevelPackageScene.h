#pragma once

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "ScriptLevelHooksTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <ScriptLevelHooks/ScriptCookScripts.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/Subsystem.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// Sparks 클래스 Actor 레벨 끝단 시험의 장면이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절
// LP8b2): 두 모듈 시험 프로그램(Marker — `@save`·`@edit`·Transient 필드, 관계없는 Other), 에디터
// 패키지 집합의 Sparks 레벨과 Sparks 없는 레벨, 저작 host에 묶인 편집 World, 레벨 쿠킹 호출과
// cookKey digest, 쿠킹 레벨을 LevelLoader로 읽는 게임 World. 저작 host·쿠킹 재료·게임 host는 같은
// TypeRegistry에 같은 클래스를 등록하므로 시험이 차례로 열고 닫는다.
namespace rocks::test::script_level_package {

using asset_database_test::TempProject;
using asset_test::AssetEnv;
using editor_set_test::Project;
using script_level_hooks::OpenedHost;
using script_runtime::Compiled;
using script_runtime::FailWith;

constexpr StringView PackageSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "RequestDestroy", "id": @{Actor:RequestDestroy}, "deferred": true } ] },
{ "name": "LevelScript", "id": @{LevelScript}, "kind": "object", "base": "Actor", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "Service", "id": @{World:Service}, "typeParameters": [ { "name": "T", "constraint": "WorldService" } ], "returns": "T", "pure": true } ] },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

// Seeded는 attribute가 없어 Transient다(저장·복사되지 않고 초기값으로 돌아온다).
constexpr StringView MarkerV1 = R"(class Marker : Actor {
    @save var Score: int = 2;
    @edit var Gain: int = 5;
    var Seeded: int = 7;
}
)";

// Marker 모듈만 바꾼 판이다(Gain 초기값).
constexpr StringView MarkerV2 = R"(class Marker : Actor {
    @save var Score: int = 2;
    @edit var Gain: int = 6;
    var Seeded: int = 7;
}
)";

// Marker와 액션 리터럴 클래스를 한 모듈에 둔 판이다(쿠킹에는 액션 사전 원천이 없어 모듈째 링크가
// 거부된다).
constexpr StringView MarkerRefused = R"(class Marker : Actor {
    @save var Score: int = 2;
    @edit var Gain: int = 5;
    var Seeded: int = 7;
}

class Pressed : Actor {
    var Jump: InputAction = Action("Jump");
}
)";

constexpr StringView MarkerManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000001d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Score", "id": "00000000000000000000000000001d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Gain", "id": "00000000000000000000000000001d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000001d13", "aliases": [], "retired": false }
] })json";

constexpr StringView RefusedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000001d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Score", "id": "00000000000000000000000000001d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Gain", "id": "00000000000000000000000000001d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000001d13", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pressed", "id": "00000000000000000000000000001d03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pressed.Jump", "id": "00000000000000000000000000001d15", "aliases": [], "retired": false }
] })json";

constexpr StringView OtherV1 = R"(class Other : Actor {
    var Value: int = 1;
}
)";

constexpr StringView OtherV2 = R"(class Other : Actor {
    var Value: int = 3;
}
)";

constexpr StringView OtherManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Other.Other", "id": "00000000000000000000000000001d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Other.Other.Value", "id": "00000000000000000000000000001d14", "aliases": [], "retired": false }
] })json";

constexpr TypeId MarkerType{0, 0x1d01};
constexpr Guid MarkerScoreId{0, 0x1d11};
constexpr Guid MarkerGainId{0, 0x1d12};
constexpr Guid MarkerSeededId{0, 0x1d13};

// 저작이 Marker에 쓰는 값이다(Seeded는 Transient라 저장·복사 뒤 초기값 SeededInitial이다).
constexpr int64 AuthoredScore = 11;
constexpr int64 AuthoredGain = 13;
constexpr int64 AuthoredSeeded = 17;
constexpr int64 SeededInitial = 7;

constexpr uint64 SparksLevelId = 5421;
constexpr uint64 PlainLevelId = 5422;

// 시험 World 시간 단계다(프레임 delta 초, delta 상한 초, 최대 하위 단계 수).
constexpr TimeStepPolicy SceneTimeStep{1.0 / 60.0, 0.25, 8};

// 형 등록과 schema다(World·ScriptWorld·LevelAssets·WorldTestFixtures). 장면마다 하나다.
struct PackageTypes {
    PackageTypes() noexcept : schema(env.allocator) {
        prepared = Prepare();
    }

    // 형을 등록하고 schema를 편다(ScriptLevelPackageScene.cpp — 모듈 생성 헤더는 .cpp에서만
    // 읽는다).
    bool Prepare() noexcept;

    AssetEnv env;
    StringBuilder<1024> schema;
    bool prepared = false;
};

// Main(main)·Other(other) 두 모듈을 컴파일해 목록 폴더(`rocks-level-package-<tag>-<pid>`)에 쓴
// 프로그램이다. package는 Main의 패키지 manifest 글자다(`services` 등).
struct PackageProgram {
    PackageProgram(PackageTypes& types, const char* tag, StringView main, StringView mainManifest,
                   StringView other, StringView package = Compiled::DefaultPackage) noexcept
        : mainCompiled(types.env.allocator), otherCompiled(types.env.allocator),
          folder("level-package", tag) {
        const sparks::BytecodeModule* mainModule =
            mainCompiled.Build(types.schema.View(), main, "Main.spark", mainManifest, package);
        if (mainModule == nullptr) {
            written = FailWith("compile", mainCompiled.FirstDiagnostic());
            return;
        }

        const sparks::BytecodeModule* otherModule =
            otherCompiled.Build(types.schema.View(), other, "Other.spark", OtherManifest);
        if (otherModule == nullptr) {
            written = FailWith("compile", otherCompiled.FirstDiagnostic());
            return;
        }

        const sparks::BytecodeModule* const modules[] = {mainModule, otherModule};
        written = (folder.made && folder.WriteProgram(modules, {})) ||
                  FailWith("folder", folder.listPath.View());
    }

    StringView ListPath() const noexcept {
        return folder.listPath.View();
    }

    Compiled mainCompiled;
    Compiled otherCompiled;
    script_game::ProgramFolderFiles folder;
    bool written = false;
};

// 바깥 계층 창: ScriptProgramHost 키에 host, ScriptSession 키에 그 session을 돌려준다(게임 Engine의
// ScriptGameSubsystem과 같다 — 셸 편집 World는 session만 준다).
inline void* FindScripts(const void* context, SubsystemKey key) noexcept {
    auto* host = static_cast<ScriptProgramHost*>(const_cast<void*>(context));
    if (key == SubsystemKeyOf<ScriptProgramHost>()) {
        return host;
    }

    return key == SubsystemKeyOf<ScriptSession>() ? &host->Session() : nullptr;
}

// object의 정수 필드다(읽지 못하면 -1).
inline int64 ReadInt(World& world, ObjectHandle object, Guid field) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    const PathStep step{field};
    auto read = PathRead(world.Objects(), world.Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    return read ? value.signedInteger : -1;
}

inline bool WriteInt(World& world, ObjectHandle object, Guid field, int64 number) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    value.kind = ValueKind::Int64;
    value.signedInteger = number;
    const PathStep step{field};
    return PathWrite(world.Objects(), world.Access(), object,
                     PropertyPath{Span<const PathStep>(&step, 1)}, value)
               .IsOk() ||
           FailWith("write", "int");
}

// 붙잡은 Warning 이상 기록 수가 records, 그 가운데 Error가 errors인지 본다. 다르면 두 수와 붙잡은
// 기록을 모두 찍는다.
inline bool LogCountsAre(script_world::Logs& logs, uint32 records, uint32 errors) noexcept {
    const uint32 seenRecords = logs.Warnings();
    const uint32 seenErrors = logs.Errors();
    if (seenRecords == records && seenErrors == errors) {
        return true;
    }

    const script_world::WarningCapture& captured = script_world::CapturedWarnings;
    for (uint32 index = 0; index < captured.count; ++index) {
        static_cast<void>(FailWith("log", captured.messages[index]));
    }

    StringBuilder<64> counts(logs.allocator);
    static_cast<void>(counts.TryAppendFormat("records {} errors {}", seenRecords, seenErrors));
    return FailWith("counts", counts.View());
}

// 붙잡은 기록 가운데 fragment를 담은 것의 수다.
inline uint32 CountLogs(script_world::Logs& logs, StringView fragment) noexcept {
    static_cast<void>(logs.Warnings());
    const script_world::WarningCapture& captured = script_world::CapturedWarnings;
    uint32 found = 0;
    for (uint32 index = 0; index < captured.count; ++index) {
        if (StringView(captured.messages[index]).Find(fragment, StringComparison::CaseSensitive) !=
            StringView::NotFound) {
            ++found;
        }
    }

    return found;
}

// entity Actor의 Marker 필드가 (score, gain, seeded)인지 본다.
inline bool MarkerIs(World& world, Guid entity, int64 score, int64 gain, int64 seeded) noexcept {
    const ObjectHandle marker = world.FindActorByEntityId(entity);
    if (marker.IsNull()) {
        return FailWith("marker", "missing");
    }

    return (ReadInt(world, marker, MarkerScoreId) == score &&
            ReadInt(world, marker, MarkerGainId) == gain &&
            ReadInt(world, marker, MarkerSeededId) == seeded) ||
           FailWith("marker", "values");
}

// 레벨 쿠킹 처리기와 그 등록 표다(WriteDerivedKey가 장면 TypeRegistry를 쓴다).
struct PackageCook {
    explicit PackageCook(AssetEnv& env) noexcept
        : processor(env.allocator), table(env.allocator, env.types, fallback) {
        ready = RegisterLevelCookProcessor(&processor, table).IsOk();
    }

    LevelCookProcessor processor;
    DefaultCookProcessor fallback;
    CookProcessorTable table;
    bool ready = false;
};

// 쿠킹 한 번의 출력이다.
struct CookedLevel {
    explicit CookedLevel(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// Sparks 레벨과 Sparks 없는 레벨(저장 fixture Actor 하나)을 가진 에디터 패키지 집합이다. Sparks
// 레벨은 비어 있고 저작(SparksAuthor)이 채운다.
struct PackageScene {
    explicit PackageScene(PackageTypes& sceneTypes, const char* tag) noexcept
        : types(sceneTypes), root(tag), project(types.env.allocator, root.Root()),
          hooks(types.env.allocator, types.env.types), profile(types.env.allocator) {
    }

    bool Start() noexcept {
        AssetEnv& env = types.env;
        if (!types.prepared || !root.made || !project.ready || !project.Rebuild()) {
            return FailWith("scene", "project");
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        if (!registered) {
            return FailWith("scene", "level hooks");
        }

        registration = Move(registered.Value());
        EditorPackageSetConfig config = editor_set_test::Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        const PackageWriteOptions expected = asset_test::CookedOptions();
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0) ||
            !profile.id.TryAssign(expected.profileId)) {
            return FailWith("scene", "package set");
        }

        set = Move(made.Value());
        return NewLevel("/Game/Maps/SparksLevel", SparksLevelId) &&
               NewLevel("/Game/Maps/PlainLevel", PlainLevelId) && SavePlain();
    }

    bool NewLevel(StringView pathText, uint64 id) noexcept {
        AssetEnv& env = types.env;
        auto path = ParseLogicalPath(env.allocator, pathText);
        return (path && NewLevelAsset(env.allocator, *set, env.types, path.Value(),
                                      asset_test::FixedId(id))) ||
               FailWith("scene", pathText);
    }

    // Sparks 없는 레벨에 저장 fixture Actor 하나를 둬 저장한다.
    bool SavePlain() noexcept {
        AssetEnv& env = types.env;
        WorldDesc desc;
        desc.name = "PlainAuthor";
        desc.kind = WorldKind::Editor;
        desc.context = {0x504c4e41ull, 1};
        desc.timeStep = SceneTimeStep;
        World world(env.allocator, env.types, desc);
        if (!world.Initialize()) {
            return FailWith("plain", "world");
        }

        auto opened = OpenLevel(env.allocator, *set, world, asset_test::FixedId(PlainLevelId));
        if (!opened) {
            return FailWith("plain", ErrorCodeName(opened.Error()));
        }

        SpawnParams params;
        params.level = opened.Value().level;
        auto actor = world.SpawnActor<world_fixture::SaveActor>(params);
        const bool saved =
            actor && SaveLevel(env.allocator, *set, lock, world, opened.Value().level,
                               asset_test::FixedId(PlainLevelId))
                         .IsOk();
        return (world.Shutdown().IsOk() && saved) || FailWith("plain", "save");
    }

    // id 레벨을 processor로 쿠킹한다(hook 표는 장면의 것이다).
    Result<void> Cook(const LevelCookProcessor& processor, uint64 id, CookedLevel& out) noexcept {
        AssetEnv& env = types.env;
        auto entry = project.index.FindById(asset_test::FixedId(id));
        auto opened = set->Open(asset_test::FixedId(id));
        const EditorPackageInfo* info = set->Find(asset_test::FixedId(id));
        if (!entry || !opened || info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const PackageWriteOptions expected = asset_test::CookedOptions();
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Access();
        context.package = opened.Value();
        context.entry = entry.Value();
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.profileSettings = expected.profileSettings;
        context.cookerVersion = expected.cookerVersion;
        context.bulkSource = info->store;
        context.sink = &out.sink;
        context.sidecar = &out.sidecar;
        context.failure = &out.failure;
        context.dependencies = &opener;
        context.warnings = &out.warnings;
        return processor.Cook(context);
    }

    // id 레벨의 처리기 cookKey 유도 입력 digest다.
    Result<ContentHash> DerivedKey(const LevelCookProcessor& processor, uint64 id) noexcept {
        auto entry = project.index.FindById(asset_test::FixedId(id));
        if (!entry) {
            return Result<ContentHash>::Failure(entry.Error());
        }

        NuggetKeyWriter writer;
        auto wrote = processor.WriteDerivedKey(writer, *entry.Value(), project.index);
        if (!wrote) {
            return Result<ContentHash>::Failure(wrote.Error());
        }

        return writer.Finish();
    }

    PackageTypes& types;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    TargetProfile profile;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
};

// 저작 host에 묶인 편집 World다(셸 편집 World와 같은 편집 모드 — 생성자 밖 코드는 돌지 않는다).
// 소멸: World Shutdown → EndWorld → World → host Close.
struct SparksAuthor {
    SparksAuthor(PackageScene& authorScene, StringView listPath,
                 const ScriptProgramBridges& bridges = {}) noexcept
        : scene(authorScene), opened(authorScene.types.env.allocator, listPath, bridges) {
    }

    ~SparksAuthor() {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (opened.host.Session().BoundWorld() == world.Get()) {
            CHECK(opened.host.Session().EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    SparksAuthor(const SparksAuthor&) = delete;
    SparksAuthor& operator=(const SparksAuthor&) = delete;

    // 편집 World를 만들어 Sparks 레벨을 연다(World가 session에 묶인다).
    bool Open() noexcept {
        AssetEnv& env = scene.types.env;
        if (!opened.ready) {
            return FailWith("author", "host");
        }

        subsystems[0] = ScriptWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "SparksAuthor";
        desc.kind = WorldKind::Editor;
        desc.context = {0x53504b41ull, 1};
        desc.timeStep = SceneTimeStep;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.outerSubsystems = {&FindScripts, &opened.host};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return FailWith("author", "world");
        }

        world = Move(made.Value());
        if (opened.host.Session().BoundWorld() != world.Get()) {
            return FailWith("author", "session not bound");
        }

        auto level =
            OpenLevel(env.allocator, *scene.set, *world, asset_test::FixedId(SparksLevelId));
        if (!level) {
            return FailWith("author", ErrorCodeName(level.Error()));
        }

        levelHandle = level.Value().level;
        return true;
    }

    // Marker 하나를 두고 저작 값을 쓴 뒤 Sparks 레벨을 저장한다(markerEntity에 그 Entity ID).
    bool SaveMarker() noexcept {
        AssetEnv& env = scene.types.env;
        SpawnParams params;
        params.level = levelHandle;
        auto marker = world->SpawnActor(MarkerType, params);
        if (!marker) {
            return FailWith("author", ErrorCodeName(marker.Error()));
        }

        markerEntity = world->GetEntityId(marker.Value());
        if (!WriteInt(*world, marker.Value(), MarkerScoreId, AuthoredScore) ||
            !WriteInt(*world, marker.Value(), MarkerGainId, AuthoredGain) ||
            !WriteInt(*world, marker.Value(), MarkerSeededId, AuthoredSeeded)) {
            return false;
        }

        auto saved = SaveLevel(env.allocator, *scene.set, scene.lock, *world, levelHandle,
                               asset_test::FixedId(SparksLevelId));
        return saved.IsOk() || FailWith("author", ErrorCodeName(saved.Error()));
    }

    PackageScene& scene;
    OpenedHost opened;
    WorldSubsystemType subsystems[1];
    UniquePtr<World> world;
    ObjectHandle levelHandle{};
    Guid markerEntity{};
};

// 결과 기록이다.
struct LoadRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    LoadedLevel level;
};

// 쿠킹 레벨을 올린 AssetManager와 LevelLoader·ScriptWorldSubsystem을 가진 게임 World다. host가
// 있으면 바깥 계층으로 준다(그 session이 World를 묶는다 — 게임 Engine의 ScriptGameSubsystem 자리).
// host는 이 장면보다 오래 산다.
struct GameLoad {
    explicit GameLoad(AssetEnv& gameEnv) noexcept
        : env(gameEnv), io(gameEnv.allocator), rig(gameEnv) {
    }

    ~GameLoad() {
        EndWorld();
    }

    // World를 끝낸다(소멸이 부른다 — 이 장면의 AssetManager를 쓰는 host는 먼저 불러 World를 끝내고
    // host를 닫는다).
    void EndWorld() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (host != nullptr && host->Session().BoundWorld() == world.Get()) {
            CHECK(host->Session().EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    GameLoad(const GameLoad&) = delete;
    GameLoad& operator=(const GameLoad&) = delete;

    bool Start(const CookedLevel& cooked, ScriptProgramHost* scripts) noexcept {
        return StartManager(cooked) && StartWorld(scripts);
    }

    // 쿠킹 레벨을 AssetManager에 올린다. 다른 쿠킹 패키지는 앞서 rig.scene에 더한다.
    bool StartManager(const CookedLevel& cooked) noexcept {
        asset_test::LoaderNode& node = rig.scene.Add(SparksLevelId);
        node.cookedPackage = cooked.sink.Bytes();
        node.cookedSidecar = cooked.sidecar.Bytes();
        if (!rig.Cook()) {
            return FailWith("game", "cook scene");
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return FailWith("game", "sidecar");
            }
        }

        rig.config.streamedIo = &io;
        return rig.Start() || FailWith("game", "manager");
    }

    // 게임 World를 만들고 scripts의 session에 묶는다(null이면 스크립트 없음).
    bool StartWorld(ScriptProgramHost* scripts) noexcept {
        host = scripts;
        subsystems[0] = LevelLoader::Type();
        subsystems[1] = ScriptWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "SparksGame";
        desc.context = {0x53504b47ull, 1};
        desc.timeStep = SceneTimeStep;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
        if (host != nullptr) {
            desc.outerSubsystems = {&FindScripts, host};
        }

        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return FailWith("game", "world");
        }

        world = Move(made.Value());
        if (host != nullptr && host->Session().BoundWorld() != world.Get()) {
            return FailWith("game", "session not bound");
        }

        loader = world->GetSubsystem<LevelLoader>();
        return (loader != nullptr && loader->BindManager(*rig.manager).IsOk()) ||
               FailWith("game", "loader");
    }

    // Sparks 레벨을 요청하고 에셋을 상주시킨 뒤 로더 단계를 넘긴다.
    bool Load(LoadRecord& record) noexcept {
        SoftObjectRef<LevelAsset> level(env.allocator);
        (void)level.TryAssign(asset_test::FixedId(SparksLevelId), "");
        auto callback = LevelLoadCallback::TryCreate(
            env.allocator, [&record](Result<LoadedLevel> loaded) noexcept {
                ++record.calls;
                record.error = loaded ? ErrorCode::None : loaded.Error();
                if (loaded) {
                    record.level = Move(loaded.Value());
                }
            });
        if (!callback) {
            return FailWith("game", "callback");
        }

        auto ticket = loader->RequestLevel(level, LevelLoadOptions{}, Move(callback.Value()));
        if (!ticket || !rig.Settle()) {
            return FailWith("game", "request");
        }

        loader->Advance();
        return record.calls == 1 || FailWith("game", "no callback");
    }

    AssetEnv& env;
    // io는 rig(AssetManager)보다 오래 산다(manager가 소멸 중 streamed IO를 만질 수 있다).
    asset_test::GateStreamedIo io;
    asset_test::ManagerRig rig;
    ScriptProgramHost* host = nullptr;
    WorldSubsystemType subsystems[2];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
};

} // namespace rocks::test::script_level_package
