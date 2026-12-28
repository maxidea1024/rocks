#include "../Private/AnimationClipSearch.h"
#include "AnimationEditsTestSupport.h"

#include <AssetDatabase/AssetIndex.h>

// 목록에 남길 클립을 패키지를 열지 않고 고르는 시험이다.
namespace rocks::editor::animation_clip_search_tests {

using namespace animation_edits_test_support;

TEST(EditorAnimation_ClipSearchReadsClosedAndOpenClips) {
    AssetEditsScene scene("clip-search", "clip-search-engine");
    REQUIRE(scene.areClipsReady);
    EditorPackageSet& packages = scene.Packages();
    const ObjectHandle hero = scene.Asset(SkeletonId);
    REQUIRE(!hero.IsNull());
    REQUIRE(scene.MakeClip("/Game/Lean", ExtraId, SkeletonId, [](AnimationClip& clip) noexcept {
        clip.additive.type = AdditiveType::LocalSpace;
        return true;
    }));
    const ObjectHandle horse = scene.Asset(OtherSkeletonId);
    const auto could = [&](uint64 clip, const AnimationClipNeeds& needs) noexcept {
        return CouldUseAnimationClip(packages, FixedId(clip), needs);
    };
    const auto checkAll = [&]() noexcept {
        CHECK(could(WalkId, {.skeleton = hero}) && could(ExtraId, {.skeleton = hero}));
        CHECK(!could(WalkId, {.skeleton = horse}) && !could(WalkId, {}));
        CHECK(!could(SkeletonId, {.skeleton = hero}) && !could(ExtraId + 5, {.skeleton = hero}));
        CHECK(!CouldUseAnimationClip(packages, AssetId{}, {.skeleton = hero}));
        CHECK(could(ExtraId, {.skeleton = hero, .additiveType = AdditiveType::LocalSpace}));
        CHECK(!could(ExtraId, {.skeleton = hero, .additiveType = AdditiveType::None}));
        CHECK(could(WalkId, {.skeleton = hero, .additiveType = AdditiveType::None}));
    };
    checkAll();

    // 닫은 클립은 색인의 참조와 태그로 안다. 다시 열지 않는다.
    REQUIRE(packages.Close(FixedId(WalkId)) && packages.Close(FixedId(ExtraId)));
    REQUIRE(packages.Index() != nullptr && packages.Index()->FindById(FixedId(ExtraId)));
    checkAll();
    CHECK(packages.Find(FixedId(WalkId)) == nullptr && packages.Find(FixedId(ExtraId)) == nullptr);

    // 열린 클립은 저장하지 않은 값도 본다.
    REQUIRE(packages.Open(FixedId(ExtraId)));
    REQUIRE(scene.Change<AnimationClip>(scene.Asset(ExtraId), [](AnimationClip& clip) noexcept {
        clip.additive.type = AdditiveType::None;
        return true;
    }));
    CHECK(could(ExtraId, {.skeleton = hero, .additiveType = AdditiveType::None}));
}

} // namespace rocks::editor::animation_clip_search_tests
