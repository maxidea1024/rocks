#pragma once

#include "AnimationGraphEditTestScene.h"
#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Core/Memory/SharedPtr.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 이름이 있는 노드와 그 이름을 읽는 노드가 있는 문서의 시험 도우미다(Docs/Design/AnimationGraph
// 16.3절, 25.3절).
namespace animation_graph_tools_test {

struct TextField {
    StringView name;
    StringView value;
};

// 글 속성 몇 개만 적은 Record다.
inline Array<uint8> WithText(ToolsEnv& env, StringView type,
                             Span<const TextField> fields) noexcept {
    const AnimationNodeType* found = env.documentNodes.Catalog().Find(env.N(type));
    if (found == nullptr || found->properties == nullptr) {
        platform::Fatal("Animation name test node type has no properties");
    }

    nodegraph::NodePropertyWriter writer(env.Memory(), found->properties());
    for (const TextField& field : fields) {
        CHECK(writer.WriteText(field.name, field.value));
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        platform::Fatal("Animation name test properties were not written");
    }

    return Move(bytes.Value());
}

struct NamedNodeScene {
    explicit NamedNodeScene(ToolsEnv& environment) noexcept
        : env(environment), document(environment) {
    }

    Guid Named(Guid graph, StringView type, StringView name) noexcept {
        const TextField fields[] = {{"name", name}};
        return document.AddTo(graph, type, WithText(env, type, fields));
    }

    Guid Reads(Guid graph, StringView type, StringView machine, StringView state) noexcept {
        const TextField fields[] = {{"machine", machine}, {"state", state}};
        return document.AddTo(graph, type, WithText(env, type, fields));
    }

    bool TextIs(Guid node, StringView field, StringView expected) noexcept {
        const nodegraph::GraphNode& found = document.Node(node);
        const AnimationNodeType* type = env.documentNodes.Catalog().Find(found.type);
        auto reader =
            OpenAnimationNodeProperties(*type, found.properties.bytes.View(), env.Memory());
        if (!reader) {
            return false;
        }

        auto text = reader.Value().ReadText(field);
        return text && text.Value() == expected;
    }

    // 문서를 다 만든 뒤에 부른다.
    bool Open() noexcept {
        auto made = SharedPtr<EditScene>::TryMake(env.Memory(), document);
        if (!made) {
            return false;
        }

        edit = made.Value();
        return edit->ready;
    }

    Guid GraphOf(Guid node) const noexcept {
        for (const nodegraph::Graph& graph : document.document.graphs) {
            for (const nodegraph::GraphNode& each : graph.nodes) {
                if (each.id == node) {
                    return graph.id;
                }
            }
        }

        return Guid{};
    }

    ToolsEnv& env;
    TwoStateDocument document;
    SharedPtr<EditScene> edit;
};

} // namespace animation_graph_tools_test
