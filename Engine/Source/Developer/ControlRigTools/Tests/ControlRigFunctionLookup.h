#pragma once

#include "ControlRigEditScene.h"
#include "ControlRigFunctionGraph.h"

#include <ControlRigTools/ControlRigFunctionSource.h>
#include <NodeGraph/GraphNodeTitle.h>

// 함수를 고치는 시험이 문서에서 찾아보는 것들이다.
namespace rocks::rig_tools_test {

inline constexpr Guid OtherRig{0x5249474f54484552ull, 7};

inline const nodegraph::Graph& GraphOf(const GraphScene& scene, Guid id) noexcept {
    for (const nodegraph::Graph& graph : scene.document.graphs) {
        if (graph.id == id) {
            return graph;
        }
    }

    platform::Fatal("Control rig test graph is missing");
}

inline const nodegraph::GraphNode& NodeOf(const GraphScene& scene, Guid id) noexcept {
    for (const nodegraph::Graph& graph : scene.document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return node;
            }
        }
    }

    platform::Fatal("Control rig test node is missing");
}

inline String Title(GraphScene& scene, Guid node) noexcept {
    ToolsEnv& env = scene.env;
    nodegraph::GraphNodeTitle title(env.allocator);
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    CHECK(
        env.Catalog().Schema().DescribeNodeTitle(view, NodeOf(scene, node), env.allocator, title));
    String copied(env.allocator);
    CHECK(copied.TryAssign(title.name.View()));
    return copied;
}

template <typename T>
nodegraph::NodePropertyReader Read(ToolsEnv& env, Span<const uint8> bytes) noexcept {
    auto reader = OpenRigNodeProperties(GeneratedType<T>::Schema(), bytes, env.allocator);
    if (!reader) {
        platform::Fatal("Control rig test properties are not readable");
    }

    return Move(reader.Value());
}

// 노드의 핀 목록 field의 이름을 차례대로 쉼표로 이은 것이다.
template <typename T>
String PinNames(const GraphScene& scene, Guid node, StringView field) noexcept {
    ToolsEnv& env = scene.env;
    String names(env.allocator);
    auto reader = Read<T>(env, NodeOf(scene, node).properties.bytes.View());
    auto list = reader.OpenStructArray(field, GeneratedType<ControlRigFunctionPin>::Schema());
    CHECK(list);
    for (usize index = 0; list && index < list.Value().Count(); ++index) {
        auto pin = list.Value().Element(index);
        auto name = pin ? pin.Value().ReadText("name") : Result<StringView>::Failure(pin.Error());
        CHECK(name);
        CHECK(names.TryAppend(index == 0 ? StringView() : StringView(",")));
        CHECK(names.TryAppend(name ? name.Value() : StringView()));
    }

    return names;
}

inline bool HasPin(const EditScene& edit, Guid graph, Guid node, StringView key) noexcept {
    ToolsEnv& env = edit.scene.env;
    nodegraph::PinList pins(env.allocator);
    CHECK(edit.mutator.View().CollectPins(GraphOf(edit.scene, graph), NodeOf(edit.scene, node),
                                          pins));
    return pins.Find(env.N(key)) != nullptr;
}

inline bool HasValue(const EditScene& edit, Guid node, StringView key) noexcept {
    for (const nodegraph::PinValueEntry& entry : NodeOf(edit.scene, node).inputDefaults) {
        if (entry.pin == edit.scene.env.N(key)) {
            return true;
        }
    }

    return false;
}

// 다른 rig 하나를 찾는다.
class OneRig final : public ControlRigFunctionSource {
public:
    explicit OneRig(const nodegraph::GraphDocument& document) noexcept : document_(document) {
    }

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override {
        return rig == OtherRig ? &document_ : nullptr;
    }

private:
    const nodegraph::GraphDocument& document_;
};

inline constexpr Guid ThirdRig{0x5249474f54484552ull, 8};

// 문서 둘과 그 배치를 아는 곳이다.
class TwoRigs final : public ControlRigFunctionSource {
public:
    explicit TwoRigs(GraphScene& first, GraphScene* second = nullptr) noexcept
        : first_(first), second_(second) {
        RecordCalls(first, OtherRig, this);
        first.Canonicalize();
        if (second != nullptr) {
            RecordCalls(*second, ThirdRig, this);
            second->Canonicalize();
        }
    }

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override {
        return rig == OtherRig                         ? &first_.document
               : rig == ThirdRig && second_ != nullptr ? &second_->document
                                                       : nullptr;
    }

    const nodegraph::GraphDocumentLayout* FindLayout(Guid rig) const noexcept override {
        return rig == OtherRig ? layout : nullptr;
    }

    const nodegraph::GraphDocumentLayout* layout = nullptr;

private:
    GraphScene& first_;
    GraphScene* second_;
};

} // namespace rocks::rig_tools_test
