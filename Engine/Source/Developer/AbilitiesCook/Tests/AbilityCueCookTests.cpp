#include "../../../Runtime/AbilityCues/Tests/AbilityCueTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"

#include <AbilitiesCook/AbilityCueCook.h>
#include <AbilitiesCook/AbilityCueTypeHooks.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Base/InitializerList.h>
#include <Tags/Tests/TagsTestSupport.h>
#include <TargetProfiles/TargetProfile.h>

// 연출 에셋 쿠킹 처리기와 패키지 태그의 시험이다(Docs/Design/Abilities 8.5절).
namespace rocks::test {
namespace {
namespace ability_cue_cook_tests_file {

using ability_test::AbilityLogs;
using ability_test::CueScene;
using asset_database_test::MemoryFileSystem;
using asset_database_test::MemoryRoot;

constexpr StringView CueFiles[] = {"Cues/First.rasset", "Cues/Second.rasset", "Cues/Third.rasset"};
constexpr usize CueFileCount = 3;

// 연출 에셋들을 저장할 때처럼 패키지 태그와 함께 메모리의 Content에 쓰고 색인한 장면이다. 첫 것을
// 쿠킹한다.
struct CueCookRig {
    explicit CueCookRig(CueScene& target) noexcept
        : scene(target), hooks(target.env.allocator, target.env.types),
          tokens(target.env.allocator), layout(target.env.allocator),
          files(target.env.allocator, Content(layout)), index(target.env.allocator, layout),
          bulk(target.env.allocator), profile(target.env.allocator), sink(target.env.allocator),
          processor(target.env.allocator) {
        ready = files.Ready() && RegisterAbilityCueTypeHooks(hooks, tokens) &&
                files.AddDirectory("Cues") && profile.id.TryAssign("Windows");
        processor.SetTags(&target.dictionary);
    }

    static StringView Content(ProjectLayout& layout) noexcept {
        return layout.Initialize(MemoryRoot, StringView())
                   ? layout.ContentDirectory(AssetMount::Game)
                   : StringView(MemoryRoot);
    }

    // hook이 내는 cue의 패키지 태그다.
    bool Collect(ObjectHandle cue, AssetTagSink& out) noexcept {
        return hooks
            .CollectTags(scene.assets, scene.access, cue, TypeIdOf<AbilityCue>(),
                         scene.EditCue(cue).Id(), out)
            .IsOk();
    }

    // cues를 파일로 쓰고 색인을 다시 만든다. 앞에서 쓴 파일은 바꾼다.
    bool Index(Span<const ObjectHandle> cues) noexcept {
        for (usize at = 0; at < cues.Size() && at < CueFileCount; ++at) {
            AssetTagSink collected(scene.env.allocator);
            if (!Collect(cues[at], collected)) {
                return false;
            }

            Array<PackageTagInput> inputs(scene.env.allocator);
            for (const PackageTag& tag : collected.Tags()) {
                if (!inputs.TryPushBack(PackageTagInput{tag.key.View(), tag.value.View()})) {
                    return false;
                }
            }

            auto tags = WritePackageTags(scene.env.allocator, inputs.View());
            if (!tags) {
                return false;
            }

            PackageWriteOptions options = asset_test::EditorOptions();
            options.tags = tags.Value().View();
            const Array<uint8> bytes = asset_test::Write(scene.env.allocator, scene.assets,
                                                         scene.packages[at].Handle(), options);
            if (files.Has(CueFiles[at])) {
                files.Remove(CueFiles[at]);
                ++files.modifiedShift;
            }

            if (bytes.IsEmpty() || !files.AddFile(CueFiles[at], bytes.View())) {
                return false;
            }
        }

        return static_cast<bool>(index.Rebuild(files, PackageReadOptions{}));
    }

    const AssetIndexEntry& Entry(usize at) const noexcept {
        auto found = index.FindById(asset_test::FixedId(CueScene::FirstPackage + at + 1));
        if (!found) {
            platform::Fatal("Test cue is not in the index");
        }

        return *found.Value();
    }

    Result<void> Cook(const AssetIndex* cookIndex) noexcept {
        sink = MemoryPackageSink(scene.env.allocator);
        failure = AssetDiagnostic{};
        CookContext context;
        context.allocator = &scene.env.allocator;
        context.registry = &scene.assets;
        context.access = scene.access;
        context.package = scene.packages[0].Handle();
        context.entry = &Entry(0);
        context.index = cookIndex;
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

    ContentHash Key(usize at) const noexcept {
        NuggetKeyWriter writer;
        auto wrote = processor.WriteDerivedKey(writer, Entry(at), index);
        CHECK(wrote && wrote.Value());
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    CueScene& scene;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetIndex index;
    MemoryBulkSource bulk;
    TargetProfile profile;
    MemoryPackageSink sink;
    AssetDiagnostic failure;
    AbilityCueCookProcessor processor;
    bool ready = false;
};

TEST(AbilityCueTypeHooks_WriteTheTag) {
    CueScene scene;
    CueCookRig rig(scene);
    REQUIRE(rig.ready);
    const ObjectHandle cue = scene.Cue("Team");
    AssetTagSink written(scene.env.allocator);
    REQUIRE(rig.Collect(cue, written));
    const Span<const PackageTag> tags = written.Tags();
    REQUIRE(tags.Size() == 1);
    auto id = AssetId::TryParse(tags[0].value.View());
    CHECK(tags[0].key.View() == AbilityCueTagKey && id && id.Value().value == scene.Tag("Team").id);

    // 태그가 없는 연출이다.
    AssetTagSink none(scene.env.allocator);
    REQUIRE(rig.Collect(scene.Cue({}), none));
    CHECK(none.Tags().IsEmpty());

    CHECK(RegisterAbilityCueTypeHooks(rig.hooks, rig.tokens).Error() == ErrorCode::AlreadyExists);
}

TEST(AbilityCueCook_WritesACueWithoutProblems) {
    CueScene scene;
    AbilityLogs logs;
    const ObjectHandle cues[] = {scene.Cue("Team"), scene.Cue("Ability.Dash"), scene.Cue({})};
    (void)scene.AddElement(cues[0], AbilityCueList::Executed);
    CueCookRig rig(scene);
    REQUIRE(rig.ready && rig.Index(cues));
    CHECK(rig.Cook(&rig.index) && rig.Wrote() && logs.Took(0));
    CHECK(rig.failure.code == AssetDiagnosticCode::None);
    // 색인이 없는 호스트도 쿠킹한다.
    CHECK(rig.Cook(nullptr) && rig.Wrote());
}

// 잘못마다 로그 한 줄이고, 아무것도 쓰지 않는다.
TEST(AbilityCueCook_StopsAtEveryProblem) {
    CueScene scene;
    AbilityLogs logs;
    const ObjectHandle cue = scene.Cue({});
    scene.AddElement(cue, AbilityCueList::Started).strength = -1.0f;
    CueCookRig rig(scene);
    const ObjectHandle cues[] = {cue};
    REQUIRE(rig.ready && rig.Index(cues));
    CHECK(rig.Cook(&rig.index).Error() == ErrorCode::InvalidArgument && !rig.Wrote());
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidAbilityCue &&
          rig.failure.error == ErrorCode::InvalidArgument && rig.failure.asset == rig.Entry(0).id);
    CHECK(logs.Took(2, 0, "/Game/Cues/First: the strength must not be negative (started 0)"));

    scene.EditCue(cue).tag = scene.Tag("Team");
    scene.EditCue(cue).condition.chance = 2.0f;
    CHECK(rig.Cook(&rig.index).Error() == ErrorCode::InvalidArgument && logs.Took(2));
}

// 같은 태그를 맡은 다른 에셋마다 로그 한 줄이고, 진단은 AssetId가 앞선 것을 가리킨다.
TEST(AbilityCueCook_RefusesATagTwoCuesShare) {
    CueScene scene;
    AbilityLogs logs;
    const ObjectHandle cues[] = {scene.Cue("Team"), scene.Cue("Team"), scene.Cue("Team")};
    CueCookRig rig(scene);
    REQUIRE(rig.ready && rig.Index(cues));
    CHECK(rig.Cook(&rig.index).Error() == ErrorCode::AlreadyExists && !rig.Wrote());
    CHECK(rig.failure.code == AssetDiagnosticCode::DuplicateAbilityCueTag &&
          rig.failure.error == ErrorCode::AlreadyExists && rig.failure.asset == rig.Entry(0).id &&
          rig.failure.related == rig.Entry(1).id);
    CHECK(logs.Took(2, 0, "/Game/Cues/First: /Game/Cues/Third answers to the same tag Team"));

    // 조상 태그는 다른 태그다.
    scene.EditCue(cues[1]).tag = scene.Tag("Ability.Dash");
    scene.EditCue(cues[2]).tag = scene.Tag("Ability");
    REQUIRE(rig.Index(cues));
    CHECK(rig.Cook(&rig.index) && rig.Wrote() && logs.Took(0));
}

// 에디터에서 실행할 때는 겹쳐도 쿠킹한다. 그 결과를 겹침을 막는 쿠킹이 다시 쓰지 않는다.
TEST(AbilityCueCook_AnEditorRunAllowsASharedTag) {
    CueScene scene;
    AbilityLogs logs;
    const ObjectHandle cues[] = {scene.Cue("Team"), scene.Cue("Team")};
    CueCookRig rig(scene);
    REQUIRE(rig.ready && rig.Index(cues));
    const ContentHash strict = rig.Key(0);
    rig.processor.SetAllowsSharedTags(true);
    CHECK(rig.Key(0) != strict);
    CHECK(rig.Cook(&rig.index) && rig.Wrote() && logs.Took(0));
    CHECK(rig.failure.code == AssetDiagnosticCode::None);

    // 겹친 것이 없으면 두 쿠킹의 키가 같다.
    scene.EditCue(cues[1]).tag = scene.Tag("Ability.Dash");
    REQUIRE(rig.Index(cues));
    const ContentHash alone = rig.Key(0);
    rig.processor.SetAllowsSharedTags(false);
    CHECK(rig.Key(0) == alone);
}

// 색인이 아는 태그가 에셋의 것과 다르면 겹침을 볼 수 없으므로 멈춘다.
TEST(AbilityCueCook_NeedsTheTagInTheIndex) {
    CueScene scene;
    AbilityLogs logs;
    const ObjectHandle cues[] = {scene.Cue({})};
    CueCookRig rig(scene);
    REQUIRE(rig.ready && rig.Index(cues));
    scene.EditCue(cues[0]).tag = scene.Tag("Team");
    CHECK(rig.Cook(&rig.index).Error() == ErrorCode::CorruptData && !rig.Wrote());
    CHECK(rig.failure.error == ErrorCode::CorruptData &&
          logs.Took(1, 0, "/Game/Cues/First: the asset index does not know its tag Team"));
    REQUIRE(rig.Index(cues));
    scene.EditCue(cues[0]).tag = scene.Tag("Ability.Dash");
    CHECK(rig.Cook(&rig.index).Error() == ErrorCode::CorruptData && logs.Took(1));
    REQUIRE(rig.Index(cues));
    CHECK(rig.Cook(&rig.index) && rig.Wrote() && logs.Took(0));
}

TEST(AbilityCueCook_NeedsATagDictionaryAndACue) {
    CueScene scene;
    AbilityLogs logs;
    const ObjectHandle cues[] = {scene.Cue("Team")};
    CueCookRig rig(scene);
    REQUIRE(rig.ready && rig.Index(cues));
    rig.processor.SetTags(nullptr);
    CHECK(rig.Cook(&rig.index).Error() == ErrorCode::DependencyFailed && !rig.Wrote());
    CHECK(rig.failure.error == ErrorCode::DependencyFailed && logs.Took(1, 0, "/Game/Cues/First"));
    NuggetKeyWriter writer;
    auto wrote = rig.processor.WriteDerivedKey(writer, rig.Entry(0), rig.index);
    CHECK(wrote && !wrote.Value());

    // 첫 패키지의 대표 에셋이 연출이 아니다.
    CueScene other;
    (void)other.Effect();
    AbilityCueCookProcessor processor(other.env.allocator);
    processor.SetTags(&other.dictionary);
    CookContext context;
    context.allocator = &other.env.allocator;
    context.registry = &other.assets;
    context.access = other.access;
    context.package = other.packages[0].Handle();
    CHECK(processor.Cook(context).Error() == ErrorCode::TypeMismatch);
}

// 남이 같은 태그를 맡거나 놓으면 다시 쿠킹하도록 키가 바뀐다. 상관없는 에셋이 바뀌면 그대로다.
TEST(AbilityCueCook_KeyFollowsTheTagsOfOthers) {
    CueScene scene;
    const ObjectHandle cues[] = {scene.Cue("Team"), scene.Cue("Ability.Dash"), scene.Cue({})};
    CueCookRig rig(scene);
    REQUIRE(rig.ready && rig.Index(cues));
    const ContentHash alone = rig.Key(0);
    scene.EditCue(cues[2]).tag = scene.Tag("Ability");
    REQUIRE(rig.Index(cues));
    CHECK(rig.Key(0) == alone);

    scene.EditCue(cues[1]).tag = scene.Tag("Team");
    REQUIRE(rig.Index(cues));
    const ContentHash shared = rig.Key(0);
    CHECK(shared != alone && rig.Key(1) != alone);

    scene.EditCue(cues[1]).tag = scene.Tag("Ability.Dash");
    REQUIRE(rig.Index(cues));
    CHECK(rig.Key(0) == alone);

    // 사전이 바뀌어도 바뀐다.
    tags::TagDictionary other(scene.env.allocator);
    StringBuilder<256> report(scene.env.allocator);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.env.allocator,
                                             R"({ tags: [ { name: "Input" } ] })", other, report));
    rig.processor.SetTags(&other);
    CHECK(rig.Key(0) != alone);
}

// 화면이 있는 프로파일에서만 규칙 없이 쿠킹하고, 언어별 판은 받지 않는다.
TEST(AbilityCueCook_IsAlwaysPrimaryWhereCuesPlay) {
    CueScene scene;
    AbilityCueCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.assets.Types(), fallback);
    CHECK(RegisterAbilityCueCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterAbilityCueCookProcessor(&processor, table));

    TargetProfile profile(scene.env.allocator);
    Array<TypeId> types(scene.env.allocator);
    REQUIRE(table.AppendAlwaysPrimaryTypes(profile, types));
    CHECK(types.IsEmpty());
    String backend(scene.env.allocator);
    REQUIRE(backend.TryAssign("Vulkan") && profile.graphicsBackends.TryPushBack(Move(backend)));
    REQUIRE(table.AppendAlwaysPrimaryTypes(profile, types));
    REQUIRE(types.Size() == 1);
    CHECK(types[0] == TypeIdOf<AbilityCue>());
    CHECK(!processor.AcceptsLocalizedVariants());
}

} // namespace ability_cue_cook_tests_file
} // namespace
} // namespace rocks::test
