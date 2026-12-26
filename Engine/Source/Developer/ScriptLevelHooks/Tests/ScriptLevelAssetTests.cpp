#include "ScriptLevelPackageScene.h"

#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Projects/ProjectPluginSet.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>

// 에셋 값을 가진 Sparks Actor 레벨의 끝단 시험이다(Docs/Design/ScriptRuntime/51-EditAssets.ko.md
// 38.4절): 저작·쿠킹은 저작 색인으로 답하는 편집 모드, 게임은 AssetManager로 답한다.
using namespace rocks;
using namespace rocks::test::script_level_package;
using asset_fixture::ScriptPack;
using rocks::test::script_world::Logs;

namespace script_level_asset_tests_file {

namespace {

// 쿠킹 장면의 경로 힌트가 `/Game/P<id>`라 저작 경로도 그 이름이다.
constexpr uint64 PackAsset = 6401;
constexpr StringView PackPath = "/Game/P6401";

constexpr StringView PackedProgram = R"(class Packed : Actor {
    var Pack: Soft<ScriptPack>? = Asset("/Game/P6401");
    @edit var Held: ScriptPack? = null;
}
)";

constexpr StringView PackedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Packed", "id": "00000000000000000000000000001d04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Packed.Pack", "id": "00000000000000000000000000001d41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Packed.Held", "id": "00000000000000000000000000001d42", "aliases": [], "retired": false }
] })json";

constexpr TypeId PackedType{0, 0x1d04};
constexpr Guid PackId{0, 0x1d41};
constexpr Guid HeldId{0, 0x1d42};

// 함수 본문에서만 에셋을 쓰는 클래스다(필드에는 저장되지 않는다 — Grabbed는 Transient).
constexpr StringView GrabberProgram = R"(class Grabber : Actor {
    var Grabbed: ScriptPack? = null;

    on Start() {
        Grabbed = Asset("/Game/P6401");
    }
}
)";

constexpr StringView GrabberManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Grabber", "id": "00000000000000000000000000001d05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Grabber.Grabbed", "id": "00000000000000000000000000001d51", "aliases": [], "retired": false }
] })json";

constexpr TypeId GrabberType{0, 0x1d05};
constexpr Guid GrabbedId{0, 0x1d51};

// object의 에셋 필드가 PackAsset인지다.
bool HoldsPack(World& world, ObjectHandle object, Guid field) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    const PathStep step{field};
    if (auto read = PathRead(world.Objects(), world.Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        !read) {
        return FailWith("asset", ErrorCodeName(read.Error()));
    }

    return (value.kind == ValueKind::SoftObjectReference &&
            value.guid == asset_test::FixedId(PackAsset).value) ||
           FailWith("asset", "differs");
}

// 에디터 집합에 PackAsset 에셋을 만들어 저장한다.
bool SavePackAsset(PackageScene& scene) noexcept {
    auto path = ParseLogicalPath(scene.types.env.allocator, PackPath);
    return path &&
           scene.set
               ->Create(path.Value(), GeneratedType<ScriptPack>::Id(),
                        asset_test::FixedId(PackAsset))
               .IsOk() &&
           scene.set->Save(asset_test::FixedId(PackAsset), scene.lock, EditorSaveOptions{}).IsOk();
}

// PackAsset의 쿠킹 패키지 byte다(실패하면 빈 배열).
Array<uint8> CookedPackAsset(PackageTypes& types) noexcept {
    ObjectRegistry& source = *types.env.source;
    auto package = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(PackAsset),
                              PackageKind::Cooked);
    if (!package ||
        asset_test::Make<ScriptPack>(source, TypeIdOf<ScriptPack>(), package.Value().Handle(), "")
            .IsNull()) {
        return Array<uint8>(types.env.allocator);
    }

    return asset_test::Write(types.env.allocator, source, package.Value().Handle(),
                             asset_test::CookedOptions());
}

// Sparks 레벨을 program의 쿠킹 재료로 쿠킹한다.
bool CookSparksLevel(PackageScene& scene, const PackageProgram& program,
                     CookedLevel& cooked) noexcept {
    PackageCook cook(scene.types.env);
    ScriptCookScripts scripts(scene.types.env.allocator);
    if (!cook.ready ||
        !scripts.Start(program.ListPath(), scene.root.Root(), StringView(), ProjectPluginSet(),
                       scene.project.index, scene.types.env.types, nullptr) ||
        scripts.Host() == nullptr) {
        return FailWith("cook", "scripts");
    }

    cook.processor.SetScriptClassCookSource(scripts.KeySource());
    auto done = scene.Cook(cook.processor, SparksLevelId, cooked);
    cook.processor.SetScriptClassCookSource(nullptr);
    return done.IsOk() || FailWith("cook", ErrorCodeName(done.Error()));
}

// Packed 하나를 놓고 Held에 PackAsset을 써서 Sparks 레벨을 저장한다. 실패하면 빈 Guid다.
Guid SavePacked(PackageScene& scene, SparksAuthor& author) noexcept {
    World& world = *author.world;
    SpawnParams params;
    params.level = author.levelHandle;
    auto packed = world.SpawnActor(PackedType, params);
    if (!packed) {
        static_cast<void>(FailWith("author", ErrorCodeName(packed.Error())));
        return Guid{};
    }

    FieldValue value(scene.types.env.allocator);
    value.kind = ValueKind::SoftObjectReference;
    value.guid = asset_test::FixedId(PackAsset).value;
    const PathStep step{HeldId};
    if (auto written = PathWrite(world.Objects(), world.Access(), packed.Value(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        !written) {
        static_cast<void>(FailWith("author", ErrorCodeName(written.Error())));
        return Guid{};
    }

    if (auto saved = SaveLevel(scene.types.env.allocator, *scene.set, scene.lock, world,
                               author.levelHandle, asset_test::FixedId(SparksLevelId));
        !saved) {
        static_cast<void>(FailWith("author", ErrorCodeName(saved.Error())));
        return Guid{};
    }

    return world.GetEntityId(packed.Value());
}

} // namespace

// 하드 에셋 필드의 저작 → 쿠킹 → 게임 로드: 쿠킹 레벨이 에셋을 Hard 의존으로 데려와, 상주 에셋만
// 받는 게임 bridge가 필드 값을 받는다. 건너뛴 객체·Warning이 없다.
TEST(ScriptLevelAssets_HardFieldLoadsInGame) {
    Logs logs;
    PackageTypes types;
    REQUIRE(types.prepared);
    PackageProgram program(types, "assets", PackedProgram, PackedManifest, OtherV1);
    REQUIRE(program.written);
    PackageScene scene(types, "level-assets");
    REQUIRE(scene.Start());
    Allocator& allocator = types.env.allocator;
    REQUIRE(SavePackAsset(scene));

    Guid entity{};
    {
        const ScriptAssetIndexLookup lookup(allocator, scene.project.index);
        ScriptProgramBridges bridges;
        bridges.editAssets = &lookup;
        SparksAuthor author(scene, program.ListPath(), bridges);
        REQUIRE(author.Open());
        entity = SavePacked(scene, author);
        REQUIRE(entity != Guid{});
    }

    CookedLevel cooked(allocator);
    REQUIRE(CookSparksLevel(scene, program, cooked));
    const Array<uint8> packBytes = CookedPackAsset(types);
    REQUIRE(!packBytes.IsEmpty());

    GameLoad load(types.env);
    load.rig.scene.Add(PackAsset).cookedPackage = packBytes.View();
    REQUIRE(load.StartManager(cooked));
    ScriptProgramBridges bridges;
    bridges.assets = load.rig.manager.Get();
    OpenedHost game(allocator, program.ListPath(), bridges);
    REQUIRE(game.ready);
    if (load.StartWorld(&game.host)) {
        LoadRecord record;
        CHECK(load.Load(record));
        CHECK(record.error == ErrorCode::None);
        CHECK(record.level.SkippedObjects() == 0);
        CHECK(record.level.FailedActors() == 0);
        const ObjectHandle packed = load.world->FindActorByEntityId(entity);
        CHECK(!packed.IsNull());
        CHECK(!packed.IsNull() && HoldsPack(*load.world, packed, HeldId));
        CHECK(!packed.IsNull() && HoldsPack(*load.world, packed, PackId));
    } else {
        CHECK(false);
    }

    // host가 이 장면의 AssetManager를 빌리므로 World를 먼저 끝낸다(game은 load보다 먼저 닫힌다).
    load.EndWorld();
    CHECK(LogCountsAre(logs, 0, 0));
}

// 함수 본문에서만 쓰는 에셋(Docs/Design/SparksRelease.ko.md 4.1절): 레벨의 저장된 의존에는 없지만
// 쿠킹한 레벨이 함께 상주시켜, 게임에서 Start가 바로 받는다.
TEST(ScriptLevelAssets_BodyLiteralIsResidentInGame) {
    Logs logs;
    PackageTypes types;
    REQUIRE(types.prepared);
    PackageProgram program(types, "body-assets", GrabberProgram, GrabberManifest, OtherV1);
    REQUIRE(program.written);
    PackageScene scene(types, "level-body-assets");
    REQUIRE(scene.Start());
    Allocator& allocator = types.env.allocator;
    REQUIRE(SavePackAsset(scene));
    Guid entity{};
    {
        const ScriptAssetIndexLookup lookup(allocator, scene.project.index);
        ScriptProgramBridges bridges;
        bridges.editAssets = &lookup;
        SparksAuthor author(scene, program.ListPath(), bridges);
        REQUIRE(author.Open());
        SpawnParams params;
        params.level = author.levelHandle;
        auto grabber = author.world->SpawnActor(GrabberType, params);
        REQUIRE(grabber);
        entity = author.world->GetEntityId(grabber.Value());
        REQUIRE(SaveLevel(allocator, *scene.set, scene.lock, *author.world, author.levelHandle,
                          asset_test::FixedId(SparksLevelId)));
    }

    auto entry = scene.project.index.FindById(asset_test::FixedId(SparksLevelId));
    REQUIRE(entry);
    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        CHECK(dependency.asset != asset_test::FixedId(PackAsset));
    }

    CookedLevel cooked(allocator);
    REQUIRE(CookSparksLevel(scene, program, cooked));
    const Array<uint8> packBytes = CookedPackAsset(types);
    REQUIRE(!packBytes.IsEmpty());
    GameLoad load(types.env);
    load.rig.scene.Add(PackAsset).cookedPackage = packBytes.View();
    REQUIRE(load.StartManager(cooked));
    ScriptProgramBridges bridges;
    bridges.assets = load.rig.manager.Get();
    OpenedHost game(allocator, program.ListPath(), bridges);
    REQUIRE(game.ready);
    LoadRecord record;
    if (load.StartWorld(&game.host) && load.world->BeginPlay() && load.Load(record) &&
        load.world->Tick(SceneTimeStep.fixedStepSeconds)) {
        CHECK(record.error == ErrorCode::None);
        const ObjectHandle grabber = load.world->FindActorByEntityId(entity);
        CHECK(!grabber.IsNull() && HoldsPack(*load.world, grabber, GrabbedId));
    } else {
        CHECK(false);
    }

    load.EndWorld();
    CHECK(LogCountsAre(logs, 0, 0));
}

} // namespace script_level_asset_tests_file
