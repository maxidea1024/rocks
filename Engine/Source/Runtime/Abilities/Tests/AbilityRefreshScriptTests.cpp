#include "AbilityGrantPreloadTestSupport.h"
#include "AbilityScriptTestSupport.h"

#include <Abilities/AbilityInstancing.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// 다시 저장한 Sparks 능력을 받은 능력이 따라가는 시험이다(Docs/Design/Abilities 3.7절).
namespace rocks::test {

namespace ability_refresh_script_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScripts;
using ability_test::AssetVersion;
using ability_test::EffectScene;
using ability_test::GrantPreloadScene;
using ability_test::NamedProgram;
using ability_test::PreloadScene;
using ability_test::TestVitalsSet;

constexpr uint64 Dash = 1;
constexpr int32 NextPower = 7;
constexpr usize ReasonBytes = 256;

constexpr StringView Text =
    R"spark(class Patient : Ability {
    var Power: int32 = 1;
    var Go: bool = false;
    var Late: int32 = 0;

    async fn Wait() {
        while (!Go) {
            await NextTick();
        }

        End();
        // 끝낸 뒤에도 이 조각은 끝까지 간다. 아직 옛 객체다.
        Late = Power;
        End();
    }

    override fn ReceiveActivate() {
        Launch(Wait());
    }
}

class Burst : Ability {
    var Power: int32 = 1;

    async fn Run() {
        for (_ in 0..<6) {
            await NextTick();
        }

        let system = AbilitySystem();
        End();
        // 끝난 객체의 스크립트가 아직 돌고 있다.
        _ = system?.AddLooseTag(Tag("Team"));
    }

    override fn ReceiveActivate() {
        Launch(Run());
    }
}
)spark";

constexpr StringView Names[] = {"Patient",      "Patient.Power", "Patient.Go",
                                "Patient.Late", "Burst",         "Burst.Power"};

constexpr NamedProgram Program{Text, Names};

// 클래스가 className인 능력 정의를 읽고, 그것을 다시 저장할 수 있는 World다.
struct ScriptRefreshScene : AbilityScripts, GrantPreloadScene {
    explicit ScriptRefreshScene(
        StringView usedClass = "Patient",
        AbilityInstancing usedInstancing = AbilityInstancing::PerActor) noexcept
        : AbilityScripts(Program), GrantPreloadScene(Outer(), Subsystems()), className(usedClass),
          instancing(usedInstancing) {
        // 저장하려면 정의가 가리키는 스크립트 클래스가 원본의 Registry에도 있어야 한다.
        if (!AttachTo(world) || !BindTo(sourceSession, assets)) {
            return;
        }

        Define(assets, 1);
        cooked.refreshable = true;
        Publish();
        component = world.MakeWith<TestVitalsSet>();
        ObjectRegistry& registry = cooked.manager->Registry();
        ready = Bind(assetSession, registry, registry.OwnerAccess()) && world.Frame();
    }

    ~ScriptRefreshScene() {
        recording.Reset();
        EndWorld();
        // 에셋이 모두 사라져야 스크립트 클래스를 등록에서 뺄 수 있다.
        if (cooked.manager) {
            ObjectRegistry& registry = cooked.manager->Registry();
            CHECK(cooked.manager->Shutdown());
            CHECK(assetSession.BoundRegistry() == nullptr ||
                  assetSession.ReleaseRegistry(registry));
        }

        Release(sourceSession, assets, cooked);
        if (nextVersion != nullptr) {
            Release(nextSession, nextVersion->assets, nextVersion->cooked);
        }
    }

    // 다음에 저장할 판에 힘이 power인 정의를 만든다. next는 이 장면보다 오래 산다.
    void DefineNext(AssetVersion& next, int32 power) noexcept {
        nextVersion = &next;
        if (!BindTo(nextSession, next.assets)) {
            platform::Fatal("Test script classes could not be bound");
        }

        Define(next.assets, power);
    }

    // 힘이 power인 정의를 만든다.
    void Define(EffectScene& into, int32 power) noexcept {
        const ObjectHandle definition = into.Definition();
        into.EditDefinition(definition).ability =
            ClassRef<rocks::Ability>(program.ClassId(className));
        into.EditDefinition(definition).instancing = instancing;
        if (!into.AddParameter(definition, "Power", PropertyBagPropertyType::Int32)
                 .SetInt64("Power", power)) {
            platform::Fatal("Test parameter could not be set");
        }
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    StringView className;
    AbilityInstancing instancing;
    bool ready = false;
    ObjectHandle component;

private:
    bool Bind(ScriptSession& target, ObjectRegistry& registry,
              const ObjectAccessContext& access) noexcept {
        StringBuilder<ReasonBytes> reason(allocator);
        return target.AddModule(*loaded, reason) &&
               target.BindRegistry(registry, access,
                                   ScriptRegistryContext{nullptr, &world.dictionary}, reason);
    }

    bool BindTo(ScriptSession& target, EffectScene& source) noexcept {
        return Bind(target, source.assets, source.access);
    }

    // source를 끝내고 스크립트 클래스를 뺀다.
    static void Release(ScriptSession& target, EffectScene& source,
                        test::ai_cooked::AiCookedScene& published) noexcept {
        if (target.BoundRegistry() == nullptr) {
            return;
        }

        published.ReleasePackages();
        source.packages.Clear();
        CHECK(source.assets.Shutdown(source.access));
        CHECK(target.ReleaseRegistry(source.assets));
    }

    // 원본 에셋을 만드는 Registry의 session이다. session 하나는 Registry 하나에만 묶인다.
    ScriptSession sourceSession{allocator};
    ScriptSession nextSession{allocator};
    AssetVersion* nextVersion = nullptr;
};

} // namespace

// 스크립트 안에서 끝난 능력은 그 스크립트가 돌아온 뒤에 바뀐다.
TEST(AbilityRefreshScript_ChangesAfterTheScriptReturns) {
    AssetVersion next;
    ScriptRefreshScene scene;
    AbilityLogs logs;
    REQUIRE(scene.ready);
    scene.DefineNext(next, NextPower);
    const auto given = scene.Abilities().GiveAbility(scene.Ability(PreloadScene::Id(Dash)));
    REQUIRE(given);
    scene.Settle();
    const auto started = scene.Abilities().TryActivate(given.Value());
    REQUIRE(started && started.Value().IsStarted());
    const ObjectHandle old = scene.Abilities().AbilityObject(given.Value());
    next.Refresh(scene, Dash);
    REQUIRE(scene.world.Frame());
    REQUIRE(scene.Abilities().AbilityObject(given.Value()) == old);

    scene.SetBool(old, "Patient.Go", true);
    REQUIRE(scene.world.Frame());
    const ObjectHandle made = scene.Abilities().AbilityObject(given.Value());
    CHECK(!(made == old) && !scene.Abilities().IsAbilityActive(given.Value()));
    CHECK(scene.IntIs(made, "Patient.Power", NextPower) && scene.IntIs(made, "Patient.Late", 0));
    // 새 객체로 다시 시작한다.
    const auto again = scene.Abilities().TryActivate(given.Value());
    CHECK(again && again.Value().IsStarted() && logs.Took(0));
}

// 시작마다 객체가 따로여도, 그 객체를 끝낸 스크립트가 돌아온 뒤에 바뀐다.
TEST(AbilityRefreshScript_ExecutionChangesAfterTheScriptReturns) {
    constexpr usize MaxFrames = 20;
    AssetVersion next;
    ScriptRefreshScene scene("Burst", AbilityInstancing::PerExecution);
    AbilityLogs logs;
    REQUIRE(scene.ready);
    scene.DefineNext(next, NextPower);
    const auto given = scene.Abilities().GiveAbility(scene.Ability(PreloadScene::Id(Dash)));
    REQUIRE(given);
    scene.Settle();
    const auto started = scene.Abilities().TryActivate(given.Value());
    REQUIRE(started && started.Value().IsStarted());
    const ObjectHandle old = scene.Abilities().AbilityObject(given.Value());
    ObjectHandle seen;
    auto see = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept {
            seen = scene.Abilities().AbilityObject(given.Value());
        });
    REQUIRE(see);
    const auto watch = scene.Abilities().WatchTag(scene.world.Tag("Team"), TagWatchKind::Presence,
                                                  Move(see.Value()));
    REQUIRE(watch);
    next.Refresh(scene, Dash);
    for (usize frame = 0; frame < MaxFrames && seen.IsNull(); ++frame) {
        REQUIRE(scene.world.Frame());
    }

    CHECK(!old.IsNull() && seen == old);
    const ObjectHandle made = scene.Abilities().AbilityObject(given.Value());
    CHECK(!(made == old) && scene.IntIs(made, "Burst.Power", NextPower) && logs.Took(0));
}

} // namespace ability_refresh_script_tests_file

} // namespace rocks::test
