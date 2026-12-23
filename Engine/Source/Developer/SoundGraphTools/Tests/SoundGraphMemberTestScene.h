#pragma once

#include "SoundGraphToolsTestEnv.h"

#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraphTools/GraphText.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphMembers.h>

// 멤버 편집과 핀 올리기 시험이 함께 쓰는 장면이다(Docs/Design/AudioSystem 3.60a.7–3.60a.8절): 문서
// 위의 mutator로 명령을 실행하고 되돌린다.
namespace sound_graph_member_test_scene {

using namespace sound_graph_tools_test_env;

inline constexpr uint64 MemberSource = 1;
inline constexpr uint64 MemberIdSeed = 0x534e444d454d4245ull;
inline constexpr Guid MemberAssetId{0x534e444d454d4245ull, 90};

inline Array<uint8> NamedOutput(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph member test output was not named");
    }

    return env.Save(properties);
}

inline Array<uint8> NamedVariable(SoundToolsEnv& env, StringView name, float value) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph member test variable was not named");
    }

    properties.floatValue = value;
    return env.Save(properties);
}

// type 노드 하나를 이름과 주소를 채운 속성으로 더한다. 그래서 이 노드만으로는 컴파일 오류가 없다.
// 그 밖의 속성은 새로 만든 노드의 것이다.
inline Guid AddReadyNode(SoundDocument& document, const SoundDocumentNodeType& type) noexcept {
    SoundToolsEnv& env = document.env;
    Array<uint8> properties(env.allocator);
    if (type.role == SoundDocumentRole::Input) {
        SoundGraphInputProperties input(env.objects.ObjectAllocator());
        if (!input.name.TryAssign("Own")) {
            platform::Fatal("Sound graph member test input was not named");
        }

        properties = env.Save(input);
    } else if (type.role == SoundDocumentRole::ValueOutput) {
        properties = NamedOutput(env, "Own");
    } else if (type.role == SoundDocumentRole::VariableGet ||
               type.role == SoundDocumentRole::VariableSet ||
               type.role == SoundDocumentRole::VariableGetDelayed) {
        properties = NamedVariable(env, "Own", 0.0f);
    } else if (type.properties == SoundDocumentProperties::Transmit) {
        SoundTransmitProperties transmit(env.objects.ObjectAllocator());
        if (!transmit.address.TryAssign("Own")) {
            platform::Fatal("Sound graph member test address was not named");
        }

        properties = env.Save(transmit);
    } else {
        const nodegraph::GraphReadView view(document.document, env.registry);
        const nodegraph::RegisteredNodeType* registered =
            env.registry.FindNodeType(env.catalog.Domain(), env.Intern(type.type));
        nodegraph::SeededGraphIdSource ids(MemberIdSeed, MemberAssetId);
        if (registered == nullptr ||
            !env.catalog.Schema().WriteNewNodeProperties(view, registered->descriptor, &ids,
                                                         env.allocator, properties)) {
            platform::Fatal("Sound graph member test properties were not written");
        }
    }

    return document.Add(type.type, properties);
}

// 정규 문서 위 mutator와 멤버 목록이다.
struct MemberScene {
    explicit MemberScene(SoundDocument& source) noexcept
        : document(source), layout(source.env.allocator), ids(MemberIdSeed, MemberAssetId),
          mutator(source.document, layout, source.env.registry, ids),
          members(source.env.allocator) {
        SoundToolsEnv& env = source.env;
        ready = source.ready && nodegraph::CanonicalizeGraphDocument(source.document, nullptr,
                                                                     env.names, env.allocator)
                                    .IsOk();
        for (const nodegraph::Graph& graph : source.document.graphs) {
            nodegraph::GraphLayout placed(env.allocator);
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(env.allocator);
                at.node = node.id;
                ready = ready && placed.nodes.TryPushBack(Move(at)).IsOk();
            }

            ready = ready && layout.graphs.TryPushBack(Move(placed)).IsOk();
        }

        ready = ready && mutator.Initialize().IsOk() && Refresh();
    }

    bool Refresh() noexcept {
        return CollectSoundGraphMembers(document.document, document.env.catalog,
                                        document.env.allocator, members)
            .IsOk();
    }

    const SoundGraphMember* Find(SoundGraphMemberKind kind, StringView name) noexcept {
        for (const SoundGraphMember& member : members.members) {
            if (member.kind == kind && member.name.View() == name) {
                return &member;
            }
        }

        return nullptr;
    }

    // edit가 만든 명령을 실행하고 목록을 다시 모은다. edit의 오류나 실행 실패면 거짓이다.
    template <class Edit>
    bool Run(Edit&& edit, bool patch = false) noexcept {
        SoundToolsEnv& env = document.env;
        nodegraph::GraphCommandList list(env.allocator);
        const nodegraph::GraphReadView view = mutator.View();
        const ObjectAccessContext access = env.objects.OwnerAccess();
        const SoundGraphMemberEditContext context{view,   env.catalog,   env.objects,
                                                  access, env.allocator, patch};
        if (!edit(context, list)) {
            return false;
        }

        commands = list.Size();
        if (commands != 0) {
            auto executed = mutator.Execute(MemberSource, mutator.Revision(), list);
            if (!executed) {
                return false;
            }

            last = Move(executed.Value());
        }

        return Refresh();
    }

    // 마지막 Run을 되돌린다.
    bool Undo() noexcept {
        return last && mutator.Undo(MemberSource, *last).IsOk() && Refresh();
    }

    // nodes의 사본을 조각으로 담아 붙이기 전 처리를 한다.
    bool Prepare(Span<const nodegraph::GraphNode> nodes, nodegraph::GraphFragment& fragment,
                 bool patch = false) noexcept {
        SoundToolsEnv& env = document.env;
        for (const nodegraph::GraphNode& node : nodes) {
            nodegraph::GraphFragmentNode copy(env.allocator);
            copy.node.id = node.id;
            copy.node.type = node.type;
            copy.node.typeSchemaVersion = node.typeSchemaVersion;
            copy.node.enableState = node.enableState;
            if (!copy.node.properties.bytes.TryAppend(node.properties.bytes.View()) ||
                !fragment.nodes.TryPushBack(Move(copy))) {
                return false;
            }
        }

        const nodegraph::GraphReadView view = mutator.View();
        const ObjectAccessContext access = env.objects.OwnerAccess();
        auto prepared = PrepareSoundGraphPaste(
            {view, env.catalog, env.objects, access, env.allocator, patch}, fragment);
        removedSetters = prepared ? prepared.Value() : 0;
        return prepared.IsOk();
    }

    // member의 이름을 바꾼다. 받지 않으면 그 사유다(실패는 거짓).
    bool Rename(SoundGraphMemberKind kind, StringView name, StringView text,
                SoundGraphMemberNameReject& reject, bool patch = false) noexcept {
        const SoundGraphMember* member = Find(kind, name);
        return member != nullptr &&
               Run(
                   [&](const SoundGraphMemberEditContext& context,
                       nodegraph::GraphCommandList& list) noexcept {
                       return RenameSoundGraphMember(context, members.NodesOf(*member), text, list,
                                                     reject)
                           .IsOk();
                   },
                   patch);
    }

    SoundGraphMemberSpot Spot(float x = 0.0f) noexcept {
        SoundGraphMemberSpot spot;
        spot.graph = SoundMainGraphId;
        spot.position = {x, 0.0f};
        spot.layout = &layout;
        return spot;
    }

    SoundDocument& document;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    nodegraph::GraphMutator mutator;
    SoundGraphMemberList members;
    Optional<nodegraph::GraphPatch> last;
    usize commands = 0;
    // 마지막 Prepare가 뺀 Set 수다.
    uint32 removedSetters = 0;
    bool ready = false;
};

} // namespace sound_graph_member_test_scene
