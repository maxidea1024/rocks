#include "../../../Runtime/Abilities/Tests/AbilityCalculationTestSupport.h"

#include <Abilities/AbilitiesModule.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectRemoveOther.generated.h>
#include <Abilities/EffectRemoveOther.h>
#include <AbilitiesCook/AbilityEffectCook.h>
#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <TargetProfiles/TargetProfile.h>
#include <Tags/Tests/TagsTestSupport.h>

// 능력 효과 쿠킹 처리기의 시험이다(Docs/Design/Abilities 3.6절): 맞는 효과의 쓰기, 잘못의 진단과
// 로그(아무것도 쓰지 않음), 모르는 수치 묶음, 사전이 없을 때, 다른 타입의 대표 에셋, 태그에 딸린
// 키, 등록.
namespace rocks::test {
namespace {
namespace ability_effect_cook_tests_file {

using abilities_fixture::TestEffectRule;
using ability_test::AbilityLogs;
using ability_test::EffectScene;

constexpr StringView EffectAssetPath = "/Game/Fire/Burn";

// 효과 장면의 패키지를 쿠킹 문맥 하나로 쿠킹한다.
struct EffectCookRig {
    explicit EffectCookRig(EffectScene& target) noexcept
        : scene(target), bulk(target.env.allocator), profile(target.env.allocator),
          entry(target.env.allocator), sink(target.env.allocator), processor(target.env.allocator) {
        entry.id = asset_test::FixedId(EffectScene::FirstPackage + 1);
        ready = profile.id.TryAssign("Windows") && entry.path.TryAssign(EffectAssetPath);
        processor.SetTags(&target.dictionary);
    }

    // 처음 만든 패키지를 쿠킹한다.
    Result<void> Cook() noexcept {
        CookContext context;
        context.allocator = &scene.env.allocator;
        context.registry = &scene.assets;
        context.access = scene.access;
        context.package = scene.packages[0].Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &sink;
        context.failure = &failure;
        return processor.Cook(context);
    }

    bool Wrote() const noexcept {
        return sink.Bytes().Size() != 0;
    }

    EffectScene& scene;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    MemoryPackageSink sink;
    AssetDiagnostic failure;
    AbilityEffectCookProcessor processor;
    bool ready = false;
};

// 대상이 State.Rooted일 때만 듣는 변경을 더한다.
void RequireRooted(EffectScene& scene, ObjectHandle effect) noexcept {
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add);
    scene.AddTag(scene.Get<EffectModifier>(modifier).targetTags.required, "State.Rooted");
}

TEST(AbilityEffectCook_WritesAnEffectWithoutProblems) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    scene.SetDuration(effect, 2.0f);
    RequireRooted(scene, effect);
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook());
    CHECK(rig.Wrote() && rig.failure.code == AssetDiagnosticCode::None);
    CHECK(logs.Took(0));
}

// 잘못마다 로그 한 줄이고, 아무것도 쓰지 않는다.
TEST(AbilityEffectCook_StopsAtEveryProblem) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    AbilityEffect& data = scene.Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Timed;
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add);
    scene.Get<EffectModifier>(modifier).attribute.attribute = scene.Text("noSuchAttribute");
    REQUIRE(scene.Issues(effect).Size() == 2);
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    auto cooked = rig.Cook();
    CHECK(!cooked && cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityEffect &&
          rig.failure.error == ErrorCode::InvalidArgument && rig.failure.asset == rig.entry.id);
    CHECK(!rig.Wrote());
    CHECK(logs.Took(2, 0, EffectAssetPath));
}

// 게임 규칙이 스스로 찾은 잘못도 쿠킹에서 드러난다.
TEST(AbilityEffectCook_AsksTheGameRules) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    TestEffectRule& rule = scene.AddRule<TestEffectRule>(effect);
    rule.amount.value = -1.0f;
    {
        EffectCookRig rig(scene);
        REQUIRE(rig.ready);
        CHECK(!rig.Cook());
        CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityEffect && !rig.Wrote());
        CHECK(logs.Took(1, 0, "the amount must not be negative"));
    }

    rule.amount.value = 1.0f;
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));
}

// 하위 객체 안의 질의와 이어지는 효과도 쓴다. 다른 패키지의 효과는 그대로 가리킨다.
TEST(AbilityEffectCook_WritesQueriesAndLinks) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    scene.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    scene.AddTag(scene.AddQuery(scene.AddRule<EffectImmunity>(effect).queries).assetTags.required,
                 "Team");
    EffectAdditional& rule = scene.AddRule<EffectAdditional>(effect);
    (void)scene.AddLink(rule, scene.Effect());
    scene.Append<EffectAdditional>(rule.Handle(), rule.onExpired, scene.Effect());
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));

    (void)scene.AddRule<EffectRemoveOther>(effect).queries.TryEmplaceBack(scene.env.allocator);
    EffectCookRig wrong(scene);
    REQUIRE(wrong.ready);
    CHECK(!wrong.Cook() && !wrong.Wrote());
    CHECK(logs.Took(1, 0, "the query is empty"));
}

// 직접 짠 크기와 실행 계산도 쓴다. 계산이 읽지 않는 수치를 고치면 쿠킹에서 드러난다.
TEST(AbilityEffectCook_WritesCalculations) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    (void)scene.Modifier(effect, "health", AttributeOp::Add,
                         ability_test::Calculated(scene, effect, nullptr, "mana"));
    const ObjectHandle entry = ability_test::AddExecution(scene, effect, nullptr, "mana", "health");
    (void)ability_test::AddEntryLink(scene, entry, scene.Effect());
    EffectCaptureModifier& change =
        ability_test::AddCaptureModifier(scene, entry, "mana", AttributeCaptureSide::Source,
                                         AttributeOp::Add, scene.Leveled(entry, 1.0f));
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));

    change.side = AttributeCaptureSide::Target;
    EffectCookRig wrong(scene);
    REQUIRE(wrong.ready);
    CHECK(!wrong.Cook() && !wrong.Wrote());
    CHECK(logs.Took(1, 0, EffectAssetPath));
}

// 사전에서 지워진 태그를 쓰는 효과는 그 사전으로 쿠킹하지 못한다.
TEST(AbilityEffectCook_LooksTagsUpInTheGivenDictionary) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    RequireRooted(scene, effect);
    tags::TagDictionary smaller(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Team" } ] })", smaller, report));
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    rig.processor.SetTags(&smaller);
    CHECK(!rig.Cook());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityEffect && !rig.Wrote());
    CHECK(logs.Took(1, 0, EffectAssetPath));
}

// 스크립트의 수치 묶음도 쿠킹 전에 등록된다. 모르는 묶음은 잘못이다.
TEST(AbilityEffectCook_RejectsUnknownAttributeSets) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add);
    scene.Get<EffectModifier>(modifier).attribute.set = ClassRef<AttributeSet>(TypeId{Guid{1, 2}});
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(!rig.Cook());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityEffect && !rig.Wrote());
    CHECK(logs.Took(1, 0, EffectAssetPath));
}

// 사전이 없으면 효과가 맞는지 알 수 없다. 데이터의 잘못과 다른 오류로 실패한다.
TEST(AbilityEffectCook_NeedsATagDictionary) {
    EffectScene scene;
    AbilityLogs logs;
    (void)scene.Effect();
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    rig.processor.SetTags(nullptr);
    auto cooked = rig.Cook();
    CHECK(!cooked && cooked.Error() == ErrorCode::DependencyFailed);
    CHECK(rig.failure.code == AssetDiagnosticCode::None &&
          rig.failure.error == ErrorCode::DependencyFailed && !rig.Wrote());
    CHECK(logs.Took(1, 0, EffectAssetPath));
}

TEST(AbilityEffectCook_WrongPackage) {
    EffectScene scene;
    (void)scene.Table("Amount", 1.0f, 2.0f);
    EffectCookRig rig(scene);
    REQUIRE(rig.ready);
    auto cooked = rig.Cook();
    CHECK(!cooked && cooked.Error() == ErrorCode::TypeMismatch);
    CHECK(rig.failure.code == AssetDiagnosticCode::None && !rig.Wrote());
}

// 태그가 바뀌면 효과를 다시 검사하도록 쿠킹 키가 바뀐다.
TEST(AbilityEffectCook_KeyFollowsTheTags) {
    EffectScene scene;
    EffectScene same;
    tags::TagDictionary other(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Team" } ] })", other, report));
    const AssetIndexEntry entry(scene.env.allocator);
    const ProjectLayout layout(scene.env.allocator);
    const AssetIndex index(scene.env.allocator, layout);
    AbilityEffectCookProcessor processor(scene.env.allocator);
    const auto keyOf = [&](const tags::TagDictionary& dictionary) noexcept {
        NuggetKeyWriter writer;
        processor.SetTags(&dictionary);
        auto wrote = processor.WriteDerivedKey(writer, entry, index);
        CHECK(wrote && wrote.Value());
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };

    CHECK(keyOf(scene.dictionary) == keyOf(same.dictionary));
    CHECK(keyOf(scene.dictionary) != keyOf(other));

    NuggetKeyWriter unused;
    processor.SetTags(nullptr);
    auto wrote = processor.WriteDerivedKey(unused, entry, index);
    CHECK(wrote && !wrote.Value());
}

// 수치 하나의 이름만 다르게 할 수 있는 등록소와 처리기다.
struct AttributeKeyRig {
    AttributeKeyRig(StringView renamed, StringView name) noexcept
        : types(allocator), modules(types, allocator), dictionary(allocator), fields(allocator),
          processor(allocator), table(allocator, types, fallback) {
        TypeSchema schema = GeneratedType<ability_test::TestVitalsSet>::Schema();
        ready = RegisterAbilitiesTypes(modules) && fields.TryAppend(schema.fields);
        if (!ready) {
            return;
        }

        for (FieldSchema& field : fields) {
            if (AttributeKey::NameOf(field) == renamed) {
                field.toolName = Span<const char>(name.Data(), name.ByteCount());
            }
        }

        schema.fields = fields.View();
        auto registered = types.Register(schema, GeneratedType<ability_test::TestVitalsSet>::Ops());
        ready = static_cast<bool>(registered);
        if (registered) {
            token = registered.Value();
        }

        processor.SetTags(&dictionary);
        ready = ready && RegisterAbilityEffectCookProcessor(&processor, table);
    }

    ~AttributeKeyRig() noexcept {
        if (token.registry != 0) {
            CHECK(types.Unregister(token));
        }

        CHECK(modules.Unregister().IsOk());
        CHECK(types.Shutdown());
    }

    ContentHash Key() noexcept {
        const AssetIndexEntry entry(allocator);
        const ProjectLayout layout(allocator);
        const AssetIndex index(allocator, layout);
        NuggetKeyWriter writer;
        auto wrote = processor.WriteDerivedKey(writer, entry, index);
        CHECK(wrote && wrote.Value());
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    tags::TagDictionary dictionary;
    Array<FieldSchema> fields;
    TypeRegistrationToken token{};
    DefaultCookProcessor fallback;
    AbilityEffectCookProcessor processor;
    CookProcessorTable table;
    bool ready = false;
};

// 수치의 이름을 바꾸면 타입의 버전이 그대로여도 효과를 다시 검사한다.
TEST(AbilityEffectCook_KeyFollowsTheAttributes) {
    AttributeKeyRig first("health", "health");
    AttributeKeyRig same("health", "health");
    AttributeKeyRig renamed("health", "vitality");
    REQUIRE(first.ready && same.ready && renamed.ready);
    CHECK(first.Key() == same.Key());
    CHECK(first.Key() != renamed.Key());
}

TEST(AbilityEffectCook_Register) {
    EffectScene scene;
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    CHECK(RegisterAbilityEffectCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    AbilityEffectCookProcessor processor(scene.env.allocator);
    REQUIRE(RegisterAbilityEffectCookProcessor(&processor, table));
    CHECK(RegisterAbilityEffectCookProcessor(&processor, table).Error() ==
          ErrorCode::AlreadyExists);
    auto found = table.Find(TypeIdOf<AbilityEffect>());
    CHECK(found && found.Value() == &processor);
    CHECK(!processor.AcceptsLocalizedVariants());
}

} // namespace ability_effect_cook_tests_file
} // namespace
} // namespace rocks::test
