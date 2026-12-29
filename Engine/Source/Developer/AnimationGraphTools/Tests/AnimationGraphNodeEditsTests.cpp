#include "AnimationCallTestScene.h"
#include "AnimationGraphEditTestScene.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/NodePropertyReader.h>

// 노드의 핀을 늘리고 줄이고 종류를 바꾸는 시험이다(Docs/Design/AnimationGraph 24.8절).
namespace animation_graph_node_edits_tests {

using namespace animation_graph_tools_test;
using nodegraph::GraphCommandList;
using nodegraph::GraphEdge;
using nodegraph::GraphNode;

constexpr StringView FloatParameterKey = "Animation.Parameter.Float";
constexpr StringView IntParameterKey = "Animation.Parameter.Int";
constexpr Guid TestClipId{0x414e494d434c4950ull, 1};

// 문서의 노드, 속성, 핀 값, 고아 핀, 간선, 배치의 자리와 크기와 말풍선을 모두 적은 글이다. 같은
// 문서면 글이 같다.
bool Print(const EditScene& edit, StringBuilder<>& out) noexcept {
    NamePool& names = edit.scene.env.assets.names;
    const auto name = [&](Name value) noexcept {
        auto lease = names.Acquire(value);
        return lease && out.TryAppend(lease.Value().View()) && out.TryAppend(" ");
    };
    const auto bytes = [&](const Array<uint8>& values) noexcept {
        bool ok = true;
        for (const uint8 value : values) {
            ok = ok && out.TryAppendFormat("{},", uint32{value});
        }

        return ok;
    };
    out.Clear();
    bool ok = true;
    for (const nodegraph::Graph& graph : edit.scene.document.graphs) {
        ok = ok && out.TryAppendFormat("graph {}\n", graph.id.low);
        for (const GraphNode& node : graph.nodes) {
            ok = ok &&
                 out.TryAppendFormat("node {} {} {} ", node.id.low, node.typeSchemaVersion,
                                     static_cast<uint32>(node.enableState)) &&
                 name(node.type) && bytes(node.properties.bytes);
            for (const nodegraph::PinValueEntry& value : node.inputDefaults) {
                ok = ok && name(value.pin) && bytes(value.value.bytes);
            }

            for (const nodegraph::RetainedPin& pin : node.retainedPins) {
                ok = ok &&
                     out.TryAppendFormat("retained {} {} ", static_cast<uint32>(pin.direction),
                                         pin.lastType) &&
                     name(pin.key) && bytes(pin.value.bytes);
            }

            ok = ok && out.TryAppend("\n");
        }

        for (const GraphEdge& edge : graph.edges) {
            ok = ok &&
                 out.TryAppendFormat("edge {} {} {} ", edge.fromNode.low, edge.toNode.low,
                                     edge.order) &&
                 name(edge.fromPin) && name(edge.toPin) && out.TryAppend("\n");
        }
    }

    for (const nodegraph::GraphLayout& graph : edit.layout.graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            ok = ok &&
                 out.TryAppendFormat("at {} {} {} {} {} {}\n", node.node.low, node.position.x,
                                     node.position.y, node.size.x, node.size.y, node.bubble.View());
        }
    }

    return ok;
}

// node에 고아 핀을 둔다. value가 있으면 사용자가 준 값이다.
void Retain(ToolsEnv& env, GraphNode& node, StringView key, AnimationPinType type,
            const Array<uint8>* value = nullptr,
            nodegraph::PinDirection direction = nodegraph::PinDirection::Input) noexcept {
    nodegraph::RetainedPin retained(env.Memory());
    retained.key = env.N(key);
    retained.direction = direction;
    retained.lastType = static_cast<nodegraph::PinTypeId>(type);
    CHECK(value == nullptr || retained.value.bytes.TryAppend(value->View()));
    CHECK(node.retainedPins.TryPushBack(Move(retained)));
}

struct NodeEditScene {
    NodeEditScene(ToolsEnv& environment, GraphScene& source) noexcept
        : env(environment), edit(source) {
        // 배치가 옮겨 가는지 보려고 자리를 모두 다르게 둔다.
        float x = 0.0f;
        for (nodegraph::GraphLayout& graph : edit.layout.graphs) {
            for (nodegraph::NodeLayout& node : graph.nodes) {
                node.position = {x += 10.0f, -x};
            }
        }
    }

    AnimationGraphNodeContext Context() noexcept {
        return {edit.scene.document, edit.layout, env.documentNodes.Catalog(), env.assets.names,
                env.Memory()};
    }

    AnimationGraphMemberContext Members() noexcept {
        return {edit.scene.document, env.documentNodes.Catalog(), edit.scene.parameters.View(),
                env.assets.names, env.Memory()};
    }

    // 명령을 실행하고, 되돌리면 처음과 같고 다시 하면 실행한 때와 같은지 본다. 실행한 채로 둔다.
    bool Run(const GraphCommandList& list) noexcept {
        StringBuilder<> before(env.Memory());
        StringBuilder<> after(env.Memory());
        StringBuilder<> now(env.Memory());
        if (!Print(edit, before)) {
            return false;
        }

        auto patch = edit.mutator.Execute(TestSource, edit.mutator.Revision(), list);
        if (!patch || !Print(edit, after) || !edit.mutator.Undo(TestSource, patch.Value()) ||
            !Print(edit, now)) {
            return false;
        }

        CHECK(now.View() == before.View());
        const bool redone = edit.mutator.Redo(TestSource, patch.Value()).IsOk() && Print(edit, now);
        CHECK(redone && now.View() == after.View());
        return redone;
    }

    bool Remove(Guid node, uint32 entry) noexcept {
        GraphCommandList list(env.Memory());
        return RemoveAnimationInputEntry(Context(), {MainGraphId, node}, entry, list) && Run(list);
    }

    ErrorCode RemoveError(Guid node, uint32 entry) noexcept {
        GraphCommandList list(env.Memory());
        auto removed = RemoveAnimationInputEntry(Context(), {MainGraphId, node}, entry, list);
        CHECK(!removed && list.Size() == 0);
        return removed ? ErrorCode::None : removed.Error();
    }

    AnimationInputEntries EntriesOf(Guid node) noexcept {
        auto entries = ReadAnimationInputEntries(Context(), {MainGraphId, node});
        CHECK(entries);
        return entries ? entries.Value() : AnimationInputEntries{};
    }

    // node의 입력 핀에 이어진 노드다. 없으면 빈 id다.
    Guid SourceOf(Guid node, StringView pin) noexcept {
        for (const nodegraph::Graph& graph : edit.scene.document.graphs) {
            for (const GraphEdge& edge : graph.edges) {
                if (edge.toNode == node && edge.toPin == env.N(pin)) {
                    return edge.fromNode;
                }
            }
        }

        return {};
    }

    // 핀 값이 value인지다.
    bool HasFloat(Guid node, StringView pin, float value) noexcept {
        const Array<uint8> expected = env.FloatValue(value);
        for (const nodegraph::PinValueEntry& entry : edit.scene.Node(node).inputDefaults) {
            if (entry.pin != env.N(pin) || entry.value.bytes.Size() != expected.Size()) {
                continue;
            }

            bool same = true;
            for (usize index = 0; index < expected.Size(); ++index) {
                same = same && entry.value.bytes[index] == expected[index];
            }

            return same;
        }

        return false;
    }

    Result<nodegraph::NodePropertyReader> Properties(Guid node) noexcept {
        const GraphNode& found = edit.scene.Node(node);
        const AnimationNodeType* type = env.documentNodes.Catalog().Find(found.type);
        return type != nullptr
                   ? OpenAnimationNodeProperties(*type, found.properties.bytes.View(), env.Memory())
                   : Result<nodegraph::NodePropertyReader>::Failure(ErrorCode::NotFound);
    }

    ToolsEnv& env;
    EditScene edit;
};

// ---- 입력 묶음 ----

constexpr StringView EntryTexts[] = {"A", "B", "C"};
constexpr uint32 EntryCount = 3;

// 묶음이 셋인 노드의 종류와 핀 이름의 머리다. first가 비었으면 묶음의 핀은 second 하나다.
struct EntryCase {
    StringView node;
    StringView first;
    StringView second;
    AnimationInputEntryKind kind = AnimationInputEntryKind::Pose;
    uint32 minimum = 0;
    uint32 maximum = AnimationMaxIndexedInputs;
};

constexpr EntryCase EntryCases[] = {
    {.node = AnimationSelectByIntNodeKey, .first = "Pose", .second = "Duration", .minimum = 1},
    {.node = AnimationMultiBlendNodeKey, .first = "Pose", .second = "Weight", .minimum = 1},
    {.node = AnimationSelectByNameNodeKey, .first = "Pose", .second = "Duration"},
    {.node = AnimationLayeredBlendNodeKey, .first = "Layer", .second = "Weight"},
    {.node = AnimationModifyCurvesNodeKey,
     .first = "",
     .second = "Value",
     .kind = AnimationInputEntryKind::Curve,
     .maximum = AnimationMaxModifiedCurves},
};

// count개의 묶음이 있는 속성이다. 이름이 있는 묶음은 EntryTexts를 돌려 쓴다.
Array<uint8> EntryProperties(ToolsEnv& env, StringView node, uint32 count) noexcept {
    if (node == AnimationSelectByIntNodeKey) {
        AnimationSelectByIntProperties properties;
        properties.inputCount = count;
        return env.Save(properties);
    }

    if (node == AnimationMultiBlendNodeKey) {
        AnimationMultiBlendProperties properties;
        properties.inputCount = count;
        properties.scale = 2.0f;
        return env.Save(properties);
    }

    if (node == AnimationLayeredBlendNodeKey) {
        AnimationLayeredBlendProperties properties(env.Memory());
        properties.meshSpaceRotation = true;
        for (uint32 index = 0; index < count; ++index) {
            AnimationPoseLayer layer(env.Memory());
            layer.mask = env.N(EntryTexts[index % EntryCount]);
            CHECK(properties.layers.TryPushBack(Move(layer)));
        }

        return env.Save(properties);
    }

    if (node == AnimationModifyCurvesNodeKey) {
        AnimationModifyCurvesProperties properties(env.Memory());
        for (uint32 index = 0; index < count; ++index) {
            CHECK(properties.curves.TryPushBack(env.N(EntryTexts[index % EntryCount])));
        }

        return env.Save(properties);
    }

    AnimationSelectByNameProperties properties(env.Memory());
    for (uint32 index = 0; index < count; ++index) {
        CHECK(properties.names.TryPushBack(env.N(EntryTexts[index % EntryCount])));
    }

    return env.Save(properties);
}

StringView PinText(StringBuilder<>& text, StringView head, uint32 index) noexcept {
    text.Clear();
    CHECK(text.TryAppendFormat("{}{}", head, index));
    return text.View();
}

// 묶음마다 pose와 값을 준 노드다. 두 번째 핀은 짝수 번째만 값이고 홀수 번째는 파라미터를 잇는다.
struct EntryDocument {
    EntryDocument(ToolsEnv& env, const EntryCase& source) noexcept : scene(env), each(source) {
        StringBuilder<> pin(env.Memory());
        node = scene.Add(each.node, EntryProperties(env, each.node, EntryCount));
        for (uint32 index = 0; index < EntryCount; ++index) {
            if (!each.first.IsEmpty()) {
                poses[index] = scene.Add(AnimationReferencePoseNodeKey);
                scene.Connect(poses[index], "Pose", node, PinText(pin, each.first, index));
            }

            const StringView value = PinText(pin, each.second, index);
            if (index % 2 == 0) {
                scene.SetPin(node, value, env.FloatValue(ValueOf(index)));
            } else {
                values[index] = scene.Add(FloatParameterKey, env.ParameterName("Speed"));
                scene.Connect(values[index], "Value", node, value);
            }
        }
    }

    static float ValueOf(uint32 index) noexcept {
        return static_cast<float>(index) + 0.5f;
    }

    // 지금의 index번째 묶음이 처음의 original번째 것과 같은지다.
    bool Matches(NodeEditScene& edit, uint32 index, uint32 original) noexcept {
        StringBuilder<> pin(edit.env.Memory());
        const bool samePose =
            each.first.IsEmpty() ||
            edit.SourceOf(node, PinText(pin, each.first, index)) == poses[original];
        const StringView value = PinText(pin, each.second, index);
        const bool hasValue = edit.HasFloat(node, value, ValueOf(original));
        return samePose && edit.SourceOf(node, value) == values[original] &&
               hasValue == (original % 2 == 0) && TextIs(edit, index, original);
    }

    // 이름이나 마스크도 묶음을 따라가는지다.
    bool TextIs(NodeEditScene& edit, uint32 index, uint32 original) noexcept {
        auto reader = edit.Properties(node);
        if (!reader || each.minimum != 0) {
            return reader.IsOk();
        }

        if (each.node == AnimationLayeredBlendNodeKey) {
            auto layers = reader.Value().OpenStructArray(
                "layers", GeneratedType<AnimationPoseLayer>::Schema());
            if (!layers || index >= layers.Value().Count()) {
                return false;
            }

            auto layer = layers.Value().Element(index);
            if (!layer) {
                return false;
            }

            auto mask = layer.Value().ReadText("mask");
            return mask && mask.Value() == EntryTexts[original];
        }

        Array<StringView> texts(edit.env.Memory());
        const StringView field = each.kind == AnimationInputEntryKind::Curve ? StringView("curves")
                                                                             : StringView("names");
        return reader.Value().ReadTextArray(field, texts) && index < texts.Size() &&
               texts[index] == EntryTexts[original];
    }

    GraphScene scene;
    const EntryCase& each;
    Guid node;
    Guid poses[EntryCount];
    Guid values[EntryCount];
};

TEST(AnimationGraphNodeEdits_EntriesOfNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const EntryCase& each : EntryCases) {
        EntryDocument document(env, each);
        NodeEditScene edit(env, document.scene);
        REQUIRE(edit.edit.ready);
        const AnimationInputEntries entries = edit.EntriesOf(document.node);
        CHECK(entries.kind == each.kind && entries.count == EntryCount);
        CHECK(entries.minimum == each.minimum && entries.maximum == each.maximum);
        CHECK(entries.CanAdd() && entries.CanRemove());
        const auto entryOf = [&](StringView pin) noexcept {
            auto found =
                FindAnimationInputEntry(edit.Context(), {MainGraphId, document.node}, env.N(pin));
            CHECK(found);
            return found ? found.Value() : Optional<uint32>();
        };
        StringBuilder<> pin(env.Memory());
        for (uint32 index = 0; index < EntryCount; ++index) {
            CHECK(entryOf(PinText(pin, each.second, index)) == Optional<uint32>(index));
            CHECK(each.first.IsEmpty() ||
                  entryOf(PinText(pin, each.first, index)) == Optional<uint32>(index));
        }

        // 고정 핀과 없는 핀이다.
        CHECK(!entryOf("Pose") && !entryOf(PinText(pin, each.second, EntryCount)));
    }

    GraphScene scene(env);
    const Guid plain = scene.Add(AnimationReferencePoseNodeKey);
    NodeEditScene edit(env, scene);
    REQUIRE(edit.edit.ready);
    const AnimationInputEntries none = edit.EntriesOf(plain);
    CHECK(none.kind == AnimationInputEntryKind::None && !none.CanAdd() && !none.CanRemove());
    CHECK(edit.RemoveError(plain, 0) == ErrorCode::Unsupported);
    CHECK(edit.RemoveError(Guid{1, 1}, 0) == ErrorCode::NotFound);
    GraphCommandList list(env.Memory());
    auto added = AddAnimationInputEntry(edit.Context(), {MainGraphId, plain}, list);
    CHECK(!added && added.Error() == ErrorCode::Unsupported && list.Size() == 0);
}

// 뺀 묶음의 뒤는 선, 값, 이름이 함께 한 칸씩 당겨진다.
TEST(AnimationGraphNodeEdits_RemoveShiftsTheRest) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const EntryCase& each : EntryCases) {
        for (uint32 removed = 0; removed < EntryCount; ++removed) {
            EntryDocument document(env, each);
            NodeEditScene edit(env, document.scene);
            REQUIRE(edit.edit.ready && edit.Remove(document.node, removed));
            CHECK(edit.EntriesOf(document.node).count == EntryCount - 1);
            for (uint32 index = 0; index + 1 < EntryCount; ++index) {
                CHECK(document.Matches(edit, index, index < removed ? index : index + 1));
            }

            // 없어진 핀에 남은 것이 없다.
            const GraphNode& node = document.scene.Node(document.node);
            CHECK(node.retainedPins.IsEmpty());
            StringBuilder<> pin(env.Memory());
            const StringView last = PinText(pin, each.second, EntryCount - 1);
            CHECK(edit.SourceOf(document.node, last) == Guid{});
            CHECK(edit.RemoveError(document.node, EntryCount - 1) == ErrorCode::InvalidArgument);
            // 나머지 속성은 그대로다.
            auto properties = edit.Properties(document.node);
            REQUIRE(properties);
            if (each.node == AnimationMultiBlendNodeKey) {
                auto scale = properties.Value().ReadFloat("scale", 1.0f);
                CHECK(scale && scale.Value() == 2.0f);
            } else if (each.node == AnimationLayeredBlendNodeKey) {
                auto rotation = properties.Value().ReadBool("meshSpaceRotation", false);
                CHECK(rotation && rotation.Value());
            }
        }
    }
}

TEST(AnimationGraphNodeEdits_EntryLimits) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const EntryCase& each : EntryCases) {
        EntryDocument document(env, each);
        const Guid full =
            document.scene.Add(each.node, EntryProperties(env, each.node, each.maximum));
        NodeEditScene edit(env, document.scene);
        REQUIRE(edit.edit.ready);
        for (uint32 count = EntryCount; count > each.minimum; --count) {
            REQUIRE(edit.Remove(document.node, 0));
        }

        CHECK(edit.EntriesOf(document.node).count == each.minimum);
        CHECK(!edit.EntriesOf(document.node).CanRemove());
        CHECK(edit.RemoveError(document.node, 0) == ErrorCode::Unsupported);

        GraphCommandList list(env.Memory());
        auto added = AddAnimationInputEntry(edit.Context(), {MainGraphId, full}, list);
        CHECK(!added && added.Error() == ErrorCode::CapacityExceeded && list.Size() == 0);
        REQUIRE(edit.Remove(full, each.maximum - 1));
        REQUIRE(AddAnimationInputEntry(edit.Context(), {MainGraphId, full}, list));
        REQUIRE(edit.Run(list));
        CHECK(edit.EntriesOf(full).count == each.maximum && !edit.EntriesOf(full).CanAdd());
    }
}

// 더한 묶음은 끝이고, 앞의 것은 그대로다.
TEST(AnimationGraphNodeEdits_AddKeepsTheRest) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const EntryCase& each : EntryCases) {
        EntryDocument document(env, each);
        NodeEditScene edit(env, document.scene);
        REQUIRE(edit.edit.ready);
        GraphCommandList list(env.Memory());
        REQUIRE(AddAnimationInputEntry(edit.Context(), {MainGraphId, document.node}, list));
        REQUIRE(edit.Run(list));
        CHECK(edit.EntriesOf(document.node).count == EntryCount + 1);
        for (uint32 index = 0; index < EntryCount; ++index) {
            CHECK(document.Matches(edit, index, index));
        }
    }
}

// 앞 노드의 고아 핀에서 나온 선도 묶음을 따라간다. 옮기는 사이 핀이 사라지지 않는다.
TEST(AnimationGraphNodeEdits_RemoveKeepsRetainedSources) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid select = scene.Add(AnimationSelectByIntNodeKey,
                                  EntryProperties(env, AnimationSelectByIntNodeKey, EntryCount));
    const Guid source = scene.Add(AnimationReferencePoseNodeKey);
    Retain(env, scene.Node(source), "Gone", AnimationPinType::Pose, nullptr,
           nodegraph::PinDirection::Output);
    scene.Connect(source, "Gone", select, "Pose2");
    NodeEditScene edit(env, scene);
    REQUIRE(edit.edit.ready && edit.Remove(select, 0));
    CHECK(edit.SourceOf(select, "Pose1") == source);
    REQUIRE(edit.Remove(select, 0));
    CHECK(edit.SourceOf(select, "Pose0") == source);
    CHECK(scene.Node(source).retainedPins.Size() == 1);
}

// 수를 줄여 남은 고아 핀은 그 번호가 다시 생기면 선과 함께 돌아온다.
TEST(AnimationGraphNodeEdits_AddReturnsRetained) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid select = scene.Add(AnimationSelectByIntNodeKey,
                                  EntryProperties(env, AnimationSelectByIntNodeKey, 2));
    const Guid source = scene.Add(AnimationReferencePoseNodeKey);
    Retain(env, scene.Node(select), "Pose2", AnimationPinType::Pose);
    scene.Connect(source, "Pose", select, "Pose2");
    NodeEditScene edit(env, scene);
    REQUIRE(edit.edit.ready);
    GraphCommandList list(env.Memory());
    REQUIRE(AddAnimationInputEntry(edit.Context(), {MainGraphId, select}, list));
    REQUIRE(edit.Run(list));
    CHECK(edit.SourceOf(select, "Pose2") == source);
    CHECK(scene.Node(select).retainedPins.IsEmpty());
}

// ---- 종류 바꾸기 ----

TEST(AnimationGraphNodeEdits_ConvertClips) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    AnimationClipNodeProperties properties;
    properties.clip = {TestClipId};
    properties.loop = false;
    properties.resetOnRelevant = true;
    properties.syncGroup = env.N("Feet");
    const Guid clip = scene.Add(AnimationClipNodeKey, env.Save(properties));
    const Guid rate = scene.Add(FloatParameterKey, env.ParameterName("Speed"));
    const Guid output = scene.Add(AnimationOutputNodeKey);
    scene.Connect(rate, "Value", clip, "Rate");
    scene.Connect(clip, "Pose", output, "Result");
    scene.SetPin(clip, "Start", env.FloatValue(0.25f));
    NodeEditScene edit(env, scene);
    REQUIRE(edit.edit.ready);

    // 재생 속도와 시작은 표본에 없다. 결과의 선과 같은 속성은 남는다.
    GraphCommandList list(env.Memory());
    auto lost = BuildAnimationNodeConversion(edit.Context(), {MainGraphId, clip}, list);
    REQUIRE(lost && edit.Run(list));
    CHECK(lost.Value() == 1);
    CHECK(scene.Node(clip).type == env.N(AnimationClipSampleNodeKey));
    CHECK(edit.SourceOf(output, "Result") == clip && edit.SourceOf(clip, "Rate") == Guid{});
    CHECK(scene.Node(clip).inputDefaults.IsEmpty() && scene.Node(clip).retainedPins.IsEmpty());

    list.Clear();
    lost = BuildAnimationNodeConversion(edit.Context(), {MainGraphId, clip}, list);
    REQUIRE(lost && edit.Run(list));
    CHECK(lost.Value() == 0 && scene.Node(clip).type == env.N(AnimationClipNodeKey));
    auto reader = edit.Properties(clip);
    REQUIRE(reader);
    auto asset = reader.Value().ReadGuid("clip", Guid{});
    auto loop = reader.Value().ReadBool("loop", true);
    auto group = reader.Value().ReadText("syncGroup");
    auto reset = reader.Value().ReadBool("resetOnRelevant", false);
    REQUIRE(asset && loop && group && reset);
    CHECK(asset.Value() == TestClipId && !loop.Value() && group.Value() == "Feet");
    // 표본에 없는 속성은 기본값으로 돌아간다.
    CHECK(!reset.Value());

    list.Clear();
    auto refused = BuildAnimationNodeConversion(edit.Context(), {MainGraphId, output}, list);
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported && list.Size() == 0);
}

TEST(AnimationGraphNodeEdits_ConvertBlendsKeepsAxes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid blend = scene.Add(AnimationBlendNodeKey, env.BlendAsset(TestClipId));
    const Guid speed = scene.Add(FloatParameterKey, env.ParameterName("Speed"));
    scene.Connect(speed, "Value", blend, "X");
    scene.SetPin(blend, "Y", env.FloatValue(0.75f));
    NodeEditScene edit(env, scene);
    REQUIRE(edit.edit.ready);
    const Name sample =
        FindAnimationNodeConversion(env.documentNodes.Catalog(), scene.Node(blend).type);
    CHECK(sample == env.N(AnimationBlendSampleNodeKey));
    CHECK(FindAnimationNodeConversion(env.documentNodes.Catalog(), sample) ==
          env.N(AnimationBlendNodeKey));
    CHECK(FindAnimationNodeConversion(env.documentNodes.Catalog(), Name()).IsNone());
    GraphCommandList list(env.Memory());
    auto lost = BuildAnimationNodeConversion(edit.Context(), {MainGraphId, blend}, list);
    REQUIRE(lost && edit.Run(list));
    CHECK(lost.Value() == 0 && scene.Node(blend).type == sample);
    CHECK(edit.SourceOf(blend, "X") == speed && edit.HasFloat(blend, "Y", 0.75f));
}

// 활성 상태와 배치는 그대로다. 앞 노드의 고아 핀에서 나온 선은 끊긴다. 한 목록에 여럿을 바꾼다.
TEST(AnimationGraphNodeEdits_ConvertKeepsTheNode) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid blend = scene.Add(AnimationBlendNodeKey, env.BlendAsset(TestClipId));
    const Guid clip = scene.Add(AnimationClipNodeKey);
    const Guid speed = scene.Add(FloatParameterKey, env.ParameterName("Speed"));
    Retain(env, scene.Node(speed), "Gone", AnimationPinType::Float, nullptr,
           nodegraph::PinDirection::Output);
    scene.Connect(speed, "Gone", blend, "X");
    scene.Connect(speed, "Value", blend, "Y");
    scene.Node(blend).enableState = nodegraph::NodeEnableState::Disabled;
    NodeEditScene edit(env, scene);
    REQUIRE(edit.edit.ready);
    const auto layoutOf = [&](Guid node) noexcept -> nodegraph::NodeLayout* {
        for (nodegraph::GraphLayout& graph : edit.edit.layout.graphs) {
            for (nodegraph::NodeLayout& each : graph.nodes) {
                if (each.node == node) {
                    return &each;
                }
            }
        }

        return nullptr;
    };
    nodegraph::NodeLayout* placed = layoutOf(blend);
    REQUIRE(placed != nullptr && placed->bubble.TryAssign("Walk"));
    placed->size = {120.0f, 80.0f};
    placed->bubbleVisible = true;
    placed->showAdvanced = true;
    const Vec2 position = placed->position;

    GraphCommandList list(env.Memory());
    auto lostByBlend = BuildAnimationNodeConversion(edit.Context(), {MainGraphId, blend}, list);
    auto lostByClip = BuildAnimationNodeConversion(edit.Context(), {MainGraphId, clip}, list);
    REQUIRE(lostByBlend && lostByClip && edit.Run(list));
    CHECK(lostByBlend.Value() == 1 && lostByClip.Value() == 0);
    CHECK(scene.Node(blend).type == env.N(AnimationBlendSampleNodeKey));
    CHECK(scene.Node(clip).type == env.N(AnimationClipSampleNodeKey));
    CHECK(scene.Node(blend).enableState == nodegraph::NodeEnableState::Disabled);
    CHECK(edit.SourceOf(blend, "X") == Guid{} && edit.SourceOf(blend, "Y") == speed);
    placed = layoutOf(blend);
    REQUIRE(placed != nullptr);
    CHECK(placed->position.x == position.x && placed->position.y == position.y);
    CHECK(placed->size.x == 120.0f && placed->size.y == 80.0f);
    CHECK(placed->bubble.View() == "Walk" && placed->bubbleVisible && placed->showAdvanced);
}

// 하위 그래프의 읽는 노드도 새 타입이 된다. 나가는 선은 끊긴다.
TEST(AnimationGraphNodeEdits_ParameterTypes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument document(env);
    document.AddParameter("Speed", AnimationValueType::Float);
    document.AddParameter("Angle", AnimationValueType::Float);
    document.AddParameter("angle", AnimationValueType::Float);
    document.AddParameter("", AnimationValueType::Float);
    const Guid blend = document.Add(AnimationBlendNodeKey);
    const Guid main = document.Add(FloatParameterKey, env.ParameterName("speed"));
    document.Connect(main, "Value", blend, "X");
    document.Connect(main, "Value", blend, "Y");
    const Guid deep =
        document.AddTo(document.idle.graph, FloatParameterKey, env.ParameterName("Speed"));
    const Guid ready = document.Add(IntParameterKey, env.ParameterName("Speed"));
    const Guid angle = document.Add(FloatParameterKey, env.ParameterName("Angle"));
    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);

    GraphCommandList list(env.Memory());
    auto lost = BuildAnimationParameterTypeChange(edit.Members(), edit.edit.layout, 0,
                                                  AnimationValueType::Int, list);
    REQUIRE(lost && edit.Run(list));
    CHECK(lost.Value() == 2);
    for (const Guid node : {main, deep, ready}) {
        CHECK(document.Node(node).type == env.N(IntParameterKey));
        auto reader = edit.Properties(node);
        REQUIRE(reader);
        auto name = reader.Value().ReadText("name");
        CHECK(name && name.Value() == "Speed");
    }

    CHECK(edit.SourceOf(blend, "X") == Guid{} && edit.SourceOf(blend, "Y") == Guid{});
    CHECK(document.Node(angle).type == env.N(FloatParameterKey));

    // 이름이 겹치거나 없으면 노드를 그대로 둔다.
    for (const usize index : {usize{1}, usize{2}, usize{3}}) {
        list.Clear();
        auto kept = BuildAnimationParameterTypeChange(edit.Members(), edit.edit.layout, index,
                                                      AnimationValueType::Bool, list);
        CHECK(kept && kept.Value() == 0 && list.Size() == 0);
    }

    auto outside = BuildAnimationParameterTypeChange(edit.Members(), edit.edit.layout, 4,
                                                     AnimationValueType::Bool, list);
    CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
    auto unknown = BuildAnimationParameterTypeChange(
        edit.Members(), edit.edit.layout, 0,
        static_cast<AnimationValueType>(AnimationValueTypeCount), list);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound && list.Size() == 0);
}

// ---- 부르는 노드 ----

// 입력 Base, Extra와 파라미터 Speed(Float), Angle(Float)이 핀인 부르는 노드다. 모두 이어져 있다.
struct CallEditDocument {
    explicit CallEditDocument(ToolsEnv& env) noexcept : document(env) {
        constexpr StringView Inputs[] = {"Base", "Extra"};
        constexpr CallPin Pins[] = {{"Speed"}, {"Angle"}};
        call = document.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, Inputs, Pins));
        base = document.Add(AnimationReferencePoseNodeKey);
        extra = document.Add(AnimationReferencePoseNodeKey);
        speed = document.Add(FloatParameterKey, env.ParameterName("Speed"));
        document.Connect(base, "Pose", call, "Base");
        document.Connect(extra, "Pose", call, "Extra");
        document.Connect(speed, "Value", call, "Speed");
        document.SetPin(call, "Angle", env.FloatValue(2.0f));
    }

    CallDocument document;
    Guid call;
    Guid base;
    Guid extra;
    Guid speed;
};

// 노드의 파라미터 핀이 차례까지 expected와 같은지다.
template <usize Count>
bool HasCallPins(NodeEditScene& edit, Guid node, const StringView (&expected)[Count]) noexcept {
    AnimationNodePinList pins(edit.env.Memory());
    const GraphNode& found = edit.edit.scene.Node(node);
    const AnimationNodeType* type = edit.env.documentNodes.Catalog().Find(found.type);
    if (type == nullptr ||
        !CollectAnimationNodePins(*type, found.properties.bytes.View(), edit.env.Memory(), pins)) {
        return false;
    }

    usize count = 0;
    bool same = true;
    for (const AnimationNodePin& pin : pins.View()) {
        if (pin.input && pin.type != AnimationPinType::Pose) {
            same = same && count < Count && pin.key == expected[count];
            ++count;
        }
    }

    return same && count == Count;
}

TEST(AnimationGraphNodeEdits_SyncCalls) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallEditDocument scene(env);
    CallDocument& document = scene.document;
    document.Takes("Base");
    document.TakesValue("Angle", AnimationValueType::Int);
    document.TakesValue("Speed", AnimationValueType::Float);
    // 전에 남은 고아 핀이다.
    Retain(env, document.Node(scene.call), "Old", AnimationPinType::Pose);
    const Guid old = document.Add(AnimationReferencePoseNodeKey);
    document.Connect(old, "Pose", scene.call, "Old");
    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);

    // Extra는 없어지고 Angle은 타입이 바뀐다. 남은 고아 핀도 지운다.
    GraphCommandList list(env.Memory());
    const AnimationGraphMemberNode place{MainGraphId, scene.call};
    auto synced = BuildAnimationCallSync(edit.Context(), place, document.signature, list);
    REQUIRE(synced && edit.Run(list));
    CHECK(synced.Value().isChanged && synced.Value().lostConnections == 2);
    CHECK(edit.SourceOf(scene.call, "Base") == scene.base);
    CHECK(edit.SourceOf(scene.call, "Speed") == scene.speed);
    CHECK(edit.SourceOf(scene.call, "Extra") == Guid{});
    CHECK(document.Node(scene.call).inputDefaults.IsEmpty());
    CHECK(document.Node(scene.call).retainedPins.IsEmpty());
    CHECK(HasCallPins(edit, scene.call, {"Speed", "Angle"}));

    // 이미 맞으면 할 것이 없다.
    list.Clear();
    synced = BuildAnimationCallSync(edit.Context(), place, document.signature, list);
    CHECK(synced && !synced.Value().isChanged && synced.Value().lostConnections == 0);
    CHECK(list.Size() == 0);
    auto wrong =
        BuildAnimationCallSync(edit.Context(), {MainGraphId, scene.base}, document.signature, list);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
}

// 부르는 그래프를 바꾼다. 없어진 핀의 선은 고아 핀으로 남고, 타입이 바뀐 핀의 값은 지운다.
TEST(AnimationGraphNodeEdits_CallAnotherGraph) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallEditDocument scene(env);
    CallDocument& document = scene.document;
    document.Takes("Base");
    document.Takes("Hip");
    document.TakesValue("Angle", AnimationValueType::Int);
    document.TakesValue("Turn", AnimationValueType::Bool);
    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);

    const AnimationGraphMemberNode place{MainGraphId, scene.call};
    Array<uint8> properties(env.Memory());
    REQUIRE(properties.TryAppend(document.Node(scene.call).properties.bytes.View()));
    GraphCommandList list(env.Memory());
    auto lost =
        BuildAnimationCallGraphChange(edit.Context(), place, document.signature, properties, list);
    REQUIRE(lost);
    CHECK(lost.Value() == 0);
    REQUIRE(list.SetNodeProperties(MainGraphId, scene.call, properties.View()) && edit.Run(list));
    CHECK(edit.SourceOf(scene.call, "Base") == scene.base);
    CHECK(edit.SourceOf(scene.call, "Extra") == scene.extra);
    CHECK(edit.SourceOf(scene.call, "Speed") == scene.speed);
    CHECK(document.Node(scene.call).inputDefaults.IsEmpty());
    CHECK(document.Node(scene.call).retainedPins.Size() == 2);
    CHECK(HasCallPins(edit, scene.call, {"Angle"}));

    auto wrong = BuildAnimationCallGraphChange(edit.Context(), {MainGraphId, scene.base},
                                               document.signature, properties, list);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
}

// 핀으로 낼 파라미터를 고른다. 순서는 서명의 것이다.
TEST(AnimationGraphNodeEdits_CallParameters) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallEditDocument scene(env);
    CallDocument& document = scene.document;
    document.Takes("Base");
    document.Takes("Extra");
    document.TakesValue("Turn", AnimationValueType::Bool);
    document.TakesValue("Speed", AnimationValueType::Float);
    // 핀이 될 수 없는 것들이다: 입력과 겹침, 앞과 겹침, 이름 없음.
    document.TakesValue("Base", AnimationValueType::Float);
    document.TakesValue("speed", AnimationValueType::Int);
    REQUIRE(document.signature.parameters.TryPushBack(AnimationCallValue{}));
    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);

    const AnimationGraphMemberNode place{MainGraphId, scene.call};
    Array<AnimationCallParameterChoice> choices(env.Memory());
    REQUIRE(CollectAnimationCallParameters(edit.Context(), place, document.signature, choices));
    REQUIRE(choices.Size() == 2);
    CHECK(choices[0].name == env.N("Turn") && !choices[0].isPin);
    CHECK(choices[0].type == AnimationValueType::Bool);
    CHECK(choices[1].name == env.N("Speed") && choices[1].isPin);

    // Turn을 더한다. 서명에 없는 Angle은 끝에 남고, 있던 선과 값도 그대로다.
    const Name turn[] = {env.N("Turn")};
    GraphCommandList list(env.Memory());
    const auto change = [&](Span<const Name> names, bool isPin) noexcept {
        list.Clear();
        return BuildAnimationCallParameters(edit.Context(), place, document.signature, names, isPin,
                                            list);
    };
    auto built = change(turn, true);
    REQUIRE(built && edit.Run(list));
    CHECK(built.Value().isChanged && built.Value().lostConnections == 0);
    CHECK(HasCallPins(edit, scene.call, {"Turn", "Speed", "Angle"}));
    CHECK(edit.SourceOf(scene.call, "Speed") == scene.speed);
    CHECK(edit.HasFloat(scene.call, "Angle", 2.0f));
    built = change(turn, true);
    CHECK(built && !built.Value().isChanged && list.Size() == 0);

    // 끄면 선이 끊긴다. 고아 핀은 남지 않는다. 입력 pose는 그대로다. 핀이 아닌 이름은 넘긴다.
    const Name others[] = {env.N("Angle"), env.N("Speed"), env.N("Missing")};
    built = change(others, false);
    REQUIRE(built && edit.Run(list));
    CHECK(built.Value().isChanged && built.Value().lostConnections == 1);
    CHECK(HasCallPins(edit, scene.call, {"Turn"}));
    CHECK(document.Node(scene.call).inputDefaults.IsEmpty());
    CHECK(document.Node(scene.call).retainedPins.IsEmpty());
    CHECK(edit.SourceOf(scene.call, "Extra") == scene.extra);
    built = change(others, false);
    CHECK(built && !built.Value().isChanged && list.Size() == 0);

    // 노드에도 서명에도 없거나 핀이 될 수 없는 이름은 더할 수 없다.
    for (const StringView refused :
         {StringView("Missing"), StringView("Angle"), StringView("Base")}) {
        const Name name = env.N(refused);
        built = change(Span<const Name>(&name, 1), true);
        CHECK(!built && built.Error() == ErrorCode::NotFound && list.Size() == 0);
    }
}

// 고아 핀은 타입까지 같은 핀이 생겼을 때만 돌아온다.
TEST(AnimationGraphNodeEdits_CallsReturnRetained) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument document(env);
    constexpr StringView Inputs[] = {"Base"};
    const Guid call = document.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, Inputs));
    const Guid pose = document.Add(AnimationReferencePoseNodeKey);
    const Guid speed = document.Add(FloatParameterKey, env.ParameterName("Speed"));
    const Guid count = document.Add(IntParameterKey, env.ParameterName("Count"));
    const Array<uint8> value = env.FloatValue(3.0f);
    Retain(env, document.Node(call), "Extra", AnimationPinType::Pose);
    Retain(env, document.Node(call), "Speed", AnimationPinType::Float);
    Retain(env, document.Node(call), "Angle", AnimationPinType::Float, &value);
    Retain(env, document.Node(call), "Turn", AnimationPinType::Int);
    // 값이 있던 파라미터가 입력 pose가 됐다. pose 핀에는 값을 둘 수 없다.
    Retain(env, document.Node(call), "Hip", AnimationPinType::Float, &value);
    document.Connect(pose, "Pose", call, "Extra");
    document.Connect(speed, "Value", call, "Speed");
    document.Connect(count, "Value", call, "Turn");
    for (const StringView input : {StringView("Base"), StringView("Extra"), StringView("Hip")}) {
        document.Takes(input);
    }

    document.TakesValue("Angle", AnimationValueType::Float);
    document.TakesValue("Speed", AnimationValueType::Float);
    document.TakesValue("Turn", AnimationValueType::Bool);
    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);

    const AnimationGraphMemberNode place{MainGraphId, call};
    const Name names[] = {env.N("Speed"), env.N("Turn"), env.N("Angle")};
    GraphCommandList list(env.Memory());
    auto changed =
        BuildAnimationCallParameters(edit.Context(), place, document.signature, names, true, list);
    REQUIRE(changed && edit.Run(list));
    CHECK(changed.Value().isChanged && changed.Value().lostConnections == 1);
    CHECK(HasCallPins(edit, call, {"Angle", "Speed", "Turn"}));
    CHECK(edit.SourceOf(call, "Speed") == speed && edit.HasFloat(call, "Angle", 3.0f));
    CHECK(edit.SourceOf(call, "Turn") == Guid{});
    // 이번에 건드리지 않은 고아 핀은 남는다.
    CHECK(document.Node(call).retainedPins.Size() == 2);

    list.Clear();
    changed = BuildAnimationCallSync(edit.Context(), place, document.signature, list);
    REQUIRE(changed && edit.Run(list));
    CHECK(changed.Value().isChanged && changed.Value().lostConnections == 0);
    CHECK(edit.SourceOf(call, "Extra") == pose && edit.SourceOf(call, "Speed") == speed);
    CHECK(document.Node(call).retainedPins.IsEmpty());
}

// 불린 그래프의 입력 pose가 같은 이름의 파라미터가 됐다. 핀을 맞춘 뒤에 낼 수 있다.
TEST(AnimationGraphNodeEdits_InputBecomesParameter) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallEditDocument scene(env);
    CallDocument& document = scene.document;
    document.Takes("Base");
    document.TakesValue("Extra", AnimationValueType::Float);
    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);
    const AnimationGraphMemberNode place{MainGraphId, scene.call};
    const Name extra[] = {env.N("Extra")};
    Array<AnimationCallParameterChoice> choices(env.Memory());
    REQUIRE(CollectAnimationCallParameters(edit.Context(), place, document.signature, choices));
    CHECK(choices.IsEmpty());
    GraphCommandList list(env.Memory());
    auto changed =
        BuildAnimationCallParameters(edit.Context(), place, document.signature, extra, true, list);
    CHECK(!changed && changed.Error() == ErrorCode::NotFound && list.Size() == 0);

    // Extra와 Speed의 선이 끊긴다.
    changed = BuildAnimationCallSync(edit.Context(), place, document.signature, list);
    REQUIRE(changed && edit.Run(list));
    CHECK(changed.Value().lostConnections == 2);
    REQUIRE(CollectAnimationCallParameters(edit.Context(), place, document.signature, choices));
    CHECK(choices.Size() == 1 && !choices[0].isPin);
    list.Clear();
    changed =
        BuildAnimationCallParameters(edit.Context(), place, document.signature, extra, true, list);
    REQUIRE(changed && edit.Run(list));
    CHECK(HasCallPins(edit, scene.call, {"Extra"}));
}

// Layer 노드도 부르는 노드다. 핀 수의 상한은 속성의 것이다.
TEST(AnimationGraphNodeEdits_LayerParameters) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument document(env);
    AnimationLayerProperties properties(env.Memory());
    properties.name = env.N("Upper");
    properties.graph = {CalledGraphId};
    const Guid layer = document.Add(AnimationLayerNodeKey, env.Save(properties));
    constexpr uint32 MaxCallParameters = 128;
    Array<Name> names(env.Memory());
    StringBuilder<> text(env.Memory());
    for (uint32 index = 0; index <= MaxCallParameters; ++index) {
        const StringView name = PinText(text, "Value", index);
        document.TakesValue(name, AnimationValueType::Float);
        REQUIRE(names.TryPushBack(env.N(name)));
    }

    NodeEditScene edit(env, document);
    REQUIRE(edit.edit.ready);
    const AnimationGraphMemberNode place{MainGraphId, layer};
    GraphCommandList list(env.Memory());
    auto changed = BuildAnimationCallParameters(edit.Context(), place, document.signature,
                                                names.View(), true, list);
    CHECK(!changed && changed.Error() == ErrorCode::CapacityExceeded && list.Size() == 0);
    changed = BuildAnimationCallParameters(edit.Context(), place, document.signature,
                                           names.View().Slice(0, MaxCallParameters), true, list);
    REQUIRE(changed && edit.Run(list));
    Array<AnimationCallParameterChoice> choices(env.Memory());
    REQUIRE(CollectAnimationCallParameters(edit.Context(), place, document.signature, choices));
    REQUIRE(choices.Size() == names.Size());
    CHECK(choices[0].isPin && choices[MaxCallParameters - 1].isPin);
    CHECK(!choices[MaxCallParameters].isPin);
}

} // namespace animation_graph_node_edits_tests
