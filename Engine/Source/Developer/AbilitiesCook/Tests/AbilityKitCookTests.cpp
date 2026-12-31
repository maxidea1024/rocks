#include "../../../Runtime/Abilities/Tests/AbilityEffectTestSupport.h"

#include <AbilitiesCook/AbilityKitCook.h>
#include <Abilities/AbilitiesModule.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <TargetProfiles/TargetProfile.h>
#include <Tags/Tests/TagsTestSupport.h>

// AbilityKit 쿠킹 처리기의 시험이다(Docs/Design/Abilities 11.2.1절).
namespace rocks::test {
namespace {
namespace ability_kit_cook_tests_file {

using ability_test::AbilityLogs;
using ability_test::EffectScene;
using ability_test::TestVitalsSet;

constexpr StringView KitAssetPath = "/Game/Weapons/AxeKit";

// 첫 패키지가 AbilityKit인 장면을 쿠킹한다.
struct KitCookRig {
    explicit KitCookRig(EffectScene& target) noexcept
        : scene(target), bulk(target.env.allocator), profile(target.env.allocator),
          entry(target.env.allocator), sink(target.env.allocator), processor(target.env.allocator) {
        entry.id = asset_test::FixedId(EffectScene::FirstPackage + 1);
        ready = profile.id.TryAssign("Windows") && entry.path.TryAssign(KitAssetPath);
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
    AbilityKitCookProcessor processor;
    bool ready = false;
};

TEST(AbilityKitCook_WritesAKitWithoutProblems) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle kit = scene.Kit();
    scene.AddInitial(scene.AddKitSet(kit, TypeIdOf<TestVitalsSet>()), "health", 40.0f);
    scene.AddKitEffect(kit, scene.Effect());
    scene.AddKitAbility(kit, scene.Definition(), 1.0f, "Input.Primary");
    KitCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook() && rig.Wrote() && logs.Took(0));
    CHECK(rig.failure.code == AssetDiagnosticCode::None);
}

// 잘못마다 로그 한 줄이고, 아무것도 쓰지 않는다.
TEST(AbilityKitCook_StopsAtEveryProblem) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle kit = scene.Kit();
    scene.AddInitial(scene.AddKitSet(kit, TypeIdOf<TestVitalsSet>()), "armor", 1.0f);
    scene.AddKitEffect(kit, scene.Effect());
    scene.AddKitEffect(kit, {});
    KitCookRig rig(scene);
    REQUIRE(rig.ready);
    CHECK(rig.Cook().Error() == ErrorCode::InvalidArgument && !rig.Wrote());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityKit &&
          rig.failure.error == ErrorCode::InvalidArgument && rig.failure.asset == rig.entry.id);
    CHECK(
        logs.Took(2, 0, "/Game/Weapons/AxeKit: the effect is missing or can't be read (effect 1)"));
}

TEST(AbilityKitCook_NeedsATagDictionaryAndAKit) {
    EffectScene scene;
    AbilityLogs logs;
    (void)scene.Kit();
    KitCookRig rig(scene);
    REQUIRE(rig.ready);
    rig.processor.SetTags(nullptr);
    CHECK(rig.Cook().Error() == ErrorCode::DependencyFailed && !rig.Wrote());
    CHECK(rig.failure.error == ErrorCode::DependencyFailed && logs.Took(1, 0, KitAssetPath));

    EffectScene other;
    (void)other.Effect();
    KitCookRig wrong(other);
    REQUIRE(wrong.ready);
    CHECK(wrong.Cook().Error() == ErrorCode::TypeMismatch && !wrong.Wrote());
}

// 태그나 수치 묶음이 바뀌면 다시 검사하도록 쿠킹 키가 바뀐다.
TEST(AbilityKitCook_KeyFollowsTheTagsAndTheAttributes) {
    EffectScene scene;
    tags::TagDictionary other(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Input" } ] })", other, report));
    const AssetIndexEntry entry(scene.env.allocator);
    const ProjectLayout layout(scene.env.allocator);
    const AssetIndex index(scene.env.allocator, layout);
    const auto keyOf = [&](AbilityKitCookProcessor& processor,
                           const tags::TagDictionary* dictionary, bool writes) noexcept {
        NuggetKeyWriter writer;
        processor.SetTags(dictionary);
        auto wrote = processor.WriteDerivedKey(writer, entry, index);
        CHECK(wrote && wrote.Value() == writes);
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    DefaultCookProcessor fallback;
    CookProcessorTable whole(scene.env.allocator, scene.assets.Types(), fallback);
    AbilityKitCookProcessor kits(scene.env.allocator);
    REQUIRE(RegisterAbilityKitCookProcessor(&kits, whole));
    CHECK(keyOf(kits, &scene.dictionary, true) != keyOf(kits, &other, true));
    (void)keyOf(kits, nullptr, false);

    // 시험 묶음이 없는 등록소다.
    TypeRegistry types(scene.env.allocator);
    ModuleRegistration modules(types, scene.env.allocator);
    REQUIRE(RegisterAbilitiesTypes(modules));
    CookProcessorTable bare(scene.env.allocator, types, fallback);
    AbilityKitCookProcessor fewer(scene.env.allocator);
    REQUIRE(RegisterAbilityKitCookProcessor(&fewer, bare));
    CHECK(keyOf(kits, &scene.dictionary, true) != keyOf(fewer, &scene.dictionary, true));
}

TEST(AbilityKitCook_Registers) {
    EffectScene scene;
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.assets.Types(), fallback);
    CHECK(RegisterAbilityKitCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    AbilityKitCookProcessor processor(scene.env.allocator);
    CHECK(RegisterAbilityKitCookProcessor(&processor, table));
    auto found = table.Find(TypeIdOf<AbilityKit>());
    CHECK(found && found.Value() == &processor && !processor.AcceptsLocalizedVariants());
}

} // namespace ability_kit_cook_tests_file
} // namespace
} // namespace rocks::test
