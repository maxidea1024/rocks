#include "../../../Runtime/Abilities/Tests/AbilityEffectTestSupport.h"

#include <AbilitiesCook/AbilityInputMapCook.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <TargetProfiles/TargetProfile.h>
#include <Tags/Tests/TagsTestSupport.h>

// 능력 입력 표 쿠킹 처리기의 시험이다(Docs/Design/Abilities 6.7절).
namespace rocks::test {
namespace {
namespace ability_input_map_cook_tests_file {

using ability_test::AbilityLogs;
using ability_test::EffectScene;

constexpr StringView MapAssetPath = "/Game/Input/HeroAbilities";

// 첫 패키지가 입력 표인 장면을 쿠킹한다.
struct InputMapCookRig {
    explicit InputMapCookRig(EffectScene& target) noexcept
        : scene(target), bulk(target.env.allocator), profile(target.env.allocator),
          entry(target.env.allocator), sink(target.env.allocator) {
        entry.id = asset_test::FixedId(EffectScene::FirstPackage + 1);
        ready = profile.id.TryAssign("Windows") && entry.path.TryAssign(MapAssetPath);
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
    AbilityInputMapCookProcessor processor;
    bool ready = false;
};

TEST(AbilityInputMapCook_WritesAMapWithoutProblems) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle map = scene.InputMap();
    scene.AddInput(map, scene.Action(), "Input.Primary");
    InputMapCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));
    CHECK(rig.failure.code == AssetDiagnosticCode::None);
}

// 잘못마다 로그 한 줄이고, 아무것도 쓰지 않는다.
TEST(AbilityInputMapCook_StopsAtEveryProblem) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle map = scene.InputMap();
    scene.AddInput(map, {}, "Input.Primary");
    scene.AddInput(map, scene.Action(), {});
    InputMapCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook().Error() == ErrorCode::InvalidArgument && !rig.Wrote());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityInputMap &&
          rig.failure.error == ErrorCode::InvalidArgument && rig.failure.asset == rig.entry.id);
    CHECK(logs.Took(2, 0, "/Game/Input/HeroAbilities: the entry has no tag (entry 1)"));

    EffectScene other;
    const ObjectHandle answers = other.InputMap();
    const ObjectHandle action = other.Action();
    other.SetAnswers(answers, action, action);
    InputMapCookRig same(other);
    REQUIRE(same.ready);
    CHECK(same.Cook().Error() == ErrorCode::InvalidArgument && !same.Wrote());
    CHECK(logs.Took(1, 0, "the cancel action is also the confirm action (cancel action 0)"));
}

TEST(AbilityInputMapCook_NeedsATagDictionaryAndAMap) {
    EffectScene scene;
    AbilityLogs logs;
    (void)scene.InputMap();
    InputMapCookRig rig(scene);
    REQUIRE(rig.ready);
    rig.processor.SetTags(nullptr);
    CHECK(rig.Cook().Error() == ErrorCode::DependencyFailed && !rig.Wrote());
    CHECK(rig.failure.error == ErrorCode::DependencyFailed && logs.Took(1, 0, MapAssetPath));

    EffectScene other;
    (void)other.Effect();
    InputMapCookRig wrong(other);
    REQUIRE(wrong.ready);
    CHECK(wrong.Cook().Error() == ErrorCode::TypeMismatch && !wrong.Wrote());
}

// 태그가 바뀌면 다시 검사하도록 쿠킹 키가 바뀐다.
TEST(AbilityInputMapCook_KeyFollowsTheTags) {
    EffectScene scene;
    tags::TagDictionary other(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Input" } ] })", other, report));
    const AssetIndexEntry entry(scene.env.allocator);
    const ProjectLayout layout(scene.env.allocator);
    const AssetIndex index(scene.env.allocator, layout);
    AbilityInputMapCookProcessor processor;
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

TEST(AbilityInputMapCook_Registers) {
    EffectScene scene;
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.assets.Types(), fallback);
    CHECK(RegisterAbilityInputMapCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    AbilityInputMapCookProcessor processor;
    CHECK(RegisterAbilityInputMapCookProcessor(&processor, table));
}

} // namespace ability_input_map_cook_tests_file
} // namespace
} // namespace rocks::test
