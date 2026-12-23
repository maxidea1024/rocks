#include "ScriptSaveTestSupport.h"

// Sparks `Saves`의 슬롯과 저장 객체 시험이다(Docs/Design/SaveGame.ko.md 8절).
namespace rocks::script_save_tests_file {

using namespace script_save_test;

// 저장이 없으면 새 객체이고, 저장한 뒤 다른 World에서 읽으면 저장한 값이다. `Save`는 부른 순간의
// 값을 담는다.
TEST(ScriptSave_RoundTripAcrossWorlds) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("round-trip");
    REQUIRE(folder.Write(R"(
        let loaded = await Saves.LoadOrNew<HeroSave>("Main");
        A = CodeOf(loaded.Error);
        if (let hero = loaded.Value) {
            Data = hero;
            B = hero.Coins;
            C = hero.Stored;
            hero.Add(10);
            let request = Saves.Save(hero, "Main");
            hero.Add(1000);
            let saved = await request;
            D = CodeOf(saved.Error);
            if (let kept = hero) { E = kept.Coins; }
        }
)"));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    CHECK(game.Int(FieldB) == 5);
    CHECK(game.Int(FieldC) == -1); // 새 객체에는 OnLoaded를 부르지 않는다
    CHECK(game.Int(FieldD) == CodeNone);
    CHECK(game.Int(FieldE) == 1015);

    REQUIRE(game.Travel());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    CHECK(game.Int(FieldB) == 15);
    CHECK(game.Int(FieldC) == 3); // 저장할 때의 DataVersion이다
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 오류: 없는 저장, 어긋난 이름, 깨진 저장. 깨진 저장은 LoadOrNew도 새 객체로 바꾸지 않는다.
TEST(ScriptSave_ErrorsReachScript) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("errors");
    REQUIRE(folder.Write(R"(
        let missing = await Saves.Load<HeroSave>("Nothing");
        A = CodeOf(missing.Error);
        let escaped = await Saves.Load<HeroSave>("../Escape");
        B = CodeOf(escaped.Error);
        let broken = await Saves.Load<HeroSave>("Broken");
        C = CodeOf(broken.Error);
        let replaced = await Saves.LoadOrNew<HeroSave>("Broken");
        D = CodeOf(replaced.Error);
        let misnamed = await Saves.Save(Saves.New<HeroSave>(), "bad name");
        E = CodeOf(misnamed.Error);
        let gone = await Saves.Delete("Nothing");
        F = CodeOf(gone.Error);
)"));
    REQUIRE(saves.Write("Broken.sav", savegametest::TextBytes("this is not a save")));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNotFound);
    CHECK(game.Int(FieldB) == CodeInvalidArgument);
    CHECK(game.Int(FieldC) == CodeLoadFailed);
    CHECK(game.Int(FieldD) == CodeLoadFailed);
    CHECK(game.Int(FieldE) == CodeInvalidArgument);
    CHECK(game.Int(FieldF) == CodeNone);
    CHECK(logs.Contains("Broken"));
}

// `Exists`·`List`·`Delete`와 진행률이다.
TEST(ScriptSave_ExistsListDelete) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("list");
    REQUIRE(folder.Write(R"(
        let first = Saves.Save(Saves.New<HeroSave>(), "Beta");
        if (first.Progress < 0.5 && !first.IsDone) { A = 1; }
        _ = await first;
        _ = await Saves.Save(Saves.New<HeroSave>(), "alpha");
        let listed = await Saves.List();
        if (let names = listed.Value) {
            B = names.Count;
            if (names[0] == "alpha" && names[1] == "Beta") { C = 1; }
        }

        let before = await Saves.Exists("beta");
        if (before.Value ?? false) { D = 1; }
        _ = await Saves.Delete("Beta");
        let after = await Saves.Exists("Beta");
        if (!(after.Value ?? true)) { E = 1; }
)"));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == 1);
    CHECK(game.Int(FieldB) == 2);
    CHECK(game.Int(FieldC) == 1);
    CHECK(game.Int(FieldD) == 1);
    CHECK(game.Int(FieldE) == 1);
    CHECK(logs.Warnings() == 0);
}

// 스크립트가 쥔 저장 객체는 GC를 넘어 살고, 놓으면 회수된다.
TEST(ScriptSave_ObjectLivesWhileScriptHoldsIt) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("lifetime");
    REQUIRE(folder.Write(R"(
        Data = Saves.New<HeroSave>();
)",
                         R"(
    on Tick() {
        E += 1;
        if (E == 512) { Data = null; }
    }
)"));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    const ObjectHandle hero = game.Data();
    REQUIRE(!hero.IsNull());
    REQUIRE(game.Steps(CollectFrames));
    World* const world = game.Current();
    REQUIRE(world != nullptr);
    world->RequestFullCollection();
    REQUIRE(game.Steps(2));
    CHECK(world->Objects().AcquireType(world->Access(), hero).IsOk());

    // 512번째 Tick에 스크립트가 놓는다.
    REQUIRE(game.Steps(CollectFrames * 3));
    world->RequestFullCollection();
    REQUIRE(game.Steps(8));
    CHECK(!world->Objects().AcquireType(world->Access(), hero).IsOk());
}

// World가 끝날 때 `on Destroy`의 마지막 저장이 파일에 남는다. 엔진 종료도 같다.
TEST(ScriptSave_LastSaveInDestroyIsKept) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("destroy");
    REQUIRE(folder.Write(R"(
        let loaded = await Saves.LoadOrNew<HeroSave>("Last");
        if (let hero = loaded.Value) {
            A = hero.Coins;
            Data = hero;
        }
)",
                         R"(
    on Disable() {
        if (let hero = Data) { hero.Add(1); }
    }

    on Destroy() {
        if (let hero = Data) {
            Saves.SaveAndForget(hero, "Last");
        }
    }
)"));
    {
        Game game(folder.listPath.View(), saves.View());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
        CHECK(game.Int(FieldA) == 5);
        REQUIRE(game.Travel());
        REQUIRE(game.Finish());
        CHECK(game.Int(FieldA) == 6);
    }

    Game again(folder.listPath.View(), saves.View());
    REQUIRE(again.Start());
    REQUIRE(again.Finish());
    CHECK(again.Int(FieldA) == 7);
    CHECK(logs.Errors() == 0);
}

// 기다리던 Actor가 사라져도 저장은 끝까지 한다.
TEST(ScriptSave_SaveOutlivesItsActor) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("cancel");
    REQUIRE(folder.Write(R"(
        let hero = Saves.New<HeroSave>();
        let saving = Saves.Save(hero, "Main");
        Done = 1;
        _ = await saving;
)"));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.engine->RunFrame());
    World* const world = game.Current();
    REQUIRE(world != nullptr);
    REQUIRE(world->DestroyActor(spawnedRunner));
    REQUIRE(game.Steps(2));
    CHECK(saves.Has("Main.sav"));
}

// 저장한 뒤 `@edit` 범위가 좁아지면 읽은 값을 가까운 경계로 고치고, OnLoaded는 고친 값을 본다.
TEST(ScriptSave_LoadedValuesStayInEditRange) {
    constexpr StringView Narrower = R"(class HeroSave : SaveData {
    @save var Coins: int = 5;
    @edit(Min: 0, Max: 100) var Health: int = 50;
    var Stored: int = -1;
    var SeenHealth: int = -1;

    override fn OnLoaded(storedVersion: uint32) {
        Stored = int(storedVersion);
        SeenHealth = Health;
    }
}

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    return 9;
}
)";
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("range");
    REQUIRE(folder.Write(R"(
        let hero = Saves.New<HeroSave>();
        hero.SetHealth(500);
        let saved = await Saves.Save(hero, "Main");
        A = CodeOf(saved.Error);
)"));
    {
        Game game(folder.listPath.View(), saves.View());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
        CHECK(game.Int(FieldA) == CodeNone);
    }

    REQUIRE(folder.Write(R"(
        let loaded = await Saves.Load<HeroSave>("Main");
        A = CodeOf(loaded.Error);
        if (let hero = loaded.Value) {
            B = hero.Health;
            C = hero.SeenHealth;
        }
)",
                         {}, Narrower));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    CHECK(game.Int(FieldB) == 100);
    CHECK(game.Int(FieldC) == 100);
    CHECK(logs.Contains("outside their '@edit' range"));
}

// SaveGameSubsystem이 없는 실행에서도 모듈은 링크된다. `New`는 되고 요청은 `Failed`이며 Error
// 로그는 한 번이다.
TEST(ScriptSave_FailsWithoutSubsystem) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("none");
    REQUIRE(folder.Write(R"(
        let hero = Saves.New<HeroSave>();
        A = hero.Coins;
        let saved = await Saves.Save(hero, "Main");
        B = CodeOf(saved.Error);
        let loaded = await Saves.Load<HeroSave>("Main");
        C = CodeOf(loaded.Error);
        Saves.SaveAndForget(Saves.New<HeroSave>(), "Main");
)"));
    Game game(folder.listPath.View(), saves.View(), false);
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == 5);
    CHECK(game.Int(FieldB) == CodeFailed);
    CHECK(game.Int(FieldC) == CodeFailed);
    CHECK(logs.Errors() == 1);
}

// `OnLoaded`가 fault로 끝난 읽기는 성공이 아니다. 옮기다 만 값을 게임이 다시 저장하면 되돌릴 수
// 없다. `LoadOrNew`도 새 객체로 덮지 않는다.
TEST(ScriptSave_FaultInOnLoadedFailsTheLoad) {
    constexpr StringView Faulty = R"(class HeroSave : SaveData {
    @save var Coins: int = 5;

    override fn OnLoaded(storedVersion: uint32) {
        Coins = int(storedVersion) + Coins * 9000000000000000000;
    }
}

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.LoadFailed) { return 3; }
    return 9;
}
)";
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("faulty-load");
    REQUIRE(folder.Write(R"(
        let saved = await Saves.Save(Saves.New<HeroSave>(), "Main");
        A = CodeOf(saved.Error);
        let loaded = await Saves.Load<HeroSave>("Main");
        B = CodeOf(loaded.Error);
        let replaced = await Saves.LoadOrNew<HeroSave>("Main");
        C = CodeOf(replaced.Error);
)",
                         {}, Faulty));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    CHECK(game.Int(FieldB) == CodeLoadFailed);
    CHECK(game.Int(FieldC) == CodeLoadFailed);
    CHECK(logs.Contains("OnLoaded override"));
}

// `DataVersion`이 fault로 끝나면 파일을 쓰지 않는다. 기본값 0을 적으면 다음 읽기가 값을 또 옮긴다.
TEST(ScriptSave_FaultInDataVersionFailsTheSave) {
    constexpr StringView Faulty = R"(class HeroSave : SaveData {
    @save var Coins: int = 5;

    override fn DataVersion(): uint32 {
        return uint32(Coins * 9000000000000000000);
    }
}

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.Failed) { return 5; }
    return 9;
}
)";
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("faulty-version");
    REQUIRE(folder.Write(R"(
        let saved = await Saves.Save(Saves.New<HeroSave>(), "Main");
        A = CodeOf(saved.Error);
        Saves.SaveAndForget(Saves.New<HeroSave>(), "Other");
)",
                         {}, Faulty));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    REQUIRE(game.Steps(2));
    CHECK(game.Int(FieldA) == CodeFailed);
    CHECK(!saves.Has("Main.sav"));
    CHECK(!saves.Has("Other.sav"));
    CHECK(logs.Contains("'Other' was not started"));
}

// 새 엔진의 저장은 `Unsupported`이고 덮지 않는다. 깨진 저장은 백업을 준다. 이름이 틀린
// `SaveAndForget`은 Error 로그다.
TEST(ScriptSave_NewerSavesBackupsAndBadNames) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("newer");
    {
        REQUIRE(folder.Write(R"(
        _ = await Saves.Save(Saves.New<HeroSave>(), "Newer");
        _ = await Saves.Save(Saves.New<HeroSave>(), "Torn");
        let richer = Saves.New<HeroSave>();
        richer.Add(10);
        _ = await Saves.Save(richer, "Torn");
)"));
        Game game(folder.listPath.View(), saves.View());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
    }

    SystemAllocator allocator;
    REQUIRE(savegametest::MakeNewer(saves, "Newer.sav"));
    REQUIRE(saves.Damage(allocator, "Torn.sav", 0));
    CHECK(logs.Warnings() == 0);
    REQUIRE(folder.Write(R"(
        let newer = await Saves.Load<HeroSave>("Newer");
        A = CodeOf(newer.Error);
        let replaced = await Saves.LoadOrNew<HeroSave>("Newer");
        B = CodeOf(replaced.Error);
        let torn = await Saves.Load<HeroSave>("Torn");
        C = CodeOf(torn.Error);
        if (let hero = torn.Value) { D = hero.Coins; }
        Saves.SaveAndForget(Saves.New<HeroSave>(), "bad name");
)"));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeUnsupported);
    CHECK(game.Int(FieldB) == CodeUnsupported);
    CHECK(game.Int(FieldC) == CodeNone);
    CHECK(game.Int(FieldD) == 5);
    CHECK(logs.Errors() == 1);
    CHECK(logs.Contains("'bad name' was not started"));
}

// 배열·Map·struct·기다리는 실행의 지역 변수·꺼내지 않은 요청만 쥔 객체도 회수되지 않는다.
TEST(ScriptSave_ObjectsLiveInsideValues) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    SystemAllocator allocator;
    StringBuilder<2048> classes(allocator);
    classes.Append(SaveClass).Append(R"(
struct Box {
    var Hero: HeroSave?;
}
)");
    ProgramFolder folder("inside");
    REQUIRE(folder.Write(R"(
        _ = await Saves.Save(Make(50), "Main");
        Listed.Add(Make(10));
        Named["hero"] = Make(20);
        Boxed.Hero = Make(30);
        let local = Make(40);
        let request = Saves.Load<HeroSave>("Main");
        await Delay(6.0, Clock.UI);
        if (let hero = Listed[0]) { A = hero.Coins; }
        if (let hero = Named["hero"]) { B = hero.Coins; }
        if (let hero = Boxed.Hero) { C = hero.Coins; }
        if (let hero = local) { D = hero.Coins; }
        let loaded = await request;
        if (let hero = loaded.Value) { E = hero.Coins; }
)",
                         R"(
    var Listed: Array<HeroSave>;
    var Named: Map<string, HeroSave>;
    var Boxed: Box;

    fn Make(coins: int): HeroSave {
        let hero = Saves.New<HeroSave>();
        hero.Add(coins);
        return hero;
    }
)",
                         classes.View()));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Steps(CollectFrames));
    CHECK(game.Int(FieldDone) == 0);
    World* const world = game.Current();
    REQUIRE(world != nullptr);
    world->RequestFullCollection();
    REQUIRE(game.Finish(CollectFrames));
    CHECK(game.Int(FieldA) == 15);
    CHECK(game.Int(FieldB) == 25);
    CHECK(game.Int(FieldC) == 35);
    CHECK(game.Int(FieldD) == 45);
    CHECK(game.Int(FieldE) == 55);
    CHECK(logs.Errors() == 0);
}

// 읽는 중에 World나 엔진이 끝나도 조용히 끝난다. 스크립트는 읽기가 끝나는 자리에서 바로 다음 읽기를
// 내므로 언제 끝내도 진행 중인 읽기가 있다.
TEST(ScriptSave_PendingLoadEndsWithWorld) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("pending");
    REQUIRE(folder.Write(R"(
        let saved = await Saves.Save(Saves.New<HeroSave>(), "Main");
        A = CodeOf(saved.Error);
        Done = 1;
        while (A == 0) {
            let loaded = await Saves.Load<HeroSave>("Main");
            B = CodeOf(loaded.Error);
        }
)"));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    REQUIRE(game.Travel());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == CodeNone);
    REQUIRE(game.Steps(2));
    CHECK(game.Int(FieldB) == CodeNone);
    game.Stop();
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 범위 보정의 경계: 2^53을 넘는 uint64, 한쪽 경계만 있는 범위, float32로 반올림한 경계. 한 번 고친
// 값은 다시 고칠 것이 없다.
TEST(ScriptSave_RangeEdges) {
    constexpr StringView Wide = R"(class HeroSave : SaveData {
    @save var Big: uint64 = 18446744073709551615;
    @save var Low: int = 3;
    @save var Small: float32 = 0.5;
}
)";
    constexpr StringView Narrow = R"(class HeroSave : SaveData {
    @edit(Min: 0, Max: 9007199254740993) var Big: uint64 = 1;
    @edit(Min: 10) var Low: int = 20;
    @edit(Max: 0.1) var Small: float32 = 0.0;
}
)";
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("edges");
    {
        REQUIRE(folder.Write(R"(_ = await Saves.Save(Saves.New<HeroSave>(), "Main");)", {}, Wide));
        Game game(folder.listPath.View(), saves.View());
        REQUIRE(game.Start());
        REQUIRE(game.Finish());
    }

    REQUIRE(folder.Write(R"(
        let loaded = await Saves.Load<HeroSave>("Main");
        if (let hero = loaded.Value) {
            if (hero.Big == 9007199254740993) { A = 1; }
            B = hero.Low;
            if (hero.Small > 0.09 && hero.Small < 0.11) { C = 1; }
            Data = hero;
            _ = await Saves.Save(hero, "Again");
        }

        _ = await Saves.Load<HeroSave>("Again");
)",
                         {}, Narrow));
    Game game(folder.listPath.View(), saves.View());
    REQUIRE(game.Start());
    REQUIRE(game.Finish());
    CHECK(game.Int(FieldA) == 1);
    CHECK(game.Int(FieldB) == 10);
    CHECK(game.Int(FieldC) == 1);
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Contains("3 loaded values"));
}

// 추상 C++ 클래스는 새로 만들 수 없다. 부를 때가 아니라 모듈을 링크할 때 알린다.
TEST(ScriptSave_AbstractClassIsRefusedAtLink) {
    Logs logs;
    savegametest::SaveScratchDirectory saves;
    REQUIRE(saves.created);
    ProgramFolder folder("abstract");
    REQUIRE(folder.Write("_ = Saves.New<AbstractSave>();"));
    Game game(folder.listPath.View(), saves.View());
    game.refused = true;
    CHECK(!game.Start());
    CHECK(game.startError == "InvalidArgument");
    CHECK(logs.Contains("is abstract, so no save object can be created"));
}

} // namespace rocks::script_save_tests_file
