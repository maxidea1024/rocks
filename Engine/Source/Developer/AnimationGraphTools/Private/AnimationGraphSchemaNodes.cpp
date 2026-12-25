#include "AnimationValueRecord.h"

#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

// 메뉴로 만드는 새 노드의 속성과 노드의 제목이다.
namespace rocks {

namespace {

constexpr StringView SavedPoseBaseName = "Pose";
constexpr StringView AnimationNameField = "name";
constexpr StringView SlotNameField = "slot";

// 문서에 있는 저장한 자세의 이름을 모은다. 읽을 수 없는 노드는 건너뛴다. 컴파일이 진단한다.
Result<void> CollectSavedPoseNames(const nodegraph::GraphDocument& document,
                                   const AnimationGraphCatalog& catalog, Allocator& allocator,
                                   Array<String>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = catalog.Find(node.type);
            if (type == nullptr || type->kind != AnimationNodeKind::SavePose) {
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
    const bool saves = created->kind == AnimationNodeKind::SavePose;
    const bool uses = created->kind == AnimationNodeKind::UsePose;
    // 시험 노드(ids 없음)는 문서에 들어가지 않으므로 이름을 정하지 않는다.
    if (ids != nullptr && (saves || uses)) {
        Array<String> names(allocator);
        if (auto collected = CollectSavedPoseNames(view.Document(), catalog_, allocator, names);
            !collected) {
            return collected;
        }

        StringBuilder<> name(allocator);
        if (saves) {
            if (auto made = nodegraph::MakeUniqueNodeName(names.View(), SavedPoseBaseName, name);
                !made) {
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

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphSchema::DescribeNodeTitle(const nodegraph::GraphNode& node,
                                                     Allocator& allocator,
                                                     String& out) const noexcept {
    out.Clear();
    const AnimationNodeType* type = catalog_.Find(node.type);
    const bool named = type != nullptr && (type->kind == AnimationNodeKind::Parameter ||
                                           type->kind == AnimationNodeKind::SavePose ||
                                           type->kind == AnimationNodeKind::UsePose);
    const bool isSlot = type != nullptr && type->key == AnimationSlotNodeKey;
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

    if (type->kind == AnimationNodeKind::Parameter) {
        return out.TryAppend(name.Value());
    }

    const StringView verb = isSlot                                      ? "Slot"
                            : type->kind == AnimationNodeKind::SavePose ? "Save Pose"
                                                                        : "Use Pose";
    StringBuilder<> title(allocator);
    if (auto formatted = title.TryAppendFormat("{} '{}'", verb, name.Value()); !formatted) {
        return formatted;
    }

    return out.TryAppend(title.View());
}

} // namespace rocks
