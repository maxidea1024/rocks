#include "AnimationValueRecord.h"

#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

// 메뉴로 만드는 새 노드의 속성과 노드의 제목이다.
namespace rocks {

namespace {

constexpr StringView AnimationNameField = "name";
constexpr StringView SlotNameField = "slot";
constexpr StringView AllowSelfField = "allowSelf";
constexpr StringView AliasStatesField = "states";

constexpr bool IsAnimationState(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::State || kind == AnimationNodeKind::StateJunction;
}

// 이름이 겹치면 안 되는 종류인지다. 상태, 분기점, 별칭은 이름을 함께 쓴다.
constexpr bool SharesAnimationName(AnimationNodeKind left, AnimationNodeKind right) noexcept {
    const auto isMachinePart = [](AnimationNodeKind kind) noexcept {
        return IsAnimationState(kind) || kind == AnimationNodeKind::StateAlias;
    };
    return left == right || (isMachinePart(left) && isMachinePart(right));
}

// 새 노드의 이름이다. 겹치면 뒤에 번호가 붙는다. 비어 있으면 이름을 주지 않는다.
StringView NewAnimationNodeName(const AnimationNodeType& type) noexcept {
    switch (type.kind) {
    case AnimationNodeKind::SavePose:
        return "Pose";
    case AnimationNodeKind::StateMachine:
        return "StateMachine";
    case AnimationNodeKind::State:
        return "State";
    case AnimationNodeKind::StateJunction:
        return "Junction";
    case AnimationNodeKind::InputPose:
        return "Input";
    case AnimationNodeKind::CallGraph:
        return type.key == AnimationLayerNodeKey ? StringView("Layer") : StringView("Graph");
    default:
        return StringView();
    }
}

// 문서에서 kind와 겹치면 안 되는 이름을 모은다. 읽을 수 없는 노드는 건너뛴다. 컴파일이 진단한다.
Result<void> CollectAnimationNames(const nodegraph::GraphDocument& document, AnimationNodeKind kind,
                                   const AnimationGraphCatalog& catalog, Allocator& allocator,
                                   Array<String>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = catalog.Find(node.type);
            if (type == nullptr || !SharesAnimationName(type->kind, kind)) {
                continue;
            }

            auto read = ReadAnimationNodeName(node, *type, allocator);
            if (!read && read.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(read.Error());
            }

            if (!read || read.Value().IsEmpty()) {
                continue;
            }

            String name(allocator);
            if (auto assigned = name.TryAppend(read.Value()); !assigned) {
                return assigned;
            }

            if (auto pushed = out.TryPushBack(Move(name)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 종류의 이름 대신 노드의 이름만 보이는 종류다.
constexpr bool ShowsOnlyAnimationName(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::Parameter || kind == AnimationNodeKind::StateMachine ||
           kind == AnimationNodeKind::State || kind == AnimationNodeKind::StateJunction ||
           kind == AnimationNodeKind::StateAlias;
}

// document에 있는 상태나 분기점인지다.
bool HasAnimationState(const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog,
                       Guid id) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (const nodegraph::GraphNode* node = view.FindNode(graph, id)) {
            const AnimationNodeType* type = catalog.Find(node->type);
            return type != nullptr && IsAnimationState(type->kind);
        }
    }

    return false;
}

} // namespace

Result<void> AnimationGraphSchema::WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                                          const nodegraph::NodeTypeDescriptor& type,
                                                          nodegraph::GraphIdSource* ids,
                                                          Allocator& allocator,
                                                          Array<uint8>& out) const noexcept {
    out.Clear();
    const AnimationNodeType* created = catalog_.Find(type.type);
    if (created == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (created->properties == nullptr) {
        return Result<void>::Success();
    }

    nodegraph::NodePropertyWriter writer(allocator, created->properties());
    const StringView baseName = NewAnimationNodeName(*created);
    const bool uses = created->kind == AnimationNodeKind::UsePose;
    // 시험 노드(ids 없음)는 문서에 들어가지 않으므로 이름을 정하지 않는다.
    if (ids != nullptr && (!baseName.IsEmpty() || uses)) {
        Array<String> names(allocator);
        const AnimationNodeKind named = uses ? AnimationNodeKind::SavePose : created->kind;
        if (auto collected =
                CollectAnimationNames(view.Document(), named, catalog_, allocator, names);
            !collected) {
            return collected;
        }

        StringBuilder<> name(allocator);
        if (!uses) {
            if (auto made = nodegraph::MakeUniqueNodeName(names.View(), baseName, name); !made) {
                return made;
            }
        } else {
            // 저장한 자세 가운데 이름순으로 첫째를 읽는다. 없으면 비워 둔다.
            const String* first = nullptr;
            for (const String& each : names) {
                if (first == nullptr ||
                    nodegraph::CompareNameText(each.View(), first->View()) < 0) {
                    first = &each;
                }
            }

            if (first != nullptr) {
                if (auto appended = name.TryAppend(first->View()); !appended) {
                    return appended;
                }
            }
        }

        if (!name.View().IsEmpty()) {
            if (auto written = writer.WriteText(AnimationNameField, name.View()); !written) {
                return written;
            }
        }
    }

    if (created->key == AnimationSlotNodeKey) {
        if (auto written = writer.WriteText(SlotNameField, DefaultAnimationSlotName); !written) {
            return written;
        }
    }

    if (created->kind == AnimationNodeKind::StateTransition) {
        if (auto written = writer.WriteBool(AllowSelfField, true); !written) {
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

Result<void>
AnimationGraphSchema::RemapNodeReferences(const nodegraph::GraphReadView& view,
                                          const nodegraph::GraphNode& node,
                                          Span<const nodegraph::GraphIdMapping> ids,
                                          nodegraph::PropertyRecord& properties) const noexcept {
    const AnimationNodeType* type = catalog_.Find(node.type);
    if (type == nullptr || type->kind != AnimationNodeKind::StateAlias) {
        return Result<void>::Success();
    }

    const TypeSchema& schema = type->properties();
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch_, node.properties.bytes.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    Array<Guid> states(scratch_);
    if (auto read = reader.Value().ReadGuidArray(AliasStatesField, states); !read) {
        return read;
    }

    usize kept = 0;
    for (const Guid& state : states) {
        const nodegraph::GraphIdMapping* mapped = nullptr;
        for (const nodegraph::GraphIdMapping& mapping : ids) {
            mapped = mapping.from == state ? &mapping : mapped;
        }

        if (mapped != nullptr || HasAnimationState(view, catalog_, state)) {
            states[kept++] = mapped != nullptr ? mapped->to : state;
        }
    }

    const StringView remapped[] = {AliasStatesField};
    nodegraph::NodePropertyWriter writer(scratch_, schema);
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), remapped); !copied) {
        return copied;
    }

    if (auto written = writer.WriteGuidArray(AliasStatesField, states.View().Left(kept));
        !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    properties.bytes.Clear();
    return properties.bytes.TryAppend(bytes.Value().View());
}

Result<void>
AnimationGraphSchema::DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                        const nodegraph::GraphNode& node, Allocator& allocator,
                                        nodegraph::GraphNodeTitle& out) const noexcept {
    (void)view;
    out.Clear();
    const AnimationNodeType* type = catalog_.Find(node.type);
    if (type == nullptr) {
        return Result<void>::Success();
    }

    // 메뉴에 없는 노드는 메뉴 이름도 없으므로 여기서 준다.
    if (type->kind == AnimationNodeKind::Output || type->kind == AnimationNodeKind::StateEntry ||
        type->kind == AnimationNodeKind::ConditionOutput) {
        return out.name.TryAppend(type->displayName);
    }

    const bool nameOnly = ShowsOnlyAnimationName(type->kind);
    const bool named = nameOnly || type->kind == AnimationNodeKind::SavePose ||
                       type->kind == AnimationNodeKind::UsePose ||
                       type->kind == AnimationNodeKind::InputPose ||
                       type->kind == AnimationNodeKind::CallGraph;
    const bool isSlot = type->key == AnimationSlotNodeKey;
    if (!named && !isSlot) {
        return Result<void>::Success();
    }

    auto name = isSlot ? ReadAnimationSlotName(node, *type, allocator)
                       : ReadAnimationNodeName(node, *type, allocator);
    if (!name) {
        return name.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(name.Error())
                                                      : Result<void>::Success();
    }

    if (name.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    if (nameOnly) {
        return out.name.TryAppend(name.Value());
    }

    const StringView verb =
        type->kind == AnimationNodeKind::UsePose ? StringView("Use Pose") : type->displayName;
    StringBuilder<> title(allocator);
    if (auto formatted = title.TryAppendFormat("{} '{}'", verb, name.Value()); !formatted) {
        return formatted;
    }

    return out.name.TryAppend(title.View());
}

} // namespace rocks
