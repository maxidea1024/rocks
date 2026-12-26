#include "../Private/Script/AbilityRestoreBoard.h"
#include "../Private/Script/AbilityStateText.h"
#include "AbilitySystemScriptTestSupport.h"

#include <Abilities/Script/AbilityRestore.generated.h>
#include <Abilities/Script/AbilityRestore.h>
#include <Abilities/Script/AbilityStateData.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <World/WorldCreationPermit.h>

// Sparks가 능력 컴포넌트의 상태를 저장하고 복구하는 시험이다(Docs/Design/Abilities 10.3절 — AB8c).
namespace rocks::test {

namespace ability_state_script_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::NamedProgram;
using ability_test::ScriptSystemScene;

constexpr StringView Text =
    R"spark(open class Checker : Actor {
    var Subject: AbilitySystemComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    on Start() {
        Run();
    }

    open fn Run() {
    }

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }
}

class Keeper : Checker {
    var Boost: Soft<AbilityEffect>? = null;
    // 저장할 수 있는 필드에 둔다.
    @save var Powers: AbilityStateData = AbilityStateData();
    var Finishes: int32 = 0;

    override fn Run() {
        let system = Subject ?? return;
        Expect(Powers.Data == "");
        _ = system.ApplyEffect(Boost, 1.0);
        _ = system.AddLooseTag(Tag("Team"));
        Powers = system.SaveState();
        Expect(Powers.Data != "");
        var all = AbilityScriptEffectQuery();
        all.MatchAll = true;
        Expect(system.RemoveEffects(all) == 1);
        _ = system.RemoveLooseTag(Tag("Team"));
        Launch(Restores());
    }

    async fn Restores() {
        let system = Subject ?? return;
        let restore = system.RestoreState(Powers) ?? return;
        // 부른 자리에서는 바뀌지 않는다.
        Expect(!restore.IsFinished() && !restore.HasSucceeded());
        Expect(!system.HasTag(Tag("Team")) && system.ActiveEffects().Count == 0);
        await restore.Finished;
        Finishes = Finishes + 1;
        Expect(restore?.IsFinished() ?? false);
        Expect((restore?.HasSucceeded() ?? false) && (restore?.IsClean() ?? false));
        let report = restore?.Report() ?? return;
        Expect(report.SkippedEffects == 0 && report.ClampedAttributes == 0);
        Expect(report.SkippedKits == 0);
        let after = Subject ?? return;
        Expect(after.HasTag(Tag("Team")) && after.ActiveEffects().Count == 1);
    }
}
)spark";

constexpr StringView Names[] = {"Checker", "Checker.Subject", "Checker.Checks", "Checker.Failed",
                                "Keeper",  "Keeper.Boost",    "Keeper.Powers",  "Keeper.Finishes"};

constexpr NamedProgram Program{Text, Names};

// 스크립트의 복구를 C++에서 부르고 지켜본다.
struct StateScene : ScriptSystemScene {
    StateScene() noexcept : ScriptSystemScene(Program) {
    }

    // 지금 상태의 글이다. 저장하지 못하면 Fatal이다.
    AbilityStateData Save() noexcept {
        AbilityStateData made = Abilities().ScriptSaveState();
        if (made.data.IsEmpty()) {
            platform::Fatal("Test state could not be saved");
        }

        return made;
    }

    ObjectHandle Restore(const AbilityStateData& state) noexcept {
        return Abilities().ScriptRestoreState(state).Handle();
    }

    ObjectHandle Restore(StringView text) noexcept {
        AbilityStateData state(world.system);
        if (!state.data.TryAssign(text)) {
            platform::Fatal("Test text could not be made");
        }

        return Restore(state);
    }

    bool Exists(ObjectHandle restore) noexcept {
        return world.world->With<AbilityRestore>(restore, [](AbilityRestore&) noexcept {}).IsOk();
    }

    // 성공하지 못하고 끝났는지다.
    bool HasFailed(ObjectHandle restore) noexcept {
        const AbilityRestore& object = world.Get<AbilityRestore>(restore);
        return object.IsFinished() && !object.HasSucceeded() && !object.IsClean();
    }

    void Boosted() noexcept {
        const auto spec = Abilities().MakeEffectSpec(Ref(Id(Boost)), 1.0f);
        if (!spec || !Abilities().ApplyEffect(spec.Value())) {
            platform::Fatal("Test effect could not be applied");
        }
    }

    // component의 효과가 하나 떨어질 때마다 부른다.
    template <class Function>
    AbilityWatchHandle WatchRemoved(Function function) noexcept {
        auto made = AbilitySystemComponent::EffectWatcher::TryCreate(
            world.system, [function](const AbilityEffectEvent& event) mutable noexcept {
                if (event.kind == AbilityEffectEventKind::Removed) {
                    function();
                }
            });
        auto watch = made ? Abilities().WatchEffects(Move(made.Value()))
                          : Result<AbilityWatchHandle>::Failure(made.Error());
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        return Move(watch.Value());
    }

    float MaxHealth() noexcept {
        return world.Current(component, keys.maxHealth);
    }
};

} // namespace

// 스크립트가 상태를 필드에 담아 두었다가 되돌리고, 끝나기를 기다린다.
TEST(AbilityStateScript_SavesAndRestores) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const ObjectHandle keeper = scene.SpawnChecker("Keeper");
    scene.SetAsset(keeper, "Keeper.Boost", ScriptSystemScene::Id(ScriptSystemScene::Boost));
    AbilityLogs logs;
    // 시작이 부른 복구는 같은 프레임의 스크립트 단계에 한다.
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(keeper, 10) && scene.IntIs(keeper, "Keeper.Finishes", 1));
    CHECK(scene.MaxHealth() == 120.0f && logs.Took(0));
}

// 글은 에셋을 읽지 않은 World에서도 쓴다. 다 읽을 때까지 기다린다.
TEST(AbilityStateScript_WaitsForTheAssets) {
    SystemAllocator allocator;
    AbilityStateData state(allocator);
    {
        StateScene scene;
        REQUIRE(scene.ready);
        scene.Load();
        scene.Boosted();
        const AbilityStateData saved = scene.Save();
        REQUIRE(state.data.TryAssign(saved.data.View()));
    }

    StateScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    const ObjectHandle restore = scene.Restore(state);
    REQUIRE(!restore.IsNull() && scene.world.Frame());
    CHECK(!scene.world.Get<AbilityRestore>(restore).IsFinished() && scene.MaxHealth() == 100.0f);
    scene.Settle();
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Get<AbilityRestore>(restore).IsClean() && scene.MaxHealth() == 120.0f);
    CHECK(logs.Took(0));
}

// 저장이 없는 것은 오류가 아니고, 깨진 글은 Warning이다. 둘 다 지금 상태를 두고 끝난다.
TEST(AbilityStateScript_RefusesEmptyAndBrokenText) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    scene.Boosted();
    AbilityLogs logs;
    const ObjectHandle nothing = scene.Restore(StringView());
    CHECK(logs.Took(0));
    // Base64가 아닌 글, 네 글자로 떨어지지 않는 글, 상태가 아닌 byte다.
    for (const StringView text : {StringView("@@@@"), StringView("AAA"), StringView("AAAA")}) {
        const ObjectHandle broken = scene.Restore(text);
        CHECK(logs.Took(0, 1, "AbilitySystemComponent.RestoreState' failed: CorruptData"));
        REQUIRE(!broken.IsNull() && scene.world.Frame());
        CHECK(scene.HasFailed(broken));
    }

    CHECK(!scene.Exists(nothing) || scene.HasFailed(nothing));
    CHECK(scene.MaxHealth() == 120.0f && logs.Took(0));
}

// 중간에 잘린 글은 어디서 잘렸든 쓰지 않는다.
TEST(AbilityStateScript_RefusesCutText) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    scene.Boosted();
    const AbilityStateData state = scene.Save();
    constexpr usize Group = 4;
    REQUIRE(state.data.View().ByteCount() % Group == 0);
    for (usize size = 0; size < state.data.View().ByteCount(); size += Group) {
        const auto read = detail::AbilityStateText::Read(
            *scene.world.world, StringView(state.data.View().Data(), size));
        CHECK(read.Error() == ErrorCode::CorruptData);
    }

    CHECK(detail::AbilityStateText::Read(*scene.world.world, state.data.View()));
}

// 나중에 부른 것이 이긴다. 앞의 것도 끝은 듣는다.
TEST(AbilityStateScript_LaterRestoreWins) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    const AbilityStateData boosted = scene.Save();
    AbilityLogs logs;
    const ObjectHandle first = scene.Restore(boosted);
    const ObjectHandle second = scene.Restore(plain);
    REQUIRE(scene.world.Frame());
    CHECK(scene.HasFailed(first) && scene.world.Get<AbilityRestore>(second).IsClean());
    CHECK(scene.MaxHealth() == 100.0f && logs.Took(0));

    // 저장이 없다고 한 것도 앞의 것을 취소한다.
    const ObjectHandle third = scene.Restore(boosted);
    const ObjectHandle nothing = scene.Restore(StringView());
    REQUIRE(scene.world.Frame());
    CHECK(scene.HasFailed(third) && scene.HasFailed(nothing) && scene.MaxHealth() == 100.0f);
}

// 컴포넌트마다 따로 기다리고 한 단계에 모두 끝난다.
TEST(AbilityStateScript_ComponentsWaitOnTheirOwn) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    const AbilityStateData boosted = scene.Save();
    const ObjectHandle other = scene.world.MakeWith<abilities_fixture::TestVitalsSet>();
    REQUIRE(scene.world.Frame());
    AbilityLogs logs;
    const ObjectHandle first = scene.Restore(plain);
    const ObjectHandle second = scene.world.Abilities(other).ScriptRestoreState(boosted).Handle();
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Get<AbilityRestore>(first).IsClean() && scene.MaxHealth() == 100.0f);
    CHECK(scene.world.Get<AbilityRestore>(second).IsClean());
    CHECK(scene.world.Current(other, scene.keys.maxHealth) == 120.0f && logs.Took(0));
}

// 복구가 부른 게임 코드가 또 부르면 다음 단계에 한다. 그 안에서는 저장하지 못한다.
TEST(AbilityStateScript_GameCodeRestoresAgain) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    const AbilityStateData boosted = scene.Save();
    AbilityLogs logs;
    ObjectHandle again;
    bool saved = true;
    const AbilityWatchHandle watch = scene.WatchRemoved([&]() noexcept {
        if (again.IsNull()) {
            again = scene.Restore(plain);
            saved = !scene.Abilities().ScriptSaveState().data.IsEmpty();
        }
    });
    const ObjectHandle first = scene.Restore(boosted);
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(0, 1, "AbilitySystemComponent.SaveState' failed: Busy") && !saved);
    CHECK(scene.world.Get<AbilityRestore>(first).IsClean() && scene.MaxHealth() == 120.0f);
    REQUIRE(!again.IsNull());
    CHECK(!scene.world.Get<AbilityRestore>(again).IsFinished());
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Get<AbilityRestore>(again).IsClean() && scene.MaxHealth() == 100.0f);
    CHECK(logs.Took(0));
}

// 끝을 들은 코드가 또 불러도 된다.
TEST(AbilityStateScript_ListenerRestoresAgain) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    const AbilityStateData boosted = scene.Save();
    ObjectHandle again;
    const ObjectHandle first = scene.Restore(boosted);
    REQUIRE(scene.world.Get<AbilityRestore>(first).finished.TryAddLambda(
        [&]() noexcept { again = scene.Restore(plain); }));
    REQUIRE(scene.world.Frame());
    REQUIRE(!again.IsNull() && scene.MaxHealth() == 120.0f);
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Get<AbilityRestore>(again).IsClean() && scene.MaxHealth() == 100.0f);
}

// 복구가 부른 게임 코드가 컴포넌트를 없앤다. 끝은 듣고 로그는 없다.
TEST(AbilityStateScript_ComponentLeavesDuringTheRestore) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    AbilityLogs logs;
    bool left = false;
    AbilityWatchHandle watch = scene.WatchRemoved([&]() noexcept {
        left = left || scene.world.world->DestroyComponent(scene.component).IsOk();
    });
    const ObjectHandle restore = scene.Restore(plain);
    REQUIRE(scene.world.Frame());
    CHECK(left && scene.world.Get<AbilityRestore>(restore).IsFinished() && logs.Took(0));
    watch.Reset();
}

// 도는 능력 안에서 불러도 된다. 복구는 그 능력이 돌려준 뒤에 하고 능력을 끝낸다.
TEST(AbilityStateScript_AbilitiesMayRestore) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    const auto given = scene.Abilities().GiveAbility(
        scene.Ability(ScriptSystemScene::Id(ScriptSystemScene::Dash)));
    REQUIRE(given);
    AbilityLogs logs;
    ObjectHandle restore;
    auto hook = decltype(scene.probe.hook)::TryCreate(
        scene.world.system,
        [&](abilities_fixture::TestAbilityCall call, abilities_fixture::TestAbility&) noexcept {
            if (call == abilities_fixture::TestAbilityCall::Activate) {
                restore = scene.Restore(plain);
            }
        });
    REQUIRE(hook);
    scene.probe.hook = Move(hook.Value());
    REQUIRE(scene.Abilities().TryActivate(given.Value()));
    scene.probe.hook.Reset();
    REQUIRE(!restore.IsNull());
    CHECK(scene.Abilities().IsAbilityActive(given.Value()));
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Get<AbilityRestore>(restore).IsClean() && logs.Took(0));
    Array<AbilityHandle> left(scene.world.system);
    CHECK(scene.Abilities().GivenAbilities(left) && left.IsEmpty());
}

// 등록하지 않은 컴포넌트는 Warning을 남기고 저장도 복구도 하지 않는다.
TEST(AbilityStateScript_RefusesAnUnregisteredComponent) {
    StateScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.world.world;
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    auto made = world.Objects().NewObject<AbilitySystemComponent>(
        world.Access(), TypeIdOf<AbilitySystemComponent>(), {}, {}, permit.Value().CreationKey());
    permit.Value().Release();
    REQUIRE(made);
    AbilityLogs logs;
    AbilitySystemComponent& loose = scene.world.Get<AbilitySystemComponent>(made.Value().Handle());
    CHECK(loose.ScriptSaveState().data.IsEmpty());
    CHECK(logs.Took(0, 1, "AbilitySystemComponent.SaveState' failed: NotReady"));
    CHECK(loose.ScriptRestoreState(AbilityStateData(scene.world.system)).Handle().IsNull());
    CHECK(logs.Took(0, 1, "AbilitySystemComponent.RestoreState' failed: NotReady"));
}

// 게임 규칙을 정하지 않는 클라이언트의 복구는 Warning을 남기고 실패로 끝난다.
TEST(AbilityStateScript_ClientsCannotRestore) {
    AbilityLogs logs;
    ability_test::PreloadScene scene;
    scene.Publish();
    ai_cooked::AiAssetWorld game(&scene.assets.env.allocator);
    game.game.netMode = NetMode::Client;
    game.subsystems[1] = AbilityWorldSubsystem::Type();
    REQUIRE(game.Start(*scene.cooked.manager));
    World& world = game.Current();
    const auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    const ObjectHandle component = ability_test::AddAbilities(world, actor.Value(), {}, {});
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(detail::AbilityStateText::Write(world, AbilitySaveState(allocator), text));
    detail::AbilityRestoreBoard board(allocator);
    (void)logs.Took(0);
    ObjectHandle restore;
    REQUIRE(world.With<AbilitySystemComponent>(component, [&](AbilitySystemComponent& c) noexcept {
        const auto started = board.Start(c, text.View());
        restore = started ? started.Value().Handle() : ObjectHandle{};
    }));
    REQUIRE(!restore.IsNull());
    board.Step(world);
    CHECK(logs.Took(0, 1, "AbilitySystemComponent.RestoreState' failed: Unsupported"));
    CHECK(world.With<AbilityRestore>(restore, [](AbilityRestore& object) noexcept {
        CHECK(object.IsFinished() && !object.HasSucceeded());
    }));
    board.Close();
}

// 기다리는 동안 World가 끝난다. 끝은 오지 않고 남는 것도 없다.
TEST(AbilityStateScript_WorldEndsWhileWaiting) {
    AbilityLogs logs;
    bool heard = false;
    {
        StateScene scene;
        REQUIRE(scene.ready);
        scene.Load();
        const AbilityStateData state = scene.Save();
        (void)logs.Took(0);
        const ObjectHandle restore = scene.Restore(state);
        REQUIRE(scene.world.Get<AbilityRestore>(restore).finished.TryAddLambda(
            [&heard]() noexcept { heard = true; }));
    }

    CHECK(!heard && logs.Took(0));
}

// 게임이 멈춘 동안에는 바꾸지 않는다.
TEST(AbilityStateScript_WaitsWhileTheGameIsPaused) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    const ObjectHandle restore = scene.Restore(plain);
    scene.world.world->SetPaused(true);
    REQUIRE(scene.world.Frame() && scene.world.Frame());
    CHECK(!scene.world.Get<AbilityRestore>(restore).IsFinished() && scene.MaxHealth() == 120.0f);
    scene.world.world->SetPaused(false);
    REQUIRE(scene.world.Frame());
    CHECK(scene.world.Get<AbilityRestore>(restore).IsClean() && scene.MaxHealth() == 100.0f);
}

// 기다리는 동안 컴포넌트가 사라지면 로그 없이 끝난다. 결과를 들을 단계가 지나면 객체를 놓는다.
TEST(AbilityStateScript_ComponentLeavesWhileWaiting) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData state = scene.Save();
    AbilityLogs logs;
    const ObjectHandle restore = scene.Restore(state);
    REQUIRE(scene.world.world->DestroyComponent(scene.component) && scene.world.Frame());
    CHECK(scene.HasFailed(restore) && logs.Took(0));
    REQUIRE(scene.world.Frame());
    REQUIRE(scene.world.world->Objects().Collect(scene.world.world->Access()));
    CHECK(!scene.Exists(restore));
}

// 메모리가 모자라면 null이고, 앞에 부른 복구는 그대로 한다.
TEST(AbilityStateScript_SurvivesOutOfMemory) {
    StateScene scene;
    REQUIRE(scene.ready);
    scene.Load();
    const AbilityStateData plain = scene.Save();
    scene.Boosted();
    const AbilityStateData boosted = scene.Save();
    ObjectHandle earlier = scene.Restore(plain);
    ObjectHandle made;
    uint32 failures = 0;
    for (uint32 attempt = 1; made.IsNull(); ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        made = scene.Abilities().ScriptRestoreState(boosted).Handle();
        scene.world.memory.DisableFailure();
        failures += made.IsNull() ? 1u : 0u;
        if (made.IsNull() && attempt == 1) {
            // 실패한 부르기가 앞의 것을 취소하지 않았다.
            REQUIRE(scene.world.Frame());
            CHECK(scene.world.Get<AbilityRestore>(earlier).IsClean());
            CHECK(scene.MaxHealth() == 100.0f);
            earlier = scene.Restore(plain);
        }
    }

    CHECK(failures > 0);
    REQUIRE(scene.world.Frame());
    CHECK(scene.HasFailed(earlier) && scene.world.Get<AbilityRestore>(made).IsClean());
    CHECK(scene.MaxHealth() == 120.0f);
}

} // namespace ability_state_script_tests_file

} // namespace rocks::test
