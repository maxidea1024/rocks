#include "SoundGraphMemberNames.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// 메뉴로 만드는 새 노드의 속성과 노드 제목이다(Docs/Design/AudioSystem 3.60a.6절).
namespace rocks::soundgraph {

namespace {

// 문서의 이름 있는 노드 하나다. name은 노드 속성 byte를 빌린다.
struct NamedNode {
    const nodegraph::GraphNode* node = nullptr;
    const SoundDocumentNodeType* type = nullptr;
    StringView name;
};

// 문서 전체(모든 그래프)의 이름 있는 변수 노드를 모은다. 읽을 수 없는 노드는 오류다 — 겹침을
// 모르는 채 이름을 정하지 않는다.
Result<void> CollectVariables(const nodegraph::GraphDocument& document,
                              const SoundGraphCatalog& catalog, Allocator& allocator,
                              Array<NamedNode>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const SoundDocumentNodeType* type = catalog.Find(node.type);
            if (type == nullptr || SoundNameScopeOf(type->role) != SoundNameScope::Variable) {
                continue;
            }

            auto name = ReadSoundMemberName(node, *type, allocator);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (name.Value().IsEmpty()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(NamedNode{&node, type, name.Value()}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// name 변수를 쓰는 Set 노드가 있는지다.
bool HasVariableSet(const Array<NamedNode>& nodes, StringView name) noexcept {
    for (const NamedNode& each : nodes) {
        if (each.type->role == SoundDocumentRole::VariableSet &&
            nodegraph::CompareNameText(each.name, name) == 0) {
            return true;
        }
    }

    return false;
}

// 새 변수 노드가 이을 변수다: 같은 타입의 변수 가운데 이름순 첫째(Set이면 Set이 아직 없는 것).
// 없으면 null이다.
const NamedNode* FindVariableToJoin(const Array<NamedNode>& nodes,
                                    const SoundDocumentNodeType& created) noexcept {
    const NamedNode* best = nullptr;
    for (const NamedNode& each : nodes) {
        const bool joins =
            each.type->valueType == created.valueType &&
            (created.role != SoundDocumentRole::VariableSet || !HasVariableSet(nodes, each.name));
        if (joins && (best == nullptr || nodegraph::CompareNameText(each.name, best->name) < 0)) {
            best = &each;
        }
    }

    return best;
}

} // namespace

Span<const StringView>
SoundGraphSchema::NodeIdentityFields(const nodegraph::NodeTypeDescriptor& type) const noexcept {
    static constexpr StringView NameField[] = {SoundMemberNameField};
    const SoundDocumentNodeType* found = catalog_.Find(type.type);
    return found != nullptr && SoundNameScopeOf(found->role) != SoundNameScope::None
               ? Span<const StringView>(NameField)
               : Span<const StringView>{};
}

Result<void> SoundGraphSchema::WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                                      const nodegraph::NodeTypeDescriptor& type,
                                                      nodegraph::GraphIdSource* ids,
                                                      Allocator& allocator,
                                                      Array<uint8>& out) const noexcept {
    out.Clear();
    const SoundDocumentNodeType* created = catalog_.Find(type.type);
    if (created == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TypeSchema* schema = SoundPropertiesSchema(*created);
    if (schema == nullptr) {
        return Result<void>::Success();
    }

    nodegraph::NodePropertyWriter writer(allocator, *schema);
    const SoundNameScope scope = SoundNameScopeOf(created->role);
    // 시험 노드(ids 없음)는 문서에 들지 않으므로 이름을 정하지 않는다.
    if (ids != nullptr && scope != SoundNameScope::None) {
        if (scope == SoundNameScope::Variable) {
            Array<NamedNode> variables(allocator);
            if (auto collected = CollectVariables(view.Document(), catalog_, allocator, variables);
                !collected) {
                return collected;
            }

            // 같은 변수의 노드는 처음 값까지 같아야 한다.
            if (const NamedNode* joined = FindVariableToJoin(variables, *created)) {
                return out.TryAppend(joined->node->properties.bytes.View());
            }
        }

        Array<String> names(allocator);
        if (auto collected =
                CollectSoundMemberNames(view.Document(), catalog_, scope, allocator, names);
            !collected) {
            return collected;
        }

        StringBuilder<> name(allocator);
        if (auto made = nodegraph::MakeUniqueNodeName(names.View(),
                                                      SoundMemberBaseName(created->role), name);
            !made) {
            return made;
        }

        if (auto written = writer.WriteText(SoundMemberNameField, name.View()); !written) {
            return written;
        }
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

Result<void> SoundGraphSchema::DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                                 const nodegraph::GraphNode& node,
                                                 Allocator& allocator,
                                                 nodegraph::GraphNodeTitle& out) const noexcept {
    (void)view;
    out.Clear();
    const SoundDocumentNodeType* type = catalog_.Find(node.type);
    if (type == nullptr || SoundNameScopeOf(type->role) == SoundNameScope::None) {
        return Result<void>::Success();
    }

    auto name = ReadSoundMemberName(node, *type, allocator);
    if (!name) {
        // 읽을 수 없는 속성은 컴파일이 진단한다. 제목은 종류 이름이다.
        return name.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(name.Error())
                                                      : Result<void>::Success();
    }

    if (name.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    const StringView prefix = type->role == SoundDocumentRole::VariableGet          ? "Get "
                              : type->role == SoundDocumentRole::VariableSet        ? "Set "
                              : type->role == SoundDocumentRole::VariableGetDelayed ? "Get Delayed "
                                                                                    : "";
    if (auto appended = out.name.TryAppend(prefix); !appended) {
        return appended;
    }

    return out.name.TryAppend(name.Value());
}

} // namespace rocks::soundgraph
