#include "MaterialNodeNames.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialReroute.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphPasteContext.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

// 붙인 노드의 이름·식별자·재경유 선언을 고친다(Docs/Design/MaterialEditor 13.6절 MED80 — UE
// PostPasteMaterialExpression, UMaterialExpressionNamedReroute*::PostCopyNode).
namespace rocks::material {

namespace {

constexpr StringView PastedIdField = "id";

// 속성을 읽지 못한 노드는 그대로 붙인다(까닭은 번역이 진단한다). 할당 실패만 붙여넣기를 멈춘다.
Result<void> KeepUnreadable(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error) : Result<void>::Success();
}

Result<void> RenamePastedNode(const MaterialNodeDefinition& definition,
                              const MaterialNodeNameGroup& group, nodegraph::GraphIdSource& source,
                              Allocator& allocator, Array<String>& names,
                              Array<uint8>& properties) noexcept {
    const TypeSchema& schema = definition.propertiesSchema();
    auto reader = nodegraph::NodePropertyReader::Open(allocator, properties.View(), schema);
    if (!reader) {
        return KeepUnreadable(reader.Error());
    }

    auto stored = reader.Value().ReadText(group.field);
    if (!stored) {
        return KeepUnreadable(stored.Error());
    }

    const StringView base = stored.Value().IsEmpty()
                                ? DefaultMaterialNodeName(definition, group.field)
                                : stored.Value();
    StringBuilder<> name(allocator);
    if (auto made = nodegraph::MakeUniqueNodeName(names.View(), base, name); !made) {
        return made;
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    if (auto written = writer.WriteText(group.field, name.View()); !written) {
        return written;
    }

    if (group.hasId) {
        const auto id = source.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto written = writer.WriteGuid(PastedIdField, id.Value()); !written) {
            return written;
        }
    }

    const StringView replaced[] = {group.field, PastedIdField};
    const Span<const StringView> skipped(replaced, group.hasId ? 2 : 1);
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), skipped); !copied) {
        return copied;
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    String kept(allocator);
    if (auto copied = kept.TryAssign(name.View()); !copied) {
        return copied;
    }

    properties = Move(record.Value());
    return names.TryPushBack(Move(kept));
}

// 선언도 함께 붙인 사용 노드는 붙인 선언을 가리킨다. 사용만 붙이면 문서의 선언 그대로다.
Result<void> RedirectPastedUsage(const MaterialNodeDefinition& definition,
                                 Span<const nodegraph::GraphIdMapping> ids, Allocator& allocator,
                                 Array<uint8>& properties) noexcept {
    const TypeSchema& schema = definition.propertiesSchema();
    auto reader = nodegraph::NodePropertyReader::Open(allocator, properties.View(), schema);
    auto declaration = reader ? reader.Value().ReadGuid(MaterialRerouteDeclarationField, Guid{})
                              : Result<Guid>::Failure(reader.Error());
    if (!declaration) {
        return KeepUnreadable(declaration.Error());
    }

    for (const nodegraph::GraphIdMapping& mapping : ids) {
        if (!(mapping.from == declaration.Value())) {
            continue;
        }

        nodegraph::NodePropertyWriter writer(allocator, schema);
        if (auto written = writer.WriteGuid(MaterialRerouteDeclarationField, mapping.to);
            !written) {
            return written;
        }

        const StringView replaced[] = {MaterialRerouteDeclarationField};
        if (auto copied = writer.CopyFieldsExcept(reader.Value(), replaced); !copied) {
            return copied;
        }

        auto record = writer.Finish();
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        properties = Move(record.Value());
        break;
    }

    return Result<void>::Success();
}

} // namespace

Result<void>
MaterialGraphSchema::AdjustPastedNodes(const nodegraph::GraphReadView& view,
                                       const nodegraph::GraphPasteContext& context,
                                       nodegraph::GraphIdSource& source, Allocator& allocator,
                                       Span<nodegraph::GraphNode> nodes) const noexcept {
    for (nodegraph::GraphNode& node : nodes) {
        const MaterialNodeDefinition* definition = catalog_.Find(node.type);
        if (definition == nullptr || definition->type != MaterialRerouteUsageNodeTypeName) {
            continue;
        }

        if (auto redirected =
                RedirectPastedUsage(*definition, context.ids, allocator, node.properties.bytes);
            !redirected) {
            return redirected;
        }
    }

    for (const MaterialNodeNameGroup& group : MaterialNodeNameGroups()) {
        Array<String> names(allocator);
        bool isCollected = false;
        for (nodegraph::GraphNode& node : nodes) {
            const MaterialNodeDefinition* definition = catalog_.Find(node.type);
            if (definition == nullptr || !group.Contains(definition->type)) {
                continue;
            }

            if (!isCollected) {
                if (auto collected =
                        CollectMaterialNodeNames(view, catalog_, group, Guid{}, allocator, names);
                    !collected) {
                    return collected;
                }

                isCollected = true;
            }

            // 새 id를 받지 못한 함수 핀을 옛 id로 붙이면 호출 노드의 핀이 섞인다.
            if (auto renamed = RenamePastedNode(*definition, group, source, allocator, names,
                                                node.properties.bytes);
                !renamed) {
                return renamed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material
