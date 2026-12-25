#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "NameFindTestSupport.h"

// Find/Replace가 이름을 찾는 시험이다(Docs/Design/MeshEditor 17.12절 MX9h2 4·5): 열린 에셋과 닫힌
// 에셋, morph와 파라미터, 스켈레톤 거르기, 갱신, 제안 목록.
namespace name_finder_tests_file {

using namespace name_find_test;

namespace {

struct FinderRig {
    FinderRig() noexcept
        : finder(assets.Base().allocator, assets.Packages()), settings(assets.Base().allocator),
          results(assets.Base().allocator), names(assets.Base().allocator) {
    }

    bool Update(AnimationNameKind kind = AnimationNameKind::Curve) noexcept {
        return finder.Update(kind).IsOk();
    }

    // text를 찾은 것이 expected인지다(ShowResults).
    bool Finds(StringView text, StringView expected) noexcept {
        return settings.find.TryAssign(text) && finder.Find(settings, results) &&
               ShowResults(*assets.Base().Registry().Names(), results.View(), expected);
    }

    // 모은 이름을 쉼표로 이은 것이 expected인지다.
    bool Lists(StringView expected) noexcept {
        NameFindResult whole(assets.Base().allocator);
        if (!finder.CollectNames(whole.names)) {
            return false;
        }

        String text(assets.Base().allocator);
        return text.TryAssign(": ") && text.TryAppend(expected) &&
               ShowResults(*assets.Base().Registry().Names(), Span<const NameFindResult>(&whole, 1),
                           text.View());
    }

    NameScene assets;
    NameFinder finder;
    NameFindSettings settings;
    Array<NameFindResult> results;
    Array<Name> names;
};

} // namespace

TEST(NameFinder_FindsInOpenAssets) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.Update());
    CHECK(rig.Finds("smile", "Body: Smile_L; BodySkeleton: Smile; Wave: Smile"));
    REQUIRE(rig.results.Size() == 3);
    CHECK(rig.results[0].path.View() == "/Game/Body" && rig.results[0].id == FixedId(BodyId) &&
          rig.results[0].type == ObjectTypeIdOf<SkeletalMesh>());
    CHECK(rig.Finds("walk", "Wave: Walk"));
    CHECK(rig.Finds("Nothing", ""));
    CHECK(rig.Finds("", ""));
}

TEST(NameFinder_FindsMorphsAndParameters) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.Update());
    rig.settings.morphTargets = true;
    CHECK(rig.Finds("smile", "Body: Smile_L | Smile; BodySkeleton: Smile; Wave: Smile"));
    CHECK(rig.Finds("frown", "Body:  | Frown"));
    rig.settings.materials = true;
    CHECK(
        rig.Finds("smile", "Body: Smile_L | Smile | SmileGlow; BodySkeleton: Smile; Wave: Smile"));
    rig.settings.morphTargets = false;
    CHECK(rig.Finds("glow", "Body:  |  | SmileGlow"));
}

TEST(NameFinder_FindsInClosedAssets) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.assets.SaveAndClose() && rig.Update());
    CHECK(rig.assets.Packages().Find(FixedId(BodyId)) == nullptr);
    rig.settings.morphTargets = true;
    rig.settings.materials = true;
    CHECK(
        rig.Finds("smile", "Body: Smile_L | Smile | SmileGlow; BodySkeleton: Smile; Wave: Smile"));
    // 찾는 것만으로 열지 않는다.
    CHECK(rig.assets.Packages().Find(FixedId(BodyId)) == nullptr);
    CHECK(rig.assets.Packages().Find(FixedId(WaveId)) == nullptr);
    REQUIRE(rig.Update(AnimationNameKind::Notify));
    CHECK(rig.Finds("step", "Wave: Step"));
    REQUIRE(rig.Update(AnimationNameKind::SyncMarker));
    CHECK(rig.Finds("foot", "Wave: Foot_L"));
}

TEST(NameFinder_MatchesCaseAndWholeWord) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.Update());
    rig.settings.matchCase = true;
    CHECK(rig.Finds("smile", ""));
    CHECK(rig.Finds("Smile", "Body: Smile_L; BodySkeleton: Smile; Wave: Smile"));
    rig.settings.matchCase = false;
    rig.settings.wholeWord = true;
    CHECK(rig.Finds("smile", "BodySkeleton: Smile; Wave: Smile"));
}

TEST(NameFinder_FiltersBySkeleton) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.Update());
    rig.settings.skeleton = FixedId(BodySkeletonId);
    CHECK(rig.Finds("smile", "Body: Smile_L; BodySkeleton: Smile; Wave: Smile"));
    rig.settings.skeleton = FixedId(7999);
    CHECK(rig.Finds("smile", ""));
    // 닫힌 에셋은 색인의 의존으로 거른다.
    REQUIRE(rig.assets.SaveAndClose() && rig.Update());
    CHECK(rig.Finds("smile", ""));
    rig.settings.skeleton = FixedId(BodySkeletonId);
    CHECK(rig.Finds("smile", "Body: Smile_L; BodySkeleton: Smile; Wave: Smile"));
}

// 저장하지 않은 편집이 보이고, 바뀐 것이 없으면 다시 모으지 않는다.
TEST(NameFinder_UpdatesWhenAssetsChange) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.Update());
    const auto same = rig.finder.Update(AnimationNameKind::Curve);
    REQUIRE(same.IsOk());
    CHECK(!same.Value());
    REQUIRE(rig.assets.morphs.assets.Edit<AnimationClip>(
        rig.assets.wave, [&rig](AnimationClip& clip) noexcept {
            clip.source.curves[1].name = rig.assets.Base().Intern("SmileWalk");
            return true;
        }));
    const auto edited = rig.finder.Update(AnimationNameKind::Curve);
    REQUIRE(edited.IsOk());
    CHECK(edited.Value());
    CHECK(rig.Finds("walk", "Wave: SmileWalk"));
    rig.finder.Invalidate();
    const auto again = rig.finder.Update(AnimationNameKind::Curve);
    REQUIRE(again.IsOk());
    CHECK(again.Value());
}

TEST(NameFinder_CollectsNamesInOrder) {
    FinderRig rig;
    REQUIRE(rig.assets.ready && rig.Update());
    CHECK(rig.Lists("Blink,Frown,Smile,Smile_L,SmileGlow,Walk"));
    REQUIRE(rig.Update(AnimationNameKind::Notify));
    CHECK(rig.Lists("Step"));
}

} // namespace name_finder_tests_file

#endif
