#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/FindReplace/NameFindResultText.h"
#include "../Private/FindReplace/NameFindState.h"
#include "NameFindTestSupport.h"

// Find/Replace 탭의 상태 시험이다(Docs/Design/MeshEditor 17.12절 MX9h2 2–5): 종류마다의 조건, 다시
// 찾기, 제안, 바꿀 글의 검사, 결과 글.
namespace name_find_state_tests_file {

using namespace name_find_test;
using editor::NameFindState;

namespace {

struct StateRig {
    StateRig() noexcept : state(assets.Base().allocator, assets.Packages()) {
    }

    bool Shows(StringView expected) noexcept {
        return ShowResults(*assets.Base().Registry().Names(), state.Results(), expected);
    }

    // text의 제안을 쉼표로 이은 것이 expected인지다.
    bool Suggests(StringView text, StringView expected) noexcept {
        Array<String> names(assets.Base().allocator);
        if (!state.Suggest(text, names)) {
            return false;
        }

        String joined(assets.Base().allocator);
        for (const String& name : names) {
            if ((!joined.IsEmpty() && !joined.TryAppend(",")) || !joined.TryAppend(name.View())) {
                return false;
            }
        }

        return joined.View() == expected;
    }

    NameScene assets;
    NameFindState state;
};

} // namespace

TEST(NameFindState_FindsAfterEachChange) {
    StateRig rig;
    REQUIRE(rig.assets.ready && rig.state.IsStale() && rig.state.Update());
    CHECK(!rig.state.IsStale() && rig.state.Results().IsEmpty());
    REQUIRE(rig.state.SetFind("smile") && rig.state.IsStale() && rig.state.Update());
    CHECK(rig.Shows("Body: Smile_L; BodySkeleton: Smile; Wave: Smile"));
    // 같은 값과 바꿀 글은 다시 찾게 하지 않는다.
    REQUIRE(rig.state.SetFind("smile") && rig.state.SetReplace("Grin"));
    rig.state.SetMatchCase(false);
    CHECK(!rig.state.IsStale());
    rig.state.SetWholeWord(true);
    REQUIRE(rig.state.IsStale() && rig.state.Update());
    CHECK(rig.Shows("BodySkeleton: Smile; Wave: Smile"));
    rig.state.SetSkeleton(FixedId(7999));
    REQUIRE(rig.state.IsStale() && rig.state.Update());
    CHECK(rig.state.Results().IsEmpty());
}

TEST(NameFindState_KeepsSettingsPerKind) {
    StateRig rig;
    REQUIRE(rig.assets.ready && rig.state.SetFind("smile"));
    rig.state.SetMorphTargets(true);
    REQUIRE(rig.state.Update());
    CHECK(rig.Shows("Body: Smile_L | Smile; BodySkeleton: Smile; Wave: Smile"));
    rig.state.SetKind(AnimationNameKind::Notify);
    CHECK(rig.state.Settings().find.IsEmpty() && !rig.state.Settings().morphTargets);
    REQUIRE(rig.state.SetFind("st") && rig.state.IsStale() && rig.state.Update());
    CHECK(rig.Shows("Wave: Step"));
    rig.state.SetKind(AnimationNameKind::Curve);
    CHECK(rig.state.Settings().find.View() == "smile" && rig.state.Settings().morphTargets);
    REQUIRE(rig.state.IsStale() && rig.state.Update());
    CHECK(rig.Shows("Body: Smile_L | Smile; BodySkeleton: Smile; Wave: Smile"));
}

// 열린 에셋의 편집과 색인의 변화에 낡는다. Refresh는 바뀐 것이 없어도 낡게 한다.
TEST(NameFindState_GetsStaleWithAssets) {
    StateRig rig;
    REQUIRE(rig.assets.ready && rig.state.SetFind("walk") && rig.state.Update());
    CHECK(rig.Shows("Wave: Walk") && !rig.state.IsStale());
    REQUIRE(rig.assets.morphs.assets.Edit<AnimationClip>(
        rig.assets.wave, [&rig](AnimationClip& clip) noexcept {
            clip.source.curves[1].name = rig.assets.Base().Intern("SmileWalk");
            return true;
        }));
    REQUIRE(rig.state.IsStale() && rig.state.Update());
    CHECK(rig.Shows("Wave: SmileWalk") && !rig.state.IsStale());
    REQUIRE(rig.assets.SaveAndClose());
    REQUIRE(rig.state.IsStale() && rig.state.Update());
    CHECK(rig.Shows("Wave: SmileWalk"));
    rig.state.Refresh();
    CHECK(rig.state.IsStale());
}

TEST(NameFindState_SuggestsNames) {
    StateRig rig;
    REQUIRE(rig.assets.ready);
    CHECK(rig.Suggests("", "Blink,Frown,Smile,Smile_L,SmileGlow,Walk"));
    // 똑같은 글은 제안하지 않고, 대소문자만 다르면 한다.
    CHECK(rig.Suggests("Smile", "Smile_L,SmileGlow"));
    CHECK(rig.Suggests("smile", "Smile,Smile_L,SmileGlow"));
    // 제안을 묻는 것이 찾은 결과를 최신으로 만들지는 않는다.
    CHECK(rig.state.IsStale());
    rig.state.SetKind(AnimationNameKind::SyncMarker);
    CHECK(rig.Suggests("", "Foot_L"));
}

TEST(NameFindState_ChecksTheReplacement) {
    StateRig rig;
    REQUIRE(rig.assets.ready);
    CHECK(rig.state.ReplaceProblem().IsEmpty());
    REQUIRE(rig.state.SetReplace("None"));
    CHECK(rig.state.ReplaceProblem().IsEmpty());
    rig.state.SetWholeWord(true);
    CHECK(ShowsAs(rig.state.ReplaceProblem(), "\"None\" cannot be used as a name."));
    String longText(rig.assets.Base().allocator);
    for (uint32 index = 0; index < 2048; ++index) {
        REQUIRE(longText.TryAppend("a"));
    }

    REQUIRE(rig.state.SetReplace(longText.View()));
    CHECK(ShowsAs(rig.state.ReplaceProblem(),
                  "The name is too long or has characters that cannot be saved."));
    REQUIRE(rig.state.SetReplace("Grin"));
    CHECK(rig.state.ReplaceProblem().IsEmpty());
}

TEST(NameFindState_StopsAfterRelease) {
    StateRig rig;
    REQUIRE(rig.assets.ready && rig.state.SetFind("smile") && rig.state.Update());
    rig.state.Release();
    CHECK(rig.state.Results().IsEmpty() && !rig.state.IsStale() && rig.state.Names() == nullptr);
    rig.state.Refresh();
    Array<String> names(rig.assets.Base().allocator);
    CHECK(!rig.state.IsStale() && rig.state.Update().Error() == ErrorCode::NotReady &&
          rig.state.Suggest("smile", names).Error() == ErrorCode::NotReady);
}

// 결과 글은 이름, morph, 파라미터 차례이고 빈 것은 빠진다.
TEST(NameFindState_DescribesResults) {
    StateRig rig;
    REQUIRE(rig.assets.ready && rig.state.SetFind("smile"));
    rig.state.SetMorphTargets(true);
    rig.state.SetMaterials(true);
    REQUIRE(rig.state.Update() && rig.state.Results().Size() == 3);
    const auto shows = [&rig](usize index, StringView expected) noexcept {
        const auto text = MakeNameFindResultText(rig.assets.Base().allocator, *rig.state.Names(),
                                                 rig.state.Results()[index]);
        return text && ShowsAs(text.Value(), expected);
    };
    CHECK(shows(0, "Smile_L, Morph targets: Smile, Material parameters: SmileGlow"));
    CHECK(shows(1, "Smile"));
    REQUIRE(rig.state.SetFind("glow") && rig.state.Update() && rig.state.Results().Size() == 1);
    CHECK(shows(0, "Material parameters: SmileGlow"));
}

} // namespace name_find_state_tests_file

#endif
