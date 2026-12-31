#include "../../../Runtime/Abilities/Tests/AbilityEffectTestSupport.h"

#include <AbilitiesCook/TagEffectTableCook.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <TargetProfiles/TargetProfile.h>
#include <Tags/Tests/TagsTestSupport.h>

// 태그 효과 테이블 쿠킹 처리기의 시험이다(Docs/Design/Abilities 5.7절).
namespace rocks::test {
namespace {
namespace tag_effect_table_cook_tests_file {

using ability_test::AbilityLogs;
using ability_test::EffectScene;

constexpr StringView TableAssetPath = "/Game/Tags/Responses";

// 첫 패키지가 테이블인 장면을 쿠킹한다.
struct TableCookRig {
    explicit TableCookRig(EffectScene& target) noexcept
        : scene(target), bulk(target.env.allocator), profile(target.env.allocator),
          entry(target.env.allocator), sink(target.env.allocator) {
        entry.id = asset_test::FixedId(EffectScene::FirstPackage + 1);
        ready = profile.id.TryAssign("Windows") && entry.path.TryAssign(TableAssetPath);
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
    TagEffectTableCookProcessor processor;
    bool ready = false;
};

ObjectHandle AddBuff(EffectScene& scene) noexcept {
    const ObjectHandle effect = scene.Effect();
    scene.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    return effect;
}

TEST(TagEffectTableCook_WritesATableWithoutProblems) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle table = scene.TagTable();
    const ObjectHandle haste = AddBuff(scene);
    (void)scene.AddTagEntry(table, "State.Stunned", haste, "State.Rooted", AddBuff(scene));
    TableCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));
    CHECK(rig.failure.code == AssetDiagnosticCode::None);
}

// 잘못마다 로그 한 줄이고, 아무것도 쓰지 않는다. 효과 자신의 잘못은 그 효과의 쿠킹이 알린다.
TEST(TagEffectTableCook_StopsAtEveryProblem) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle table = scene.TagTable();
    const ObjectHandle untimed = scene.Effect();
    scene.Edit(untimed).durationPolicy = EffectDurationPolicy::Timed;
    (void)scene.AddTagEntry(table, "Team", untimed);
    TableCookRig fine(scene);
    REQUIRE(fine.ready);
    CHECK(fine.Cook() && logs.Took(0));

    (void)scene.AddTagEntry(table, "State", AddBuff(scene), "State.Rooted");
    (void)scene.AddTagEntry(table, "Team", scene.Effect());
    TableCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook().Error() == ErrorCode::InvalidArgument && !rig.Wrote());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidTagEffectTable &&
          rig.failure.error == ErrorCode::InvalidArgument && rig.failure.asset == rig.entry.id);
    CHECK(logs.Took(2, 0,
                    "/Game/Tags/Responses: an instant effect can't be taken away again "
                    "(entry 2)"));
}

TEST(TagEffectTableCook_NeedsATagDictionaryAndATable) {
    EffectScene scene;
    AbilityLogs logs;
    (void)scene.TagTable();
    TableCookRig rig(scene);
    REQUIRE(rig.ready);
    rig.processor.SetTags(nullptr);
    CHECK(rig.Cook().Error() == ErrorCode::DependencyFailed && !rig.Wrote());
    CHECK(rig.failure.error == ErrorCode::DependencyFailed && logs.Took(1, 0, TableAssetPath));

    EffectScene other;
    (void)other.Effect();
    TableCookRig wrong(other);
    REQUIRE(wrong.ready);
    CHECK(wrong.Cook().Error() == ErrorCode::TypeMismatch && !wrong.Wrote());
}

// 태그가 바뀌면 테이블을 다시 검사하도록 쿠킹 키가 바뀐다.
TEST(TagEffectTableCook_KeyFollowsTheTags) {
    EffectScene scene;
    tags::TagDictionary other(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Team" } ] })", other, report));
    const AssetIndexEntry entry(scene.env.allocator);
    const ProjectLayout layout(scene.env.allocator);
    const AssetIndex index(scene.env.allocator, layout);
    TagEffectTableCookProcessor processor;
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

TEST(TagEffectTableCook_Registers) {
    EffectScene scene;
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.assets.Types(), fallback);
    CHECK(RegisterTagEffectTableCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    TagEffectTableCookProcessor processor;
    CHECK(RegisterTagEffectTableCookProcessor(&processor, table));
}

} // namespace tag_effect_table_cook_tests_file
} // namespace
} // namespace rocks::test
