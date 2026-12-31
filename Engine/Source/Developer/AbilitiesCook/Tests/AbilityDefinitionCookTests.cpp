#include "../../../Runtime/Abilities/Tests/AbilityEffectTestSupport.h"

#include <AbilitiesCook/AbilityDefinitionCook.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <TargetProfiles/TargetProfile.h>
#include <Tags/Tests/TagsTestSupport.h>

// 능력 정의 쿠킹 처리기의 시험이다(Docs/Design/Abilities 6.1절).
namespace rocks::test {
namespace {
namespace ability_definition_cook_tests_file {

using ability_test::AbilityLogs;
using ability_test::EffectScene;

constexpr StringView DefinitionAssetPath = "/Game/Abilities/Dash";
// 사전에 없는 태그다.
constexpr Guid MissingTag{0x4142494c00000000ull, 0x1ull};

// 첫 패키지가 능력 정의인 장면을 쿠킹한다.
struct DefinitionCookRig {
    explicit DefinitionCookRig(EffectScene& target) noexcept
        : scene(target), bulk(target.env.allocator), profile(target.env.allocator),
          entry(target.env.allocator), sink(target.env.allocator) {
        entry.id = asset_test::FixedId(EffectScene::FirstPackage + 1);
        ready = profile.id.TryAssign("Windows") && entry.path.TryAssign(DefinitionAssetPath);
        processor.SetTags(&target.dictionary);
    }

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
    AbilityDefinitionCookProcessor processor;
    bool ready = false;
};

TEST(AbilityDefinitionCook_WritesADefinitionWithoutProblems) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    scene.AddTag(scene.EditDefinition(definition).ownedTags, "State.Rooted");
    (void)scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32);
    DefinitionCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));
    CHECK(rig.failure.code == AssetDiagnosticCode::None);
}

// 잘못마다 로그 한 줄이고, 아무것도 쓰지 않는다.
TEST(AbilityDefinitionCook_StopsAtEveryProblem) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    scene.EditDefinition(definition).ability = {};
    REQUIRE(scene.EditDefinition(definition).ownedTags.tags.TryPushBack(tags::Tag{MissingTag}));
    DefinitionCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook().Error() == ErrorCode::InvalidArgument && !rig.Wrote());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityDefinition &&
          rig.failure.error == ErrorCode::InvalidArgument && rig.failure.asset == rig.entry.id);
    CHECK(logs.Took(2, 0,
                    "/Game/Abilities/Dash: it uses a tag that is not in the tag dictionary "
                    "(ownedTags 0)"));
}

TEST(AbilityDefinitionCook_NeedsATagDictionaryAndADefinition) {
    EffectScene scene;
    AbilityLogs logs;
    (void)scene.Definition();
    DefinitionCookRig rig(scene);
    REQUIRE(rig.ready);
    rig.processor.SetTags(nullptr);
    CHECK(rig.Cook().Error() == ErrorCode::DependencyFailed && !rig.Wrote());
    CHECK(rig.failure.error == ErrorCode::DependencyFailed && logs.Took(1, 0, DefinitionAssetPath));

    EffectScene other;
    (void)other.Effect();
    DefinitionCookRig wrong(other);
    REQUIRE(wrong.ready);
    CHECK(wrong.Cook().Error() == ErrorCode::TypeMismatch && !wrong.Wrote());
}

// 태그가 바뀌면 정의를 다시 검사하도록 쿠킹 키가 바뀐다.
TEST(AbilityDefinitionCook_KeyFollowsTheTags) {
    EffectScene scene;
    tags::TagDictionary other(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Team" } ] })", other, report));
    const AssetIndexEntry entry(scene.env.allocator);
    const ProjectLayout layout(scene.env.allocator);
    const AssetIndex index(scene.env.allocator, layout);
    AbilityDefinitionCookProcessor processor;
    const auto keyOf = [&](const tags::TagDictionary* dictionary, bool writes) noexcept {
        NuggetKeyWriter writer;
        processor.SetTags(dictionary);
        auto wrote = processor.WriteDerivedKey(writer, entry, index);
        CHECK(wrote && wrote.Value() == writes);
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    CHECK(keyOf(&scene.dictionary, true) != keyOf(&other, true));
    (void)keyOf(nullptr, false);
}

TEST(AbilityDefinitionCook_Registers) {
    EffectScene scene;
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.assets.Types(), fallback);
    CHECK(RegisterAbilityDefinitionCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    AbilityDefinitionCookProcessor processor;
    CHECK(RegisterAbilityDefinitionCookProcessor(&processor, table));
}

} // namespace ability_definition_cook_tests_file
} // namespace
} // namespace rocks::test
