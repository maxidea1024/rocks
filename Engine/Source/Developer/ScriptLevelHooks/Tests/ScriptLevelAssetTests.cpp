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
    PackageCook cook(types.env);
    REQUIRE(cook.ready);
    Allocator& allocator = types.env.allocator;
    auto path = ParseLogicalPath(allocator, PackPath);
    REQUIRE(path);
    REQUIRE(scene.set->Create(path.Value(), GeneratedType<ScriptPack>::Id(),
                              asset_test::FixedId(PackAsset)));
    REQUIRE(scene.set->Save(asset_test::FixedId(PackAsset), scene.lock, EditorSaveOptions{}));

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
    {
        ScriptCookScripts scripts(allocator);
        REQUIRE(scripts.Start(program.ListPath(), scene.root.Root(), StringView(),
                              ProjectPluginSet(), scene.project.index, types.env.types, nullptr,
                              scene.hooks));
        REQUIRE(scripts.Host() != nullptr);
        cook.processor.SetScriptClassKeySource(scripts.KeySource());
        auto done = scene.Cook(cook.processor, SparksLevelId, cooked);
        cook.processor.SetScriptClassKeySource(nullptr);
        REQUIRE(done);
    }

    ObjectRegistry& source = *types.env.source;
    auto package = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(PackAsset),
                              PackageKind::Cooked);
    REQUIRE(package);
    REQUIRE(
        !asset_test::Make<ScriptPack>(source, TypeIdOf<ScriptPack>(), package.Value().Handle(), "")
             .IsNull());
    const Array<uint8> packBytes =
        asset_test::Write(allocator, source, package.Value().Handle(), asset_test::CookedOptions());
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

} // namespace script_level_asset_tests_file
