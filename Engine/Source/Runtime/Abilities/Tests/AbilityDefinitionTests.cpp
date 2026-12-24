#include "AbilityEffectTestSupport.h"

#include <AbilitiesTestFixtures/TestAbility.generated.h>
#include <AbilitiesTestFixtures/TestAbility.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Base/InitializerList.h>

#include <cstdio>

// 능력 정의의 검사와 실행 사본이다(Docs/Design/Abilities 6.1절).
namespace rocks::test {

namespace ability_definition_tests_file {

namespace {

using abilities_fixture::TestAbility;
using ability_test::AbilityLogs;
using ability_test::EffectScene;
using ability_test::TestVitalsSet;

using Issue = AbilityDefinitionIssue;
using Kind = AbilityDefinitionIssue::Kind;
using Part = AbilityDefinitionIssue::Part;

// 사전에 없는 태그다.
constexpr tags::Tag MissingTag{Guid{0x4142494c00000000ull, 0x1ull}};
constexpr TypeId MissingClass{0x4142494c00000000ull, 0x2ull};

// definition의 잘못이 정확히 expected인지다.
bool HasIssues(EffectScene& scene, ObjectHandle definition,
               std::initializer_list<Issue> expected) noexcept {
    const Array<Issue> issues = scene.DefinitionIssues(definition);
    bool matched = issues.Size() == expected.size();
    usize index = 0;
    for (const Issue& issue : expected) {
        matched = matched && issues[index] == issue;
        ++index;
    }

    if (!matched) {
        for (const Issue& issue : issues) {
            printf("  %s (%s %u)\n", DescribeAbilityDefinitionIssue(issue.kind),
                   AbilityDefinitionPartName(issue.part), issue.item);
        }
    }

    return matched;
}

} // namespace

TEST(AbilityDefinition_ReadsEveryField) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.instancing = AbilityInstancing::PerActor;
    data.retrigger = true;
    data.passive = true;
    scene.AddTag(data.abilityTags, "Ability.Dash");
    scene.AddTag(data.cancelAbilities, "Ability");
    scene.AddTag(data.blockAbilities, "Team");
    scene.AddTag(data.ownedTags, "State.Rooted");
    scene.AddTag(data.activation.required, "Team");
    scene.AddTag(data.activation.ignored, "State.Stunned");
    REQUIRE(scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32)
                .SetInt64("power", 7));
    CHECK(HasIssues(scene, definition, {}));

    const auto built = scene.BuildDefinition(definition);
    REQUIRE(built);
    const AbilityTemplateSet& set = *built.Value();
    REQUIRE(set.Ability() != nullptr);
    CHECK(set.Effects().IsEmpty() && set.TagEffects().IsEmpty());
    const AbilityDefinitionTemplate& made = *set.Ability();
    CHECK(made.asset == asset_test::FixedId(EffectScene::FirstPackage + 1));
    CHECK(!made.name.IsEmpty() && made.ability == TypeIdOf<TestAbility>());
    CHECK(made.instancing == AbilityInstancing::PerActor && made.retrigger && made.passive);
    const auto only = [&](const tags::TagIdSet& tags, StringView name) noexcept {
        return tags.Count() == 1 && tags.HasExact(scene.dictionary.Find(name));
    };
    CHECK(only(made.abilityTags, "Ability.Dash") && only(made.cancelAbilities, "Ability"));
    CHECK(only(made.blockAbilities, "Team") && only(made.ownedTags, "State.Rooted"));
    CHECK(only(made.activation.Required(), "Team"));
    CHECK(only(made.activation.Ignored(), "State.Stunned"));
    const auto power = made.parameters.GetInt64("power");
    CHECK(power && power.Value() == 7);
    CHECK(logs.Took(0));

    // 효과로 만든 사본에는 능력이 없다.
    CHECK(scene.Built(scene.Effect())->Ability() == nullptr);
}

TEST(AbilityDefinition_ChecksTheClass) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.ability = {};
    CHECK(HasIssues(scene, definition, {{Kind::MissingClass, Part::Ability}}));
    data.ability = ClassRef<Ability>(MissingClass);
    CHECK(HasIssues(scene, definition, {{Kind::UnknownClass, Part::Ability}}));
    data.ability = ClassRef<Ability>(TypeIdOf<TestVitalsSet>());
    CHECK(HasIssues(scene, definition, {{Kind::NotAnAbility, Part::Ability}}));
    data.ability = ClassRef<Ability>::Of<Ability>();
    CHECK(HasIssues(scene, definition, {{Kind::AbstractClass, Part::Ability}}));
}

TEST(AbilityDefinition_ChecksTheParameters) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    (void)scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32);
    (void)scene.AddParameter(definition, "label", PropertyBagPropertyType::Name);
    CHECK(HasIssues(scene, definition, {}));
    // 묶음은 이름의 대소문자를 가리지 않아 첫 값의 이름이 바뀌고, 필드의 이름은 가린다. 객체를
    // 가리키는 값은 필드가 있어도 받지 않는다.
    (void)scene.AddParameter(definition, "Power", PropertyBagPropertyType::Int32);
    (void)scene.AddParameter(definition, "endsAtOnce", PropertyBagPropertyType::String);
    (void)scene.AddParameter(definition, "target", PropertyBagPropertyType::Object,
                             TypeIdOf<TestAbility>());
    CHECK(HasIssues(scene, definition,
                    {{Kind::UnknownParameter, Part::Parameters, 0},
                     {Kind::ParameterType, Part::Parameters, 2},
                     {Kind::ParameterObject, Part::Parameters, 3}}));
}

TEST(AbilityDefinition_ChecksTheTags) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    for (tags::TagSet* const set : {&data.abilityTags, &data.cancelAbilities, &data.blockAbilities,
                                    &data.ownedTags, &data.activation.required}) {
        REQUIRE(set->tags.TryPushBack(MissingTag));
    }

    CHECK(HasIssues(scene, definition,
                    {{Kind::UnknownTag, Part::AbilityTags},
                     {Kind::UnknownTag, Part::CancelAbilities},
                     {Kind::UnknownTag, Part::BlockAbilities},
                     {Kind::UnknownTag, Part::OwnedTags},
                     {Kind::UnknownTag, Part::Activation}}));
}

TEST(AbilityDefinition_ChecksTheActivation) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.instancing = AbilityInstancing::PerExecution;
    CHECK(HasIssues(scene, definition, {}));
    data.retrigger = true;
    // 식 없이 태그만 있는 질의다.
    REQUIRE(data.activation.query.tags.TryPushBack(scene.Tag("Team")));
    CHECK(HasIssues(scene, definition,
                    {{Kind::MalformedTagQuery, Part::Activation},
                     {Kind::RetriggerPerExecution, Part::Activation}}));
}

// 잘못마다 Error 한 줄이고 사본을 만들지 않는다.
TEST(AbilityDefinition_BrokenOnesAreNotBuilt) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.instancing = AbilityInstancing::PerExecution;
    data.retrigger = true;
    (void)scene.AddParameter(definition, "speed", PropertyBagPropertyType::Float32);
    CHECK(scene.BuildDefinition(definition).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(2, 0, "retrigger needs an ability with one object per actor (activation 0)"));
}

TEST(AbilityDefinition_NeedsADefinition) {
    EffectScene scene;
    CHECK(scene.BuildDefinition(scene.Effect()).Error() == ErrorCode::TypeMismatch);
    Array<Issue> issues(scene.env.allocator);
    CHECK(ValidateAbilityDefinition(scene.assets, scene.access, scene.Effect(), scene.dictionary,
                                    issues)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(issues.IsEmpty());
}

TEST(AbilityDefinition_BuildSurvivesOutOfMemory) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    scene.AddTag(data.abilityTags, "Ability.Dash");
    scene.AddTag(data.ownedTags, "State.Rooted");
    scene.AddTag(data.activation.required, "Team");
    (void)scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32);
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const auto built = scene.BuildDefinition(definition);
        finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        CHECK(finished ? built.IsOk() : built.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0u : 1u;
        REQUIRE(built || built.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(failures > 3);
}

} // namespace ability_definition_tests_file
} // namespace rocks::test
