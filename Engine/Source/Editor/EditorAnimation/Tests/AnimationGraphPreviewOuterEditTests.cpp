#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphOuterTestBench.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 창의 그래프를 다른 그래프에 끼운 채 고치고 조작하는 시험이다(Docs/Design/AnimationGraph 27.5절):
// 이름 맞바꾸기, 오류가 있는 그래프, 전이 요청, 재생 막대.
namespace animation_graph_preview_outer_edit_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using State = AnimationGraphOuterState;
using Shown = AnimationGraphPreviewMessage;

// 이 그래프의 파라미터 이름을 맞바꿔도 새 판이 돌 때까지는 앞의 이름으로 준다. 값은 파라미터를
// 따라간다.
TEST(EditorAnimation_PreviewOuterKeepsSwappedNamesApart) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.AddParameter("Sway") != NoAnimationGraphMemberKey &&
            bench.Save() && bench.Settle() && bench.PlayInside("Upper"));
    REQUIRE(bench.Give("Recoil", 1.0f) && bench.Give("Sway", 2.0f) && bench.Step());
    REQUIRE(bench.Used("Upper/Recoil") == Optional<float>(1.0f) &&
            bench.Used("Upper/Sway") == Optional<float>(2.0f));

    // 한 번에 하나씩 바꿔야 값이 이름을 따라간다.
    const auto rename = [&bench](usize index, StringView name) noexcept {
        const Name next = bench.DocumentName(name);
        return bench.EditGraph("parameters", [index, next](AnimationGraph& graph,
                                                           ObjectHandle) noexcept {
            if (graph.parameters.Size() != 2) {
                return false;
            }

            graph.parameters[index].name = next;
            return true;
        }) && bench.Step();
    };
    REQUIRE(rename(0, "Other") && rename(1, "Recoil") && rename(0, "Sway"));
    CHECK(bench.Used("Upper/Recoil") == Optional<float>(1.0f) &&
          bench.Used("Upper/Sway") == Optional<float>(2.0f));
    CHECK(bench.HasGiven("Sway", 1.0f) && bench.HasGiven("Recoil", 2.0f));

    REQUIRE(bench.Save() && bench.Settle() && bench.Step(0.0) &&
            bench.LoadLayer("Upper", bench.MakeOwn()) && bench.Settle());
    CHECK(bench.Used("Upper/Sway") == Optional<float>(1.0f) &&
          bench.Used("Upper/Recoil") == Optional<float>(2.0f));
}

// 쓸 판이 없는 이 그래프면 바깥만 돈다. 고치면 넣는다.
TEST(EditorAnimation_PreviewOuterWithErrorsFromTheStart) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    bench.CloseContent();
    // 새 그래프의 결과에는 이어진 것이 없다.
    REQUIRE(bench.OpenMembers("/Game/Broken") && bench.Watch() &&
            bench.AddParameter("Lean") != NoAnimationGraphMemberKey && bench.Settle() &&
            bench.LoadMesh() && bench.Give("Lean", 5.0f));
    REQUIRE(bench.Checker().ErrorCount() != 0 && bench.ChooseOuter(bench.hero) &&
            bench.LoadOuter() && bench.Settle());
    CHECK(bench.Preview().PlayedAsset() == bench.hero);
    CHECK(bench.Preview().Message() == Shown::GraphErrors && bench.window.notices == 0);
    // 그 자리에서는 기본 그래프가 돈다. 이 그래프의 값은 이름이 같아도 가지 않는다.
    CHECK(bench.Used("Upper/Lean") == Optional<float>(0.0f));

    // 비우면 바깥 그래프도 멈춘다. 이 그래프에는 아직 재생할 것이 없다.
    const auto isPlaying = [](SkeletalMeshComponent& mesh) noexcept {
        return mesh.IsAnimationGraphPlaying();
    };
    REQUIRE(bench.With(isPlaying) && bench.ChooseOuter({}) && bench.Step());
    CHECK(bench.Preview().PlayedAsset().IsNull() && !bench.With(isPlaying));
    CHECK(bench.Preview().Message() == Shown::GraphErrors);
    REQUIRE(bench.ChooseOuter(bench.hero) && bench.LoadOuter() && bench.Settle());
    CHECK(bench.Preview().PlayedAsset() == bench.hero);

    REQUIRE(!(bench.AddClip(WalkId) == Guid{}) && bench.Save() && bench.Settle() &&
            bench.Step(0.0) && bench.Step(0.0));
    REQUIRE(bench.Checker().ErrorCount() == 0 && bench.LoadLayer("Upper", bench.MakeOwn()) &&
            bench.Settle());
    CHECK(bench.StateOf("Upper").placement == AnimationLayerPlacement::Playing);
    CHECK(bench.Preview().Message() == Shown::None);
    CHECK(bench.Used("Upper/Lean") == Optional<float>(5.0f));
}

// 바깥 그래프에 쓸 판이 없으면 혼자 재생하고 까닭을 말한다.
TEST(EditorAnimation_PreviewOuterWithoutAProgram) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    const AssetId aim = bench.graphAsset;
    bench.CloseContent();
    REQUIRE(bench.OpenMembers("/Game/Unready"));
    const AssetId unready = bench.graphAsset;
    // 기본 그래프를 고르지 않은 Layer는 오류다.
    REQUIRE(!(bench.AddLayer("Upper", {}) == Guid{}) && bench.Settle());
    REQUIRE(bench.Checker().ErrorCount() != 0 && bench.Reopen(aim) && bench.ChooseOuter(unready));
    CHECK(bench.Outer().State() == State::NoProgram && !bench.Preview().UsesOuter());
    CHECK(!(bench.Preview().PlayedAsset() == unready));
    CHECK(bench.Preview().Message() == Shown::OuterErrors);
}

// 전이 요청은 앞붙임 없이 주 그래프에 부탁한다. 끼운 그래프에도 간다.
TEST(EditorAnimation_PreviewOuterRequestsTransitions) {
    constexpr double Lifetime = 200.0;
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.ChooseOuter(bench.hero));
    CHECK(!bench.Preview().CanRequestTransition());
    REQUIRE(bench.LoadOuter() && bench.LoadLayer("Upper", bench.MakeOwn()) && bench.Settle());
    CHECK(bench.Preview().CanRequestTransition());
    bench.Preview().RequestTransition("Jump", Lifetime);
    REQUIRE(bench.Step());
    CHECK(bench.window.notices == 0);
}

// 재생 막대는 끼운 자리의 클립을 옮긴다.
TEST(EditorAnimation_PreviewOuterMovesThePlayback) {
    constexpr double Tolerance = 1.0e-3;
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.PlayInside("Upper"));
    REQUIRE(bench.Run(AnimationPreviewCommand::PlayPause) && bench.Run(2));
    REQUIRE(bench.IsRunning(bench.clip) && bench.Slider(bench.clip));
    // 시험 클립은 1초다.
    REQUIRE(bench.Control().MovePlayback(bench.clip, 0.5f) && bench.Step());
    CHECK(math::Abs(bench.PositionOf(bench.clip) - 0.5) <= Tolerance);
    CHECK(math::Abs(bench.Arm() - (ArmStart + ArmSpeed * 0.5)) <= Tolerance);
}

} // namespace animation_graph_preview_outer_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
