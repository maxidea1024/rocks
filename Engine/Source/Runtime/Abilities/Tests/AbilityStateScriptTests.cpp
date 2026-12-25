#include "../Private/Script/AbilityStateText.h"
#include "AbilitySystemScriptTestSupport.h"

#include <Abilities/Script/AbilityRestore.generated.h>
#include <Abilities/Script/AbilityRestore.h>
#include <Abilities/Script/AbilityStateData.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>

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
    // World와 함께 저장할 수 있다.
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
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(keeper, 5) && scene.MaxHealth() == 100.0f);
    REQUIRE(scene.world.Frame());
    CHECK(scene.Checked(keeper, 9) && scene.IntIs(keeper, "Keeper.Finishes", 1));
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
