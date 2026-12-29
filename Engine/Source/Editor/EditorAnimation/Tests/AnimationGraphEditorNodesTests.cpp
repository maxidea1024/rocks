#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphEditorNodes.h"
#include "../Private/Graph/AnimationGraphNodeIcons.h"
#include "../Private/Graph/AnimationGraphVisuals.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePin.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <TestSupport/Test.h>

// 편집기의 노드 등록부와 노드의 색 시험이다(Docs/Design/AnimationGraph 24.3절).
namespace animation_graph_editor_nodes_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView GameNodeKey = "Test.EditorValue";

void EvaluateGameNode(AnimationValueContext&, const void*, Span<const AnimationValueSlot>,
                      Span<AnimationValueSlot> out) noexcept {
    out[0] = AnimationValueSlot::FromFloat(1.0f);
}

constexpr AnimationNodePin GamePins[] = {
    AnimationOutputPin("Result", AnimationPinType::Float),
};

AnimationNodeType GameNode() noexcept {
    AnimationNodeType type;
    type.key = GameNodeKey;
    type.pins = GamePins;
    type.evaluate = &EvaluateGameNode;
    type.displayName = "Editor Value";
    type.category = "Test";
    return type;
}

LinearColor TitleOf(const AnimationGraphEditorNodes& nodes, StringView key) noexcept {
    const AnimationGraphCatalog& catalog = nodes.Documents().Catalog();
    return nodes.Visuals()->NodeTitleColor(catalog.Domain(), catalog.FindName(key));
}

} // namespace

TEST(EditorAnimation_GraphNodesFollowTheNamePool) {
    SystemAllocator allocator;
    NamePool first(allocator);
    NamePool second(allocator);
    REQUIRE(first.Initialize() && second.Initialize());
    AnimationGraphEditorNodes nodes(allocator);
    CHECK(nodes.Prepare(nullptr, nullptr).Error() == ErrorCode::NotReady);
    CHECK(!nodes.IsReady());
    REQUIRE(nodes.Prepare(&first, nullptr));
    const AnimationDocumentNodeRegistry* const documents = &nodes.Documents();
    const GraphVisualRegistry* const visuals = nodes.Visuals().Get();
    CHECK(&nodes.Documents().Names() == &first && visuals != nullptr);

    // 바뀐 것이 없으면 그대로 쓴다.
    REQUIRE(nodes.Prepare(&first, nullptr));
    CHECK(&nodes.Documents() == documents && nodes.Visuals().Get() == visuals);

    // 에셋 세션을 다시 열어 pool이 바뀌었다.
    REQUIRE(nodes.Prepare(&second, nullptr));
    CHECK(&nodes.Documents().Names() == &second);
    CHECK(TitleOf(nodes, AnimationStateMachineNodeKey) == LinearColor(0.8f, 0.8f, 0.8f, 1.0f));

    nodes.Release(nullptr);
    CHECK(!nodes.IsReady() && !nodes.Visuals());
    nodes.Release(nullptr);
}

// 게임 모듈이 노드를 더하면 문서의 종류와 색이 따라간다.
TEST(EditorAnimation_GraphNodesFollowGameModules) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    AnimationGraphEditorNodes nodes(allocator);
    REQUIRE(nodes.Prepare(&names, nullptr));
    const SharedPtr<const GraphVisualRegistry> before = nodes.Visuals();
    CHECK(nodes.Documents().Catalog().FindName(GameNodeKey).IsNone());

    auto added = EngineAnimationNodes().Register(GameNode(), {});
    REQUIRE(added);
    const auto ready = nodes.Prepare(&names, nullptr);
    const bool isKnown = ready && !nodes.Documents().Catalog().FindName(GameNodeKey).IsNone();
    const LinearColor title = isKnown ? TitleOf(nodes, GameNodeKey) : LinearColor();
    // 엔진 등록표는 다른 시험도 쓰므로 먼저 되돌린다.
    CHECK(EngineAnimationNodes().Unregister(added.Value()));
    CHECK(isKnown && nodes.Visuals().Get() != before.Get());
    CHECK(title == LinearColor(0.4f, 0.85f, 0.35f, 1.0f));
    CHECK(nodes.Prepare(&names, nullptr));
}

TEST(EditorAnimation_GraphColors) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    AnimationGraphEditorNodes nodes(allocator);
    REQUIRE(nodes.Prepare(&names, nullptr));
    const GraphVisualRegistry& visuals = *nodes.Visuals();
    const Name domain = nodes.Documents().Catalog().Domain();
    for (uint32 index = 0; index < AnimationPinTypeCount; ++index) {
        const LinearColor color = AnimationGraphPinColor(static_cast<AnimationPinType>(index));
        const auto pin = static_cast<nodegraph::PinTypeId>(index);
        CHECK(visuals.PinColor(domain, nodegraph::PinKind::Data, pin) == color);
        CHECK(visuals.WireColor(domain, nodegraph::PinKind::Data, pin, pin) == color);
    }

    CHECK(AnimationGraphPinColor(AnimationPinType::Pose) == LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
    CHECK(AnimationGraphPinColor(AnimationPinType::Bool) == LinearColor(0.3f, 0.0f, 0.0f, 1.0f));

    // 클립은 sRGB로 적은 색이고, 따로 정하지 않은 자세 노드는 검정이다.
    CHECK(TitleOf(nodes, AnimationClipNodeKey) == LinearColor::FromSRGB(Color{200, 100, 100, 255}));
    CHECK(TitleOf(nodes, AnimationReferencePoseNodeKey) == TitleOf(nodes, AnimationClipNodeKey));
    CHECK(TitleOf(nodes, AnimationSavePoseNodeKey) == LinearColor(0.0f, 0.0f, 0.0f, 1.0f));
    CHECK(TitleOf(nodes, AnimationTwoWayBlendNodeKey) == LinearColor(0.75f, 0.75f, 0.75f, 1.0f));
    CHECK(TitleOf(nodes, AnimationMultiBlendNodeKey) == LinearColor(0.75f, 0.75f, 0.75f, 1.0f));
    CHECK(TitleOf(nodes, AnimationLayerNodeKey) == LinearColor(0.2f, 0.07f, 0.6f, 1.0f));
    CHECK(TitleOf(nodes, AnimationCallGraphNodeKey) == LinearColor(0.2f, 0.2f, 0.8f, 1.0f));
    // 상태와 입구는 회색이고 분기점과 별칭은 UE의 색이다.
    CHECK(TitleOf(nodes, AnimationStateNodeKey) == LinearColor(0.6f, 0.6f, 0.6f, 1.0f));
    CHECK(TitleOf(nodes, AnimationStateEntryNodeKey) == TitleOf(nodes, AnimationStateNodeKey));
    CHECK(TitleOf(nodes, AnimationStateJunctionNodeKey) == LinearColor(0.38f, 0.45f, 0.21f, 1.0f));
    CHECK(TitleOf(nodes, AnimationStateAliasNodeKey) == LinearColor(0.45f, 0.33f, 0.37f, 1.0f));
    CHECK(TitleOf(nodes, AnimationOutputNodeKey) == LinearColor(1.0f, 0.65f, 0.4f, 1.0f));
    CHECK(TitleOf(nodes, AnimationBlendNodeKey) == LinearColor(0.2f, 0.8f, 0.2f, 1.0f));
}

// 상태 기계의 노드는 테두리 노드와 연결 노드다. 그 밖의 노드는 보통 상자다.
TEST(EditorAnimation_GraphNodeShapes) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    AnimationGraphEditorNodes nodes(allocator);
    REQUIRE(nodes.Prepare(&names, nullptr));
    const auto shapeOf = [&nodes](StringView key) noexcept {
        const AnimationGraphCatalog& catalog = nodes.Documents().Catalog();
        return nodes.Visuals()->NodeShape(catalog.Domain(), catalog.FindName(key));
    };
    const GraphNodeShape state = shapeOf(AnimationStateNodeKey);
    CHECK(state.form == GraphNodeForm::Border && state.cornerRadius == 7.0f);
    CHECK(state.icon == icons::AnimationState);
    const GraphNodeShape junction = shapeOf(AnimationStateJunctionNodeKey);
    CHECK(junction.form == GraphNodeForm::Border && junction.cornerRadius == 2.0f);
    CHECK(junction.icon == icons::AnimationStateJunction);
    const GraphNodeShape alias = shapeOf(AnimationStateAliasNodeKey);
    CHECK(alias.form == GraphNodeForm::Border && alias.cornerRadius == GraphPillCornerRadius);
    CHECK(alias.icon == icons::AnimationStateAlias);
    const GraphNodeShape entry = shapeOf(AnimationStateEntryNodeKey);
    CHECK(entry.form == GraphNodeForm::Border && entry.cornerRadius == 2.0f);
    CHECK(entry.icon == icons::AnimationStateEntry);
    const GraphNodeShape transition = shapeOf(AnimationStateTransitionNodeKey);
    CHECK(transition.form == GraphNodeForm::Link && transition.icon == icons::AnimationTransition);
    CHECK(shapeOf(AnimationStateMachineNodeKey).form == GraphNodeForm::Box);
    CHECK(shapeOf(AnimationClipNodeKey).form == GraphNodeForm::Box);
}

} // namespace animation_graph_editor_nodes_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
