#include "../Private/AbilityCommands.h"
#include "../Private/AbilityConsole.h"
#include "AbilityGrantPreloadTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>
#include <Config/Tests/ConfigTestSupport.h>

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>

#include <cstdio>

// 콘솔 명령 game.abilities.*의 시험이다(Docs/Design/Abilities 11.1.2절).
namespace rocks::test {

namespace ability_console_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AddAbilities;
using ability_test::EffectScene;
using ability_test::GrantPreloadScene;
using ability_test::PreloadScene;
using ability_test::SetSpec;
using ability_test::TestAbility;
using ability_test::TestVitalsSet;
using detail::AbilityConsole;

constexpr usize TextBytes = 2048;
constexpr StringView CooldownTag = "State.Stunned.Long";
constexpr float CooldownSeconds = 4.0f;
constexpr float CostMana = 10.0f;
constexpr float StartMana = 50.0f;

// 시험 묶음의 타입을 게임의 엔진에도 등록한다.
Result<void> RegisterAbilityFixtures(ModuleRegistration& modules) noexcept {
    return generated::AbilitiesTestFixtures::RegisterModuleTypes(modules);
}

// 콘솔에 쓴 글을 모은다.
struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 마나 10을 쓰고 4초 쉬는 능력(1번 패키지), 최대 체력을 25 더하는 끝없는 효과(4번), 콘솔이 있는
// World다. 능력을 받을 컴포넌트는 Actor 하나에 있다.
struct ConsoleScene : GrantPreloadScene {
    ConsoleScene() noexcept : text(world.system), console(world.system) {
        const ObjectHandle definition = assets.Definition();
        const ObjectHandle cost = assets.Effect();
        (void)assets.Modifier(cost, "mana", AttributeOp::Add, assets.Leveled(cost, -CostMana));
        assets.SetCost(definition, cost);
        const ObjectHandle cooldown = assets.Effect();
        assets.SetDuration(cooldown, CooldownSeconds);
        assets.AddTag(assets.AddRule<EffectGrantedTags>(cooldown).tags, CooldownTag);
        assets.SetCooldown(definition, cooldown);
        (void)AddMaxHealth(25.0f, EffectDurationPolicy::Infinite);
        component = world.MakeWith<TestVitalsSet>();
        console.Open(*world.world);
    }

    ~ConsoleScene() {
        console.Close(*world.world);
    }

    // order번째 패키지의 경로다. 다음 부름까지 유효하다.
    StringView Path(uint64 order) noexcept {
        path_.Clear();
        path_.AppendFormat("/Game/P{}", EffectScene::FirstPackage + order);
        return path_.View();
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    ObjectHandle Actor() noexcept {
        return Abilities().GetOwner();
    }

    // 명령 하나의 글을 text에 적는다.
    template <class Run>
    void Say(Run run) noexcept {
        text.Clear();
        run(console, static_cast<StringBuilderBase&>(text));
        if (!text.Status()) {
            platform::Fatal("Test text could not be written");
        }
    }

    // text가 expected의 {}마다 args를 넣은 것과 같은지다. 다르면 text를 출력한다.
    template <class... Args>
    bool Said(StringView expected, const Args&... args) noexcept {
        StringBuilder<> line(world.system);
        line.AppendFormat(expected, args...);
        const bool same = text.View() == line.View();
        if (!same) {
            printf("  the text is\n%s", text.CString());
        }

        return same;
    }

    bool Mentions(StringView part) noexcept {
        const bool found = text.View().Contains(part, StringComparison::CaseSensitive);
        if (!found) {
            printf("  the text is\n%s", text.CString());
        }

        return found;
    }

    // 1번 패키지의 능력을 콘솔로 주고 읽기를 끝낸다.
    AbilityHandle GiveDash() noexcept {
        Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Give(Path(1), {}, out);
        });
        Array<AbilityHandle> given(world.system);
        if (!Abilities().GivenAbilities(given) || given.IsEmpty()) {
            platform::Fatal("Test ability was not given");
        }

        Settle();
        return given.Last();
    }

    float Mana() noexcept {
        return world.Current(component, keys.mana);
    }

    usize EffectCount() noexcept {
        Array<AbilityEffectHandle> effects(world.system);
        if (!Abilities().ActiveEffects(effects)) {
            platform::Fatal("Test effects could not be listed");
        }

        return effects.Size();
    }

    StringBuilder<TextBytes> text;
    AbilityConsole console;
    ObjectHandle component;

private:
    StringBuilder<> path_{world.system};
};

// 모듈이 올린 콘솔 Subsystem이 있는 엔진의 게임이다. 첫 로컬 플레이어의 Pawn이 있다.
struct ConsoleGame {
    ConsoleGame(PreloadScene& cooked, config::ConfigContext& settings) noexcept
        : consoles(cooked.world.system), game(&cooked.assets.env.allocator) {
        const auto* const catalog =
            test::ProcessModules().Services().Find<GameInstanceSubsystemCatalog>();
        Array<GameInstanceSubsystemType> offered(cooked.world.system);
        if (catalog == nullptr || !catalog->Collect(offered)) {
            platform::Fatal("Test subsystems could not be listed");
        }

        for (const GameInstanceSubsystemType& type : offered) {
            if (catalog->OwnerOf(type.key) == "Abilities" && !consoles.TryPushBack(type)) {
                platform::Fatal("Test subsystems could not be listed");
            }
        }

        game.subsystems[1] = AbilityWorldSubsystem::Type();
        game.game.subsystems = consoles.View();
        game.config.registerModuleTypes = &RegisterAbilityFixtures;
        game.config.settings = &settings;
        if (consoles.Size() != 1 || !game.Start(*cooked.cooked.manager) ||
            !World().GetSubsystem<AbilityWorldSubsystem>()->BindManager(*cooked.cooked.manager)) {
            platform::Fatal("Test game could not be started");
        }

        for (const ObjectHandle controller :
             World().GetSubsystem<GameplayWorldSubsystem>()->Controllers()) {
            (void)World().With<Controller>(controller, [&](const Controller& it) noexcept {
                pawn = it.PawnHandle();
                playerState = it.PlayerStateHandle();
            });
        }

        if (pawn.IsNull() || playerState.IsNull()) {
            platform::Fatal("Test game has no local player");
        }
    }

    rocks::World& World() noexcept {
        return game.Current();
    }

    bool HasWorld() noexcept {
        const auto open = game.client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.CurrentWorld() != nullptr; });
        return open && open.Value();
    }

    // actor에 시험 묶음이 있는 능력 컴포넌트를 더한다.
    ObjectHandle AddVitals(ObjectHandle actor) noexcept {
        const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
        return AddAbilities(World(), actor, Span<const SetSpec>(&vitals, 1));
    }

    Array<GameInstanceSubsystemType> consoles;
    ai_cooked::AiAssetWorld game;
    ObjectHandle pawn;
    ObjectHandle playerState;
};

// 열 수 없는 맵이다.
Result<void> RefuseToPopulate(World&, PreparedLevel*, void*) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 콘솔의 한 줄을 돌린다.
struct ConsoleLine {
    explicit ConsoleLine(Allocator& allocator) noexcept
        : settings(config::DevelopmentRules()), context(settings.Context()) {
        auto made = SharedPtr<Transcript>::TryMake(allocator, allocator);
        if (!made || !detail::RegisterAbilityCommands(context) || !context.Sync() ||
            !context.CompleteStartup() || !cvar::CheatsEnabled.Set(true) || !context.Sync()) {
            platform::Fatal("Test console could not be made");
        }

        transcript = Move(made.Value());
    }

    // line을 돌린 글이다. 다음 부름까지 유효하다. 콘솔이 받지 않으면 Fatal이다.
    StringView Run(StringView line) noexcept {
        transcript->text.Clear();
        if (!context.ExecuteConsoleLine(line, transcript) || !context.Sync()) {
            platform::Fatal("Test console line could not be run");
        }

        return transcript->text.View();
    }

    config::ConfigFixture settings;
    config::ConfigContext& context;
    SharedPtr<Transcript> transcript;
};

} // namespace

// --- 대상 ---

TEST(AbilityConsole_ListsTheActorsWithAnAbilitySystem) {
    ConsoleScene scene;
    (void)scene.world.Spawn();
    scene.Publish();
    (void)scene.GiveDash();
    const uint32 slot = scene.Actor().slot;
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept { it.List(out); });
    CHECK(scene.Said("Actor#{}: avatar Actor#{}, abilities 1, effects 0\n", slot, slot));
    // 파괴를 요청한 Actor는 대상으로 고를 수 없으므로 적지 않는다.
    REQUIRE(scene.world.world->DestroyActor(scene.Actor()));
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept { it.List(out); });
    CHECK(scene.Said("no Actor has an ability system\n"));
}

// 이름은 네임스페이스와 대소문자를 가리지 않는다.
TEST(AbilityConsole_FindsAnActorByItsName) {
    ConsoleScene scene;
    const ObjectHandle plain = scene.world.Spawn();
    const uint32 slot = scene.Actor().slot;
    StringBuilder<> name(scene.world.system);
    const auto dumps = [&](StringView format, uint32 number) noexcept {
        name.Clear();
        name.AppendFormat(format, number);
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Dump(name.View(), out);
        });
        return scene.text.View().StartsWith("owner Actor#");
    };
    CHECK(dumps("Actor#{}", slot) && dumps("#{}", slot) && dumps("  actor#{} ", slot));
    CHECK(dumps("rocks::Actor#{}", slot));
    // 능력이 있는 Actor가 하나면 클래스 이름으로 충분하다.
    CHECK(dumps("Actor", 0));

    CHECK(!dumps("Actor#{}", plain.slot));
    CHECK(scene.Said("\"Actor#{}\" has no ability system\n", plain.slot));
    CHECK(!dumps("Hero#{}", slot));
    CHECK(scene.Said("there is no Actor \"Hero#{}\"\n", slot));
    CHECK(!dumps("Actor#x", 0));
    CHECK(scene.Said("\"Actor#x\" is not the name of an Actor; write Hero#12, #12 or Hero\n"));

    const ObjectHandle other = scene.world.MakeWith<TestVitalsSet>();
    const uint32 second = scene.world.Abilities(other).GetOwner().slot;
    CHECK(!dumps("Actor", 0));
    CHECK(scene.Said("more than one Actor matches \"Actor\", so choose one of these:\n"
                     "  Actor#{}\n  Actor#{}\n",
                     slot, second));
    // 파괴를 요청한 Actor는 고르지 않는다.
    REQUIRE(scene.world.world->DestroyActor(scene.world.Abilities(other).GetOwner()));
    CHECK(dumps("Actor", 0));
}

TEST(AbilityConsole_TellsThatThereIsNothingToUse) {
    ConsoleScene scene;
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept { it.Dump({}, out); });
    CHECK(scene.Said("there is no local player with an ability system, so name an Actor "
                     "(game.abilities.list prints them)\n"));
    scene.console.Close(*scene.world.world);
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept { it.List(out); });
    CHECK(scene.Said("no game world is open\n"));
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept { it.Dump("Actor", out); });
    CHECK(scene.Said("no game world is open\n"));
}

// --- 능력 ---

TEST(AbilityConsole_GivesAnAbility) {
    ConsoleScene scene;
    scene.Publish();
    const uint32 slot = scene.Actor().slot;
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give(scene.Path(1), " 2.5  Actor ", out);
    });
    CHECK(scene.Said("Actor#{} has {} as ability 1, level 2.5; it is still loading\n", slot,
                     scene.Path(1)));
    scene.Settle();
    // 이미 읽은 에셋이다. id로도 고른다. 레벨은 1이다.
    StringBuilder<> id(scene.world.system);
    id.AppendFormat("{}", PreloadScene::Id(1));
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give(id.View(), "Actor", out);
    });
    CHECK(scene.Said("Actor#{} has {} as ability 2, level 1\n", slot, id.View()));
    CHECK(scene.Abilities().AbilityLevel(AbilityHandle(scene.component, 1)).ValueOr(0.0f) == 2.5f);

    // 쓸 수 없는 수는 Actor의 이름으로 읽지 않는다.
    for (const StringView level : {StringView("nan"), StringView("-inf"), StringView("1e400")}) {
        StringBuilder<> arguments(scene.world.system);
        arguments.AppendFormat("{} Actor", level);
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Give(scene.Path(1), arguments.View(), out);
        });
        CHECK(scene.Said("{} can't be a level\n", level));
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Apply(scene.Path(4), arguments.View(), out);
        });
        CHECK(scene.Said("{} can't be a level\n", level));
    }

    CHECK(!scene.Abilities().HasAbility(AbilityHandle(scene.component, 3)));
}

TEST(AbilityConsole_RefusesAWrongAsset) {
    ConsoleScene scene;
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give(scene.Path(1), "Actor", out);
    });
    CHECK(scene.Said("this world can't load assets\n"));
    scene.Publish();
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give("/Game/Nothing", "Actor", out);
    });
    CHECK(scene.Said("there is no asset \"/Game/Nothing\"\n"));
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give(scene.Path(2), "Actor", out);
    });
    CHECK(scene.Said("\"{}\" is not an ability\n", scene.Path(2)));
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Apply(scene.Path(1), "Actor", out);
    });
    CHECK(scene.Said("\"{}\" is not an effect\n", scene.Path(1)));
    CHECK(scene.EffectCount() == 0);
}

// 시작하지 못하면 까닭을 모두 적는다.
TEST(AbilityConsole_StartsAndCancelsAnAbility) {
    ConsoleScene scene;
    scene.Publish();
    const AbilityHandle dash = scene.GiveDash();
    StringBuilder<> name(scene.world.system);
    name.Append(scene.Path(1));
    const auto activate = [&](StringView ability) noexcept {
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Activate(ability, "Actor", out);
        });
    };
    const auto cancel = [&]() noexcept {
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Cancel("1", "Actor", out);
        });
    };
    cancel();
    CHECK(scene.Said("nothing of {} was cancelled\n", name.View()));
    activate("1");
    CHECK(scene.Said("{} started\n", name.View()) && scene.Abilities().IsAbilityActive(dash));
    activate(name.View());
    CHECK(scene.Mentions("didn't start: AlreadyActive\n"));
    CHECK(scene.Mentions("(ability 1) can't start: AlreadyActive\n"));
    CHECK(scene.Mentions("  BLOCKED it is already running\n"));
    cancel();
    CHECK(scene.Said("{} was cancelled\n", name.View()) &&
          !scene.Abilities().IsAbilityActive(dash));
    // 없는 번호를 이름의 일부로 읽지 않는다. 이름에는 0이 많다.
    activate("0");
    CHECK(scene.Said("there is no ability \"0\"\n"));
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Why("Sprint", "Actor", out);
    });
    CHECK(scene.Said("there is no ability \"Sprint\"\n"));
    scene.Say(
        [](AbilityConsole& it, StringBuilderBase& out) noexcept { it.Why("1", "Actor", out); });
    CHECK(scene.Mentions("(ability 1) can start\n"));
}

// 시작하는 사이에 끝난 능력은 다시 물으면 막는 것이 없다.
TEST(AbilityConsole_TellsThatTheStartWasStopped) {
    ConsoleScene scene;
    scene.Publish();
    const AbilityHandle dash = scene.GiveDash();
    auto watcher = AbilitySystemComponent::AbilityWatcher::TryCreate(
        scene.world.system, [&](const AbilityEvent& event) noexcept {
            if (event.kind == AbilityEventKind::Activated) {
                CHECK(scene.Abilities().CancelAbility(dash));
            }
        });
    REQUIRE(watcher);
    const auto watch = scene.Abilities().WatchAbilities(Move(watcher.Value()));
    REQUIRE(watch);
    scene.Say([](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Activate("1", "Actor", out);
    });
    CHECK(scene.Said("{} didn't start: Cancelled\n"
                     "nothing blocks it now, so something stopped it while it was starting\n",
                     scene.Path(1)));
}

// 이름의 일부로도 고른다. 여럿이면 번호와 함께 적는다.
TEST(AbilityConsole_ChoosesByAPartOfTheName) {
    ConsoleScene scene;
    (void)scene.assets.Definition();
    scene.Publish();
    (void)scene.GiveDash();
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give(scene.Path(5), "Actor", out);
    });
    scene.Settle();
    StringBuilder<> first(scene.world.system);
    first.Append(scene.Path(1));
    StringBuilder<> second(scene.world.system);
    second.Append(scene.Path(5));
    const auto why = [&](StringView ability) noexcept {
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Why(ability, "Actor", out);
        });
    };
    // 경로의 마지막 조각이다.
    StringBuilder<> last(scene.world.system);
    last.AppendFormat("p{}", EffectScene::FirstPackage + 5);
    why(last.View());
    CHECK(scene.Mentions("(ability 2) can start\n"));
    last.Clear();
    last.AppendFormat("me/P{}", EffectScene::FirstPackage + 1);
    why(last.View());
    CHECK(scene.Mentions("(ability 1) can start\n"));
    why("game/p");
    CHECK(scene.Said("more than one ability matches \"game/p\", so choose one of these:\n"
                     "  1 {}\n  2 {}\n",
                     first.View(), second.View()));
    // 온 이름이 같으면 일부만 같은 것은 보지 않지만, 같은 능력이 둘이면 번호로 골라야 한다.
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Give(scene.Path(1), "Actor", out);
    });
    why(first.View());
    CHECK(scene.Said("more than one ability matches \"{}\", so choose one of these:\n"
                     "  1 {}\n  3 {}\n",
                     first.View(), first.View(), first.View()));
}

// --- 효과 ---

// 읽은 다음에 걸고, 이미 읽은 것은 바로 건다.
TEST(AbilityConsole_AppliesAnEffectWhenItIsLoaded) {
    ConsoleScene scene;
    AbilityLogs logs;
    scene.Publish();
    const auto apply = [&](StringView arguments) noexcept {
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Apply(scene.Path(4), arguments, out);
        });
    };
    apply("Actor");
    CHECK(scene.Said("{} is loading; the result goes to the log\n", scene.Path(4)));
    scene.console.Update();
    CHECK(scene.EffectCount() == 0);
    scene.Settle();
    CHECK(scene.EffectCount() == 0);
    // World의 Tick이 건다.
    REQUIRE(scene.world.Frame());
    CHECK(scene.EffectCount() == 1);
    CHECK(scene.world.Current(scene.component, scene.keys.maxHealth) == 125.0f);
    // 한 번만 건다.
    REQUIRE(scene.world.Frame());
    CHECK(scene.EffectCount() == 1);
    apply("3 Actor");
    CHECK(scene.Said("Actor#{}: {} was applied at level 3 as effect 2\n", scene.Actor().slot,
                     scene.Path(4)));
    CHECK(scene.EffectCount() == 2);

    scene.Say(
        [](AbilityConsole& it, StringBuilderBase& out) noexcept { it.Remove("2", "Actor", out); });
    CHECK(scene.Mentions("was removed\n") && scene.EffectCount() == 1);
    scene.Say(
        [](AbilityConsole& it, StringBuilderBase& out) noexcept { it.Remove("2", "Actor", out); });
    CHECK(scene.Said("there is no effect \"2\"\n") && scene.EffectCount() == 1);
    CHECK(logs.Took(0));
}

// 읽는 동안 대상이나 World가 떠나면 걸지 않고 알린다.
TEST(AbilityConsole_DropsAnEffectWithoutATarget) {
    ConsoleScene scene;
    (void)scene.AddMaxHealth(1.0f, EffectDurationPolicy::Infinite);
    (void)scene.AddMaxHealth(1.0f, EffectDurationPolicy::Infinite);
    AbilityLogs logs;
    scene.Publish();
    const auto apply = [&]() noexcept {
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.Apply(scene.Path(4), "Actor", out);
        });
    };
    const uint32 slot = scene.Actor().slot;
    apply();
    REQUIRE(scene.world.world->DestroyActor(scene.Actor()));
    REQUIRE(scene.world.Frame());
    scene.Settle();
    (void)logs.Took(0);
    scene.console.Update();
    StringBuilder<> expected(scene.world.system);
    expected.AppendFormat("{} is not applied, because gone#{} left the world", scene.Path(4), slot);
    CHECK(logs.Took(0, 1, expected.View()));

    // 컴포넌트만 사라졌다.
    scene.component = scene.world.MakeWith<TestVitalsSet>();
    const uint32 stays = scene.Actor().slot;
    StringBuilder<> other(scene.world.system);
    other.Append(scene.Path(5));
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Apply(other.View(), "Actor", out);
    });
    CHECK(scene.Mentions("is loading"));
    REQUIRE(scene.world.world->DestroyComponent(scene.component));
    REQUIRE(scene.world.Frame());
    scene.Settle();
    (void)logs.Took(0);
    scene.console.Update();
    expected.Clear();
    expected.AppendFormat("{} is not applied, because Actor#{} has no ability system any more",
                          other.View(), stays);
    CHECK(logs.Took(0, 1, expected.View()));

    scene.component = scene.world.MakeWith<TestVitalsSet>();
    StringBuilder<> third(scene.world.system);
    third.Append(scene.Path(6));
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        StringBuilder<> actor(scene.world.system);
        actor.AppendFormat("#{}", scene.Actor().slot);
        it.Apply(third.View(), actor.View(), out);
    });
    CHECK(scene.Mentions("is loading"));
    scene.console.Close(*scene.world.world);
    CHECK(logs.Took(0, 1, "is not applied, because the world closed"));
    scene.Settle();
    scene.console.Open(*scene.world.world);
    scene.console.Update();
    CHECK(scene.EffectCount() == 0 && logs.Took(0));
}

TEST(AbilityConsole_ReportsAnEffectThatCannotLoad) {
    ConsoleScene scene;
    AbilityLogs logs;
    // 기간이 없는 Timed다.
    scene.assets.Edit(scene.assets.Effect()).durationPolicy = EffectDurationPolicy::Timed;
    scene.Publish();
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Apply(scene.Path(5), "Actor", out);
    });
    scene.Settle();
    // 효과의 잘못 하나와 읽지 못했다는 것이다.
    CHECK(logs.Took(2));
    // World의 Tick이 결과를 알린다.
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(0, 1, "is not applied, because it couldn't be loaded (InvalidArgument)"));
    CHECK(scene.EffectCount() == 0);
}

TEST(AbilityConsole_TellsWhyAnEffectWasRefused) {
    ConsoleScene scene;
    const ObjectHandle picky = scene.assets.Effect();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(picky).application.required,
                        "Team");
    scene.Publish();
    const AbilityTemplateLease lease = scene.Preload(scene.component, PreloadScene::Id(5));
    scene.Settle();
    scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
        it.Apply(scene.Path(5), "Actor", out);
    });
    CHECK(scene.Said("Actor#{}: {} was refused: Rule\n", scene.Actor().slot, scene.Path(5)));
}

// --- 수치 ---

TEST(AbilityConsole_ChangesTheBaseOfAnAttribute) {
    ConsoleScene scene;
    const auto set = [&](StringView attribute, float value) noexcept {
        scene.Say([&](AbilityConsole& it, StringBuilderBase& out) noexcept {
            it.SetAttribute(attribute, value, "Actor", out);
        });
    };
    set("mana", 20.0f);
    CHECK(scene.Said("TestVitalsSet.mana is 20 (base 20)\n") && scene.Mana() == 20.0f);
    // maxHealth에도 든 이름이지만 필드의 이름이 같은 것을 고른다. 묶음이 최대로 자른다.
    set("Health", 400.0f);
    CHECK(scene.Said("TestVitalsSet.health is 100 (base 100)\n"));
    set("testvitalsset.maxhealth", 150.0f);
    CHECK(scene.Said("TestVitalsSet.maxHealth is 150 (base 150)\n"));
    set("ealth", 1.0f);
    CHECK(scene.Mentions("more than one attribute matches \"ealth\", so choose one of these:\n"));
    CHECK(scene.Mentions("  TestVitalsSet.health\n") &&
          scene.Mentions("  TestVitalsSet.maxHealth\n"));
    set("armor", 1.0f);
    CHECK(scene.Said("there is no attribute \"armor\"\n"));
}

// --- 콘솔 ---

// 출시 빌드에는 치트 명령이 없으므로 시험할 것도 없다. 아래의 치트를 쓰는 시험이 모두 그렇다.
TEST(AbilityConsole_CommandsReachTheConsole) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    ConsoleScene scene;
    scene.Publish();
    (void)scene.GiveDash();
    ConsoleLine line(scene.world.system);
    CHECK(line.Run("game.abilities.list") == "no game is running\n");
    REQUIRE(detail::BindAbilityCommands(line.context, scene.console));
    CHECK(line.Run("game.abilities.list").Contains("abilities 1, effects 0"));
    CHECK(line.Run("game.abilities.dump Actor").StartsWith("owner Actor#"));
    CHECK(line.Run("game.abilities.why 1 Actor").Contains("(ability 1) can start"));
    CHECK(line.Run("game.abilities.set_attribute mana 30 Actor") ==
          "TestVitalsSet.mana is 30 (base 30)\n");
    CHECK(scene.Mana() == 30.0f);
    CHECK(line.Run("game.abilities.activate 1 Actor").Contains(" started\n"));
    CHECK(line.Run("game.abilities.cancel 1 Actor").Contains(" was cancelled\n"));
    StringBuilder<> command(scene.world.system);
    command.AppendFormat("game.abilities.give {} 2 Actor", scene.Path(1));
    CHECK(line.Run(command.View()).Contains("as ability 2, level 2"));
    command.Clear();
    command.AppendFormat("game.abilities.apply {} Actor", scene.Path(4));
    CHECK(line.Run(command.View()).Contains("is loading"));
    CHECK(line.Run("game.abilities.remove 7 Actor").Contains("there is no effect \"7\""));

    // 다른 콘솔이 묶였으면 풀지 않는다.
    AbilityConsole other(scene.world.system);
    detail::UnbindAbilityCommands(line.context, other);
    CHECK(line.Run("game.abilities.list").Contains("abilities 2"));
    detail::UnbindAbilityCommands(line.context, scene.console);
    CHECK(line.Run("game.abilities.list") == "no game is running\n");
}

// 치트를 켜면 비용과 대기를 보지도 내지도 않는다.
TEST(AbilityConsole_IgnoresTheCostAndTheCooldown) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    ConsoleScene scene;
    scene.Publish();
    const AbilityHandle dash = scene.GiveDash();
    ConsoleLine line(scene.world.system);
    const auto commits = [&]() noexcept {
        AbilitySystemComponent& abilities = scene.Abilities();
        const auto started = abilities.TryActivate(dash);
        if (!started || !started.Value().IsStarted()) {
            return false;
        }

        const bool committed =
            scene.world.Get<ability_test::TestAbility>(abilities.AbilityObject(dash)).Commit();
        return abilities.CancelAbility(dash).IsOk() && committed;
    };
    const auto asks = [&]() noexcept { return scene.Abilities().CanActivate(dash).Value(); };
    (void)line.Run("game.abilities.ignore_cost true");
    CHECK(commits() && scene.Mana() == StartMana);
    // 대기는 걸렸다.
    CHECK(asks() == AbilityFailure::Cooldown && !commits());
    (void)line.Run("game.abilities.ignore_cooldown true");
    CHECK(commits() && scene.Mana() == StartMana && scene.EffectCount() == 1);
    StringBuilder<> why(scene.world.system);
    REQUIRE(scene.Abilities().ExplainActivation(dash, why));
    CHECK(why.View().Contains("  ok      cooldown: ignored by game.abilities.ignore_cooldown\n"
                              "  ok      cost: ignored by game.abilities.ignore_cost\n"));
    // 비용만 다시 본다.
    (void)line.Run("game.abilities.ignore_cost false");
    CHECK(commits() && scene.Mana() == StartMana - CostMana && scene.EffectCount() == 1);
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 1.0f));
    CHECK(asks() == AbilityFailure::Cost);
    (void)line.Run("game.abilities.ignore_cost true");
    (void)line.Run("game.abilities.ignore_cooldown false");
    CHECK(asks() == AbilityFailure::Cooldown);
    REQUIRE(scene.world.Frame(CooldownSeconds + 1.0));
    CHECK(asks() == AbilityFailure::None);
}

// 비용을 무시하면 능력이 짠 비용도 묻거나 내지 않는다. 하나씩 내는 것도 무시한다(ABD18).
TEST(AbilityConsole_IgnoresTheExtraCostAndSinglePayments) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    ConsoleScene scene;
    scene.Publish();
    const AbilityHandle dash = scene.GiveDash();
    ConsoleLine line(scene.world.system);
    uint32 asked = 0;
    uint32 paid = 0;
    auto affords = decltype(scene.probe.affordsExtra)::TryCreate(scene.world.system,
                                                                 [&](const TestAbility&) noexcept {
                                                                     ++asked;
                                                                     return false;
                                                                 });
    auto pay = decltype(scene.probe.payExtra)::TryCreate(scene.world.system,
                                                         [&](TestAbility&) noexcept { ++paid; });
    REQUIRE(affords && pay);
    scene.probe.affordsExtra = Move(affords.Value());
    scene.probe.payExtra = Move(pay.Value());
    AbilitySystemComponent& abilities = scene.Abilities();
    CHECK(abilities.CanActivate(dash).Value() == AbilityFailure::Cost && asked == 1);
    (void)line.Run("game.abilities.ignore_cost true");
    const auto started = abilities.TryActivate(dash);
    REQUIRE(started && started.Value().IsStarted());
    TestAbility& object = scene.world.Get<TestAbility>(abilities.AbilityObject(dash));
    CHECK(object.CommitCost() && object.Commit() && scene.Mana() == StartMana);
    CHECK(asked == 1 && paid == 0 && scene.EffectCount() == 1);
    (void)line.Run("game.abilities.ignore_cooldown true");
    CHECK(object.CommitCooldown() && scene.EffectCount() == 1);
    (void)line.Run("game.abilities.ignore_cooldown false");
    CHECK(!object.CommitCooldown());
    (void)line.Run("game.abilities.ignore_cost false");
    CHECK(!object.CommitCost() && asked == 2 && paid == 0 && scene.Mana() == StartMana);
    scene.probe.affordsExtra.Reset();
    scene.probe.payExtra.Reset();
}

// 엔진의 게임에서는 모듈이 올린 Subsystem이 명령을 World에 잇는다. 대상을 쓰지 않으면 첫 로컬
// 플레이어다.
TEST(AbilityConsole_FollowsTheGame) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    PreloadScene cooked;
    cooked.Publish();
    ConsoleLine line(cooked.world.system);
    {
        ConsoleGame game(cooked, line.context);
        CHECK(line.Run("game.abilities.list") == "no Actor has an ability system\n");
        CHECK(line.Run("game.abilities.dump").Contains("there is no local player with an ability"));
        // Pawn에 없으면 PlayerState의 것이고, 있으면 Pawn의 것이다.
        (void)game.AddVitals(game.playerState);
        CHECK(line.Run("game.abilities.dump").StartsWith("owner PlayerState#"));
        const ObjectHandle own = game.AddVitals(game.pawn);
        CHECK(!line.Run("game.abilities.dump").StartsWith("owner PlayerState#"));
        CHECK(line.Run("game.abilities.set_attribute mana 5") ==
              "TestVitalsSet.mana is 5 (base 5)\n");
        const auto changed = game.World().With<AbilitySystemComponent>(
            own, [&](AbilitySystemComponent& abilities) noexcept {
                const auto mana = abilities.Attribute(cooked.keys.mana);
                return mana.HasValue() ? mana.Value().baseValue : 0.0f;
            });
        CHECK(changed && changed.Value() == 5.0f);
        REQUIRE(game.game.engine->RunFrame());
    }

    CHECK(line.Run("game.abilities.list") == "no game is running\n");
}

// 콘솔로 건 효과를 들은 게임이 맵을 바꾼다. 읽느라 늦게 건 것도 같다.
TEST(AbilityConsole_AnAppliedEffectMayOpenAMap) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    for (const bool opens : {true, false}) {
        PreloadScene cooked;
        (void)cooked.AddMaxHealth(25.0f, EffectDurationPolicy::Infinite);
        cooked.Publish();
        ConsoleLine line(cooked.world.system);
        ConsoleGame game(cooked, line.context);
        const ObjectHandle component = game.AddVitals(game.pawn);
        uint32 applied = 0;
        auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
            cooked.world.system, [&](const AbilityEffectEvent& event) noexcept {
                if (event.kind != AbilityEffectEventKind::Applied) {
                    return;
                }

                ++applied;
                MapDesc next;
                next.name = "Next";
                next.populate = opens ? nullptr : &RefuseToPopulate;
                CHECK(game.game.client->WithInstance(
                    [&](GameInstance& instance) noexcept { return instance.OpenWorld(next); }));
            });
        REQUIRE(watcher);
        const auto watch = game.World().With<AbilitySystemComponent>(
            component, [&](AbilitySystemComponent& abilities) noexcept {
                return abilities.WatchEffects(Move(watcher.Value()));
            });
        REQUIRE(watch);
        StringBuilder<> command(cooked.world.system);
        command.AppendFormat("game.abilities.apply /Game/P{}", EffectScene::FirstPackage + 1);
        CHECK(line.Run(command.View()).Contains("is loading"));
        cooked.Settle();
        CHECK(applied == 0);
        REQUIRE(game.game.engine->RunFrame());
        CHECK(applied == 1);
        // 맵은 다음 프레임에 바뀐다.
        (void)game.game.engine->RunFrame();
        CHECK(applied == 1 && game.HasWorld() == opens);
        CHECK(line.Run("game.abilities.list") ==
              (opens ? StringView("no Actor has an ability system\n")
                     : StringView("no game world is open\n")));
    }
}

// 규칙을 정하지 않는 클라이언트는 보기만 한다.
TEST(AbilityConsole_OnlyTheAuthorityChanges) {
    PreloadScene cooked;
    cooked.Publish();
    ai_cooked::AiAssetWorld game(&cooked.assets.env.allocator);
    game.game.netMode = NetMode::Client;
    game.subsystems[1] = AbilityWorldSubsystem::Type();
    game.config.registerModuleTypes = &RegisterAbilityFixtures;
    REQUIRE(game.Start(*cooked.cooked.manager));
    World& world = game.Current();
    const auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    (void)AddAbilities(world, actor.Value(), Span<const SetSpec>(&vitals, 1));
    AbilityConsole console(cooked.world.system);
    console.Open(world);
    StringBuilder<> name(cooked.world.system);
    name.AppendFormat("#{}", actor.Value().slot);
    StringBuilder<TextBytes> text(cooked.world.system);
    console.Dump(name.View(), text);
    CHECK(text.View().StartsWith("owner Actor#"));
    text.Clear();
    console.SetAttribute("mana", 5.0f, name.View(), text);
    StringBuilder<> expected(cooked.world.system);
    expected.AppendFormat("Actor{} belongs to the server, so run this command there\n",
                          name.View());
    CHECK(text.View() == expected.View());
    console.Close(world);
}

} // namespace ability_console_tests_file

} // namespace rocks::test
