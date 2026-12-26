#include "AbilityTestSupport.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Core/Containers/Array.h>

// 서로 기대는 수치를 다시 세는 시험이다(Docs/Design/Abilities 2.4절).
namespace rocks::test {

namespace attribute_solver_tests_file {

namespace {

using namespace ability_test;
using abilities_fixture::TestPowerSet;

struct PowerKeys {
    AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
    AttributeKey attack = AttributeKey::Of<TestPowerSet>("attack");
    AttributeKey damage = AttributeKey::Of<TestPowerSet>("damage");
};

// 수치 하나를 읽어 scale을 곱한 만큼을 다른 수치에 더하는 의존이다.
class ScaledLink final : public detail::IAttributeDependent {
public:
    // from이 바뀔 때마다 to를 고친다. 처음에는 아무것도 더하지 않는다.
    bool Connect(AbilityScene& scene, ObjectHandle reader, const AttributeKey& from,
                 ObjectHandle target, const AttributeKey& to, float factor) noexcept {
        auto read = scene.State(reader).Attributes().FindOrAdd(from);
        auto write = scene.State(target).Attributes().FindOrAdd(to);
        if (!read || !write) {
            return false;
        }

        source = read.Value();
        output = write.Value();
        scale = factor;
        auto added = output->table->AddContribution(*output, {});
        if (!added || !source->dependents.TryPushBack(this)) {
            return false;
        }

        id = added.Value();
        return true;
    }

    void Disconnect() noexcept {
        for (usize index = 0; index < source->dependents.Size(); ++index) {
            if (source->dependents[index] == this) {
                CHECK(source->dependents.TryRemoveAt(index));
                break;
            }
        }

        output->table->RemoveContribution(*output, id);
    }

    Result<void> CollectOutputs(Array<detail::AttributeNode*>& out) const noexcept override {
        return out.TryPushBack(output);
    }

    void Refresh() noexcept override {
        ++refreshes;
        output->table->UpdateContribution(*output, id, source->value.currentValue * scale, true);
    }

    Result<void> Describe(StringBuilderBase& out) const noexcept override {
        return out.TryAppend("link");
    }

    detail::AttributeNode* source = nullptr;
    detail::AttributeNode* output = nullptr;
    uint64 id = 0;
    float scale = 0.0f;
    uint32 refreshes = 0;
};

} // namespace

// 힘 → 공격 → 피해와 힘 → 피해가 함께 있다. 피해는 공격을 다시 센 뒤에 한 번만 센다.
TEST(AttributeSolver_Diamond) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle component = scene.MakeWith<TestPowerSet>();
    ScaledLink direct;
    ScaledLink first;
    ScaledLink second;
    REQUIRE(direct.Connect(scene, component, keys.strength, component, keys.damage, 0.5f));
    REQUIRE(first.Connect(scene, component, keys.strength, component, keys.attack, 2.0f));
    REQUIRE(second.Connect(scene, component, keys.attack, component, keys.damage, 1.0f));

    uint32 notices = 0;
    float seen = 0.0f;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.system, [&](const AttributeChange& change) noexcept {
            ++notices;
            seen = change.now;
        });
    REQUIRE(function);
    AbilitySystemComponent& abilities = scene.Abilities(component);
    const auto watch = abilities.WatchAttribute(keys.damage, Move(function.Value()));
    REQUIRE(watch);
    REQUIRE(abilities.SetAttributeBase(keys.strength, 20.0f));
    CHECK(scene.Current(component, keys.attack) == 40.0f);
    CHECK(scene.Current(component, keys.damage) == 50.0f);
    CHECK(direct.refreshes == 1 && first.refreshes == 1 && second.refreshes == 1);
    CHECK(notices == 1 && seen == 50.0f);

    // 가운데 수치만 바꾸면 그 뒤만 다시 센다.
    REQUIRE(abilities.SetAttributeBase(keys.attack, 1.0f));
    CHECK(scene.Current(component, keys.damage) == 51.0f);
    CHECK(direct.refreshes == 1 && first.refreshes == 1 && second.refreshes == 2);
    second.Disconnect();
    REQUIRE(scene.State(component).Attributes().Settle());
    CHECK(scene.Current(component, keys.damage) == 10.0f);
}

// 고리는 닫는 의존 하나가 앞의 크기를 그대로 쓴다. 같은 고리는 한 번만 알린다.
TEST(AttributeSolver_CycleIsReportedOnce) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle component = scene.MakeWith<TestPowerSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    ScaledLink forward;
    ScaledLink back;
    REQUIRE(forward.Connect(scene, component, keys.attack, component, keys.damage, 2.0f));
    REQUIRE(back.Connect(scene, component, keys.damage, component, keys.attack, 1.0f));
    REQUIRE(abilities.SetAttributeBase(keys.attack, 3.0f));
    CHECK(logs.Took(1, 0,
                    "rocks::abilities_fixture::TestPowerSet.attack -> link -> "
                    "rocks::abilities_fixture::TestPowerSet.damage -> link -> "
                    "rocks::abilities_fixture::TestPowerSet.attack"));
    CHECK(scene.Current(component, keys.attack) == 3.0f);
    CHECK(scene.Current(component, keys.damage) == 6.0f);
    CHECK(forward.refreshes == 1 && back.refreshes == 0);
    REQUIRE(abilities.SetAttributeBase(keys.attack, 4.0f));
    CHECK(scene.Current(component, keys.damage) == 8.0f && logs.Took(0));

    // 고리가 풀렸다가 다시 생기면 다시 알린다.
    back.Disconnect();
    REQUIRE(abilities.SetAttributeBase(keys.attack, 5.0f));
    CHECK(scene.Current(component, keys.damage) == 10.0f && logs.Took(0));
    REQUIRE(back.Connect(scene, component, keys.damage, component, keys.attack, 1.0f));
    REQUIRE(abilities.SetAttributeBase(keys.attack, 6.0f));
    CHECK(scene.Current(component, keys.damage) == 12.0f && logs.Took(1, 0, "in a cycle"));
}

// 알린 고리와 의존이 겹쳐도 다른 고리면 따로 알린다.
TEST(AttributeSolver_OverlappingCycleIsReported) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle component = scene.MakeWith<TestPowerSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    ScaledLink forward;
    ScaledLink back;
    ScaledLink again;
    REQUIRE(forward.Connect(scene, component, keys.attack, component, keys.damage, 2.0f));
    REQUIRE(back.Connect(scene, component, keys.damage, component, keys.attack, 1.0f));
    REQUIRE(abilities.SetAttributeBase(keys.attack, 3.0f) && logs.Took(1, 0, "in a cycle"));
    REQUIRE(again.Connect(scene, component, keys.damage, component, keys.attack, 1.0f));
    REQUIRE(abilities.SetAttributeBase(keys.attack, 4.0f));
    CHECK(logs.Took(1, 0, "in a cycle"));
    REQUIRE(abilities.SetAttributeBase(keys.attack, 5.0f) && logs.Took(0));
    CHECK(scene.Current(component, keys.damage) == 10.0f);
}

// 고리에 든 의존도 고리 밖에서 읽는 값이 바뀌면 새로 셈한다.
TEST(AttributeSolver_CycleStillReadsOutside) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle component = scene.MakeWith<TestPowerSet>();
    ScaledLink outside;
    ScaledLink forward;
    ScaledLink back;
    // 힘 → 공격 → 피해 → 공격. outside와 back은 공격을, forward는 피해를 고친다.
    REQUIRE(outside.Connect(scene, component, keys.strength, component, keys.attack, 1.0f));
    REQUIRE(forward.Connect(scene, component, keys.attack, component, keys.damage, 1.0f));
    REQUIRE(back.Connect(scene, component, keys.damage, component, keys.attack, 1.0f));
    // forward가 힘도 읽게 해 고리로 들어가는 의존으로 만든다.
    auto strength = scene.State(component).Attributes().FindOrAdd(keys.strength);
    REQUIRE(strength && strength.Value()->dependents.TryInsert(&forward, 0));
    REQUIRE(scene.Abilities(component).SetAttributeBase(keys.strength, 20.0f));
    CHECK(logs.Took(1, 0, "in a cycle") && forward.refreshes == 1);
    REQUIRE(strength.Value()->dependents.TryRemoveAt(0));
}

// 자기를 바로 읽는 수치도 고리다.
TEST(AttributeSolver_SelfCycle) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle component = scene.MakeWith<TestPowerSet>();
    ScaledLink link;
    REQUIRE(link.Connect(scene, component, keys.attack, component, keys.attack, 1.0f));
    REQUIRE(scene.Abilities(component).SetAttributeBase(keys.attack, 3.0f));
    CHECK(scene.Current(component, keys.attack) == 3.0f && link.refreshes == 0);
    CHECK(logs.Took(1, 0,
                    "rocks::abilities_fixture::TestPowerSet.attack -> link -> "
                    "rocks::abilities_fixture::TestPowerSet.attack"));
}

// 다른 Actor의 수치까지 이어서 세고, 그쪽 감시자에게도 알린다.
TEST(AttributeSolver_AcrossComponents) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle leader = scene.MakeWith<TestPowerSet>();
    const ObjectHandle follower = scene.MakeWith<TestPowerSet>();
    ScaledLink aura;
    ScaledLink own;
    REQUIRE(aura.Connect(scene, leader, keys.strength, follower, keys.attack, 1.0f));
    REQUIRE(own.Connect(scene, follower, keys.attack, follower, keys.damage, 3.0f));
    uint32 notices = 0;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.system, [&](const AttributeChange&) noexcept {
            ++notices;
            // 알릴 때는 양쪽 다 새 값이고 다시 바꿀 수 있다.
            CHECK(scene.Current(leader, keys.strength) == 5.0f);
            CHECK(scene.Current(follower, keys.attack) == 5.0f);
            CHECK(scene.Abilities(follower).SetAttributeBase(keys.strength, 1.0f));
        });
    REQUIRE(function);
    const auto watch =
        scene.Abilities(follower).WatchAttribute(keys.damage, Move(function.Value()));
    REQUIRE(watch);
    REQUIRE(scene.Abilities(leader).SetAttributeBase(keys.strength, 5.0f));
    CHECK(notices == 1 && scene.Current(follower, keys.damage) == 15.0f);
    CHECK(scene.Current(follower, keys.strength) == 1.0f);
    aura.Disconnect();
}

// 읽던 묶음이 없는 동안에는 마지막 크기가 남는다. 다시 붙으면 그 값으로 다시 센다.
TEST(AttributeSolver_MissingSourceKeepsTheMagnitude) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const PowerKeys keys;
    const ObjectHandle source = scene.MakeWith<TestPowerSet>();
    const ObjectHandle target = scene.MakeWith<TestPowerSet>();
    ScaledLink link;
    REQUIRE(link.Connect(scene, source, keys.strength, target, keys.attack, 1.0f));
    REQUIRE(scene.Abilities(source).SetAttributeBase(keys.strength, 7.0f));
    CHECK(scene.Current(target, keys.attack) == 7.0f && link.refreshes == 1);
    REQUIRE(scene.Abilities(source).RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
    CHECK(scene.State(source).Attributes().Settle());
    CHECK(scene.Current(target, keys.attack) == 7.0f && link.refreshes == 1);
    REQUIRE(scene.Abilities(source).AddAttributeSet<TestPowerSet>());
    CHECK(scene.Current(target, keys.attack) == 10.0f && link.refreshes == 2);

    // 바뀌는 쪽의 묶음이 없어도 크기는 새로 정해 두었다가 붙을 때 듣는다.
    REQUIRE(scene.Abilities(target).RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
    REQUIRE(scene.Abilities(source).SetAttributeBase(keys.strength, 12.0f));
    REQUIRE(scene.Abilities(target).AddAttributeSet<TestPowerSet>());
    CHECK(scene.Current(target, keys.attack) == 12.0f);
}

// 순서를 찾다 할당이 실패하면 아무것도 세지 않는다. 다음에 다시 하면 된다.
TEST(AttributeSolver_SurvivesAllocationFailure) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    constexpr uint64 MaxAttempts = 64;
    const PowerKeys keys;
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished && attempt < MaxAttempts; ++attempt) {
        // 작업 배열이 비어 있는 새 컴포넌트에서만 할당한다.
        const ObjectHandle component = scene.MakeWith<TestPowerSet>();
        ScaledLink first;
        ScaledLink second;
        REQUIRE(first.Connect(scene, component, keys.strength, component, keys.attack, 1.0f));
        REQUIRE(second.Connect(scene, component, keys.attack, component, keys.damage, 1.0f));
        detail::AttributeTable& table = scene.State(component).Attributes();
        table.UpdateContribution(*first.output, first.id, 1.0f, true);
        scene.memory.FailOnAttempt(attempt);
        const auto settled = table.Settle();
        finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        if (!settled) {
            ++failures;
            CHECK(settled.Error() == ErrorCode::OutOfMemory);
            CHECK(scene.Current(component, keys.attack) == 0.0f && second.refreshes == 0);
            REQUIRE(table.Settle());
        }

        // 필드에 적다가 실패한 것은 Error를 남기고 앞의 값을 지킨다. 다음에 다시 센다.
        if (!logs.Took(0)) {
            CHECK(settled && scene.Current(component, keys.damage) == 0.0f);
            REQUIRE(table.Settle());
        }

        CHECK(scene.Current(component, keys.attack) == 1.0f);
        CHECK(scene.Current(component, keys.damage) == 1.0f && logs.Took(0));
        REQUIRE(scene.Abilities(component).SetAttributeBase(keys.strength, 4.0f));
        CHECK(scene.Current(component, keys.attack) == 4.0f);
        CHECK(scene.Current(component, keys.damage) == 4.0f);
        REQUIRE(scene.world->DestroyComponent(component));
        REQUIRE(scene.Frame());
    }

    CHECK(finished && failures > 0);
}

} // namespace attribute_solver_tests_file

} // namespace rocks::test
