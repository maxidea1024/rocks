#include "ScriptSaveTestSupport.h"

#include <World/Actor.generated.h>
#include <WorldSave/Tests/WorldSaveTestSupport.h>

// Sparks `Saves.CaptureWorld`·`RestoreWorld` 시험이다(Docs/Design/SaveGame.ko.md SV-D37·D38): 레벨
// 에셋으로 연 맵에서 게임이 만든 상자의 값이 다음 World와 다음 실행까지 가는지 본다.
namespace rocks::script_save_world_tests_file {

using namespace script_save_test;
using world_save_test::MapAsset;
using world_save_test::PrepareBody;

namespace {

constexpr TypeId ChestType{0, 0xa04};
constexpr Guid FieldHits{0, 0xa41};
constexpr Guid FieldSeenHits{0, 0xa42};
constexpr Guid ChestEntity{0x53435754ull, 1};
constexpr int64 PlacedHits = 500;
constexpr int64 NarrowHits = 100;

// 저장 class와 상자다. 상자는 깨어날 때 본 값을 적는다.
constexpr StringView WideClasses = R"(class HeroSave : SaveData {
    @save var Coins: int = 5;
}

class Chest : Actor {
    @save @edit(Min: 0, Max: 1000) var Hits: int = 1;
    var SeenHits: int = -1;

    on Awake() { SeenHits = Hits; }
}

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.LoadFailed) { return 3; }
    if (error == Error.Unsupported) { return 4; }
    if (error == Error.Failed) { return 5; }
    return 9;
}
)";
// 상자의 범위가 좁아진 다음 빌드다.
constexpr StringView NarrowClasses = R"(class HeroSave : SaveData {
    @save var Coins: int = 5;
}

class Chest : Actor {
    @save @edit(Min: 0, Max: 100) var Hits: int = 1;
    var SeenHits: int = -1;

    on Awake() { SeenHits = Hits; }
}

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    return 9;
}
)";

// World를 담고 파일에 쓴다.
constexpr StringView CaptureAndSave = R"(
        let hero = Saves.New<HeroSave>();
        let captured = Saves.CaptureWorld(hero);
        A = CodeOf(captured.Error);
        let saved = await Saves.Save(hero, "Main");
        B = CodeOf(saved.Error);
)";
// 파일에서 읽어 다음 World에 맡긴다.
constexpr StringView LoadAndRestore = R"(
        let loaded = await Saves.Load<HeroSave>("Main");
        A = CodeOf(loaded.Error);
        if (let hero = loaded.Value) {
            let restored = await Saves.RestoreWorld(hero);
            B = CodeOf(restored.Error);
        }
)";

// 레벨 에셋 하나로 여는 맵이다. chests가 남은 동안 여는 World마다 게임이 상자를 만든다.
struct ChestMap {
    explicit ChestMap(ProgramFolder& folder) noexcept : body(allocator) {
        WorldDesc desc;
        desc.name = "Author";
        desc.context = {0x53435754ull, 9};
        desc.timeStep = {Frame, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, folder.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        World& source = *made.Value();
        auto level = source.CreateLevel("Map");
        SpawnParams params;
        params.level = level ? level.Value() : ObjectHandle{};
        params.entityGuid = Guid{0x53435754ull, 2};
        const bool encoded =
            level && source.SpawnActor<Actor>(params) &&
            EncodeLevelBody(allocator, source.Objects(), folder.types, source.Access(),
                            level.Value(), LevelSaveConfig::Editor, body)
                .IsOk();
        ready = source.Shutdown().IsOk() && encoded;
    }

    AssetMap Map() noexcept {
        return AssetMap{&Prepare, &Populate, this};
    }

    static Result<PreparedLevel> Prepare(World& world, void* context) noexcept {
        ChestMap& self = *static_cast<ChestMap*>(context);
        LevelAdoptOptions options;
        options.main = true;
        options.levelAsset = self.asset;
        return PrepareBody(self.allocator, world, self.body, Move(options));
    }

    static Result<void> Populate(World& world, PreparedLevel* prepared, void* context) noexcept {
        ChestMap& self = *static_cast<ChestMap*>(context);
        if (auto adopted = AdoptPreparedLevel(world, Move(*prepared)); !adopted) {
            return Result<void>::Failure(adopted.Error());
        }

        if (self.chests != 0) {
            --self.chests;
            if (auto placed = PlaceChest(world); !placed) {
                return placed;
            }
        }

        return SpawnRunner(world, nullptr, nullptr);
    }

    static Result<void> PlaceChest(World& world) noexcept {
        SpawnParams params;
        params.entityGuid = ChestEntity;
        auto chest = world.SpawnActor(ChestType, params);
        if (!chest) {
            return Result<void>::Failure(chest.Error());
        }

        if (auto marked = world.With<Actor>(
                chest.Value(), [](Actor& value) noexcept { value.SetSavesWithWorld(true); });
            !marked) {
            return marked;
        }

        SystemAllocator values;
        FieldValue hits(values);
        hits.kind = ValueKind::Int64;
        hits.signedInteger = PlacedHits;
        const PathStep step{FieldHits};
        auto written = PathWrite(world.Objects(), world.Access(), chest.Value(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, hits);
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }

    SystemAllocator allocator;
    LevelBodyEncodeResult body;
    AssetId asset = MapAsset;
    uint32 chests = 1;
    bool ready = false;
};

// 지금 World의 상자가 가진 값이다. 상자가 없으면 -1이다.
int64 ChestValue(Game& game, Guid field) noexcept {
    World* const world = game.Current();
    const ObjectHandle chest =
        world != nullptr ? world->FindActorByEntityId(ChestEntity) : ObjectHandle{};
    if (chest.IsNull()) {
        return -1;
    }

    FieldValue value(game.allocator);
    const PathStep step{field};
    auto read = PathRead(world->Objects(), world->Access(), chest,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    return read ? value.signedInteger : -999;
}

} // namespace

// 담은 World 상태가 파일을 거쳐 다음 실행의 다음 World까지 간다. `on Awake`가 되돌린 값을 본다.
TEST(ScriptSave_WorldStateRoundTripsThroughAFile) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("world");
    ChestMap map(folder);
    REQUIRE(map.ready);
    REQUIRE(folder.Write(CaptureAndSave, {}, WideClasses));
    {
        Game game(folder.listPath.View(), saves.View(), true, map.Map());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
        CHECK(ChestValue(game, FieldHits) == PlacedHits);
        CHECK(ChestValue(game, FieldSeenHits) == 1); // 만든 뒤에 값을 바꿨다
        CHECK(game.Int(FieldA) == CodeNone);
        CHECK(game.Int(FieldB) == CodeNone);
    }

    REQUIRE(folder.Write(LoadAndRestore, {}, WideClasses));
    Game game(folder.listPath.View(), saves.View(), true, map.Map());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    CHECK(game.Int(FieldB) == CodeNone);
    // 이미 열린 World는 바뀌지 않는다.
    CHECK(ChestValue(game, FieldHits) == -1);
    REQUIRE(game.Travel());
    REQUIRE(game.Steps(2));
    CHECK(ChestValue(game, FieldHits) == PlacedHits);
    CHECK(ChestValue(game, FieldSeenHits) == PlacedHits);
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 좁아진 `@edit` 범위 밖의 값은 `on Awake` 전에 고친다.
TEST(ScriptSave_RestoredWorldValuesStayInEditRange) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("world-range");
    ChestMap map(folder);
    REQUIRE(map.ready);
    REQUIRE(folder.Write(CaptureAndSave, {}, WideClasses));
    {
        Game game(folder.listPath.View(), saves.View(), true, map.Map());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
        CHECK(game.Int(FieldA) == CodeNone);
    }

    REQUIRE(folder.Write(LoadAndRestore, {}, NarrowClasses));
    Game game(folder.listPath.View(), saves.View(), true, map.Map());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    REQUIRE(game.Travel());
    REQUIRE(game.Steps(2));
    CHECK(ChestValue(game, FieldHits) == NarrowHits);
    CHECK(ChestValue(game, FieldSeenHits) == NarrowHits);
    CHECK(logs.Contains("outside their '@edit' range"));
}

// 요청 handle을 놓아도 맡긴 상태는 남는다.
TEST(ScriptSave_RestoreOutlivesItsRequest) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("world-request");
    ChestMap map(folder);
    REQUIRE(map.ready);
    REQUIRE(folder.Write(R"(
        let hero = Saves.New<HeroSave>();
        let captured = Saves.CaptureWorld(hero);
        A = CodeOf(captured.Error);
        let request = Saves.RestoreWorld(hero);
        if (!request.IsDone) { B = 1; }
)",
                         {}, WideClasses));
    Game game(folder.listPath.View(), saves.View(), true, map.Map());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    CHECK(game.Int(FieldB) == 1);
    REQUIRE(game.Steps(2));
    REQUIRE(game.Travel());
    REQUIRE(game.Steps(2));
    CHECK(ChestValue(game, FieldSeenHits) == PlacedHits);
    CHECK(logs.Warnings() == 0);
}

// 끝나는 World는 담을 수 없다. 마지막 저장에는 앞서 담은 상태가 그대로 남는다.
TEST(ScriptSave_EndingWorldIsNotCaptured) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("world-ending");
    ChestMap map(folder);
    REQUIRE(map.ready);
    REQUIRE(folder.Write(R"(
        let hero = Saves.New<HeroSave>();
        let captured = Saves.CaptureWorld(hero);
        A = CodeOf(captured.Error);
        Data = hero;
)",
                         R"(
    on Disable() {
        if (let hero = Data) {
            _ = Saves.CaptureWorld(hero);
            Saves.SaveAndForget(hero, "Main");
        }
    }
)",
                         WideClasses));
    {
        Game game(folder.listPath.View(), saves.View(), true, map.Map());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
        CHECK(game.Int(FieldA) == CodeNone);
    }

    CHECK(logs.Contains("the World is ending"));
    REQUIRE(folder.Write(LoadAndRestore, {}, WideClasses));
    Game game(folder.listPath.View(), saves.View(), true, map.Map());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldB) == CodeNone);
    REQUIRE(game.Travel());
    REQUIRE(game.Steps(2));
    CHECK(ChestValue(game, FieldHits) == PlacedHits);
}

// 레벨 에셋이 아닌 맵은 담을 수 없고, subsystem이 없으면 둘 다 실패한다. Error 로그는 한 번이다.
TEST(ScriptSave_WorldFunctionsReportWhyTheyFail) {
    constexpr StringView Both = R"(
        let hero = Saves.New<HeroSave>();
        let captured = Saves.CaptureWorld(hero);
        A = CodeOf(captured.Error);
        let restored = await Saves.RestoreWorld(hero);
        B = CodeOf(restored.Error);
)";
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("world-none");
    REQUIRE(folder.Write(Both, {}, WideClasses));
    {
        Game game(folder.listPath.View(), saves.View());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
        CHECK(game.Int(FieldA) == CodeFailed);
        CHECK(game.Int(FieldB) == CodeFailed);
        CHECK(logs.Errors() == 1);
    }

    // 상태가 없는 저장을 맡기는 것은 실패가 아니다.
    ChestMap map(folder);
    REQUIRE(map.ready);
    map.asset = AssetId{};
    Game game(folder.listPath.View(), saves.View(), true, map.Map());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeUnsupported);
    CHECK(game.Int(FieldB) == CodeNone);
    CHECK(logs.Contains("not a level asset"));
    CHECK(logs.Errors() == 1);
}

} // namespace rocks::script_save_world_tests_file
