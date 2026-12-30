#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLayerTestBench.h"

#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <Core/Optional.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 창의 미리 보기에서 레이어 여럿과 안쪽 레이어를 갈아 보고, 고친 문서와 새 판을 거치는
// 시험이다(Docs/Design/AnimationGraph 27.4절).
namespace animation_graph_preview_layer_play_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using Placement = AnimationLayerPlacement;

constexpr uint64 OtherSkeleton = 0x7a51;
constexpr uint64 MissingGraphId = 0x7a52;
constexpr StringView SecondName = "Lower";
constexpr Vec2 SecondSpot{-300, 600};
constexpr Vec2 MixSpot{-100, 300};

struct LayerPlayBench : LayerBench {
    // 있는 Layer와 새 Layer name을 섞어 결과에 잇는다. 새 노드를 준다. 실패하면 빈 id다.
    Guid MixLayer(StringView name, AssetId graph) noexcept {
        const Guid second = Add("Layer", SecondSpot);
        const Guid mix = Add("Blend Two Poses", MixSpot);
        return SetLayer(second, name, graph) && !(mix == Guid{}) && UpdatesBoth(mix) &&
                       Connect(mix, "Pose", FindNode(AnimationOutputNodeKey), "Result") &&
                       Connect(layer, "/Pose", mix, "A") && Connect(second, "/Pose", mix, "B") &&
                       Settle()
                   ? second
                   : Guid{};
    }

    // 가중이 0인 쪽도 돈다.
    bool UpdatesBoth(Guid mix) noexcept {
        nodegraph::NodePropertyWriter writer(
            screen.allocator, GeneratedType<AnimationTwoWayBlendProperties>::Schema());
        if (!writer.WriteBool("alwaysUpdate", true)) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && SetProperties(mix, bytes.Value());
    }

    static AnimationGraphLayerPlace PlaceIn(uint32 outer, Guid node) noexcept {
        return {.outer = outer, .node = node};
    }

    // place의 그래프를 고르고 문서를 다시 읽을 때까지 보낸다.
    bool ChooseAt(const AnimationGraphLayerPlace& place, AssetId graph) noexcept {
        Preview().ChooseLayer(place, graph);
        return Settle() && Step(0.0) && Step(0.0) && Settle();
    }

    // 다른 스켈레톤의 자료라 받지 않는다.
    bool LoadForeign(StringView path) noexcept {
        const auto data = MakeData(rifle);
        if (!data) {
            return false;
        }

        // 방금 만든 자료라 아직 아무도 읽지 않는다.
        const_cast<AnimationGraphShared&>(*data).skeleton = FixedId(OtherSkeleton);
        return LoadLayer(path, data) && Settle();
    }
};

} // namespace

// 두 레이어에 고른 그래프는 서로 섞이지 않는다.
TEST(EditorAnimation_PreviewLayersTogether) {
    LayerPlayBench bench;
    REQUIRE(bench.OpenLayered());
    const Guid second = bench.MixLayer(SecondName, bench.idle);
    REQUIRE(!(second == Guid{}) && bench.Checker().ErrorCount() == 0 && bench.PlayDocument());
    const auto lower = LayerPlayBench::PlaceIn(AnimationGraphPreviewValues::MainScope, second);
    REQUIRE(bench.ChooseLayer(bench.rifle));
    CHECK(bench.Sent("Upper") == bench.rifle && bench.Sent(SecondName).IsNull());
    REQUIRE(bench.ChooseAt(lower, bench.rifle));
    CHECK(bench.Sent("Upper") == bench.rifle && bench.Sent(SecondName) == bench.rifle);
    REQUIRE(bench.LoadLayer("Upper", bench.MakeData(bench.rifle)) &&
            bench.LoadLayer(SecondName, bench.MakeData(bench.rifle)));

    // 같은 그래프라도 자리마다 값이 따로다.
    REQUIRE(bench.GiveInside("Recoil", 5.0f));
    CHECK(bench.Used("Upper/Recoil") == Optional<float>(5.0f));
    CHECK(bench.Used("Lower/Recoil") == Optional<float>(0.0f));

    REQUIRE(bench.ChooseLayer({}));
    CHECK(bench.Sent("Upper").IsNull() && bench.Sent(SecondName) == bench.rifle);
    CHECK(bench.StateOf(SecondName).placement == Placement::Playing);
}

// 부르는 그래프 안의 Layer도 고른다. 바깥을 갈면 안쪽에 고른 것은 가지 않고, 되돌리면 다시 간다.
TEST(EditorAnimation_PreviewLayerInsideALayer) {
    LayerPlayBench bench;
    REQUIRE(bench.OpenLayered());
    const AssetId main = bench.graphAsset;
    bench.CloseContent();
    REQUIRE(bench.OpenMembers("/Game/Middle"));
    const AssetId middle = bench.graphAsset;
    const Guid deep = bench.AddLayer("Deep", bench.idle);
    REQUIRE(!(deep == Guid{}) && bench.Save() && bench.Settle() && bench.Reopen(main));
    REQUIRE(bench.SetLayer(bench.layer, LayerBench::LayerName, middle) && bench.PlayDocument());
    REQUIRE(bench.Group() != nullptr);
    const auto inner = LayerPlayBench::PlaceIn(bench.Group()->scope, deep);
    REQUIRE(bench.Preview().Tree().FindLayer(inner) != 0);
    REQUIRE(bench.ChooseAt(inner, bench.rifle));
    CHECK(bench.Sent("Upper/Deep") == bench.rifle && bench.Sent("Upper").IsNull());

    REQUIRE(bench.ChooseLayer(bench.idle));
    CHECK(bench.Sent("Upper") == bench.idle);
    CHECK(bench.Sent("Upper/Deep").IsNull());
    REQUIRE(bench.ChooseLayer({}));
    CHECK(bench.Sent("Upper").IsNull() && bench.Sent("Upper/Deep") == bench.rifle);
}

// 받지 않은 그래프는 도는 판이 바뀌면 고르지 않아도 다시 준다.
TEST(EditorAnimation_PreviewLayerIsGivenAgainToANewProgram) {
    LayerPlayBench bench;
    REQUIRE(bench.PlayLayered() && bench.ChooseLayer(bench.rifle) && bench.LoadForeign("Upper"));
    REQUIRE(bench.StateOf("Upper").placement == Placement::Rejected);
    // 프레임이 지나는 것만으로는 다시 주지 않는다.
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.StateOf("Upper").placement == Placement::Rejected);

    REQUIRE(bench.AddParameter("Extra") != NoAnimationGraphMemberKey && bench.PlayDocument() &&
            bench.Step());
    CHECK(bench.StateOf("Upper").placement == Placement::Pending);
    REQUIRE(bench.LoadLayer("Upper", bench.MakeData(bench.rifle)) && bench.Settle());
    CHECK(bench.StateOf("Upper").placement == Placement::Playing);
    CHECK(bench.Preview().LayerIssue(bench.Place()).IsEmpty());
}

// 문서에 오류가 있으면 앞의 판이 돈다. 그 판에 있던 Layer만 바뀌고, 새 Layer는 새 판부터 받는다.
TEST(EditorAnimation_PreviewLayersWhileTheDocumentHasErrors) {
    LayerPlayBench bench;
    REQUIRE(bench.PlayLayered());
    const Guid second = bench.MixLayer(SecondName, FixedId(MissingGraphId));
    REQUIRE(!(second == Guid{}) && bench.Checker().ErrorCount() != 0 && bench.Step());
    const auto lower = LayerPlayBench::PlaceIn(AnimationGraphPreviewValues::MainScope, second);
    REQUIRE(bench.ChooseLayer(bench.rifle) && bench.ChooseAt(lower, bench.rifle));
    CHECK(bench.Sent("Upper") == bench.rifle && bench.Sent(SecondName).IsNull());
    CHECK(bench.window.notices == 0);

    REQUIRE(bench.SetLayer(second, SecondName, bench.idle) && bench.Settle() &&
            bench.Checker().ErrorCount() == 0 && bench.PlayDocument() && bench.Step());
    CHECK(bench.Sent("Upper") == bench.rifle && bench.Sent(SecondName) == bench.rifle);
}

} // namespace animation_graph_preview_layer_play_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
