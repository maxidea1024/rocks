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
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

// 붙인 노드의 이름·식별자·재경유 선언을 고친다(Docs/Design/MaterialEditor 13.6절 MED80 — UE
// PostPasteMaterialExpression, UMaterialExpressionNamedReroute*::PostCopyNode).
namespace rocks::material {

namespace {

constexpr StringView PastedIdField = "id";

// 이름이 문서에서 겹치지 않아야 하는 노드 묶음이다.
struct PastedNameGroup {
    StringView field;
    StringView types[2];
    // 붙일 때 새 id를 받는다(함수 핀의 식별자 — UE ConditionallyGenerateId(true)).
    bool hasId = false;
};

constexpr PastedNameGroup PastedNameGroups[] = {
    {"name", {MaterialRerouteDeclarationNodeTypeName, {}}, false},
    {"inputName", {MaterialFunctionInputNodeTypeName, {}}, true},
    {"outputName", {MaterialFunctionOutputNodeTypeName, MaterialLayerOutputNodeTypeName}, true},
};

bool IsInGroup(const PastedNameGroup& group, StringView type) noexcept {
    return type == group.types[0] || (!group.types[1].IsEmpty() && type == group.types[1]);
}

// 적지 않은 이름 대신 쓰는 이름이다.
StringView DefaultName(const MaterialNodeDefinition& definition, StringView field) noexcept {
    for (const MaterialPropertyTextDefault& entry : definition.textDefaults) {
        if (entry.field == field) {
            return entry.text;
        }
    }

    return {};
}

// 문서에서 group의 노드가 쓰는 이름을 모은다. 읽지 못하는 노드는 건너뛴다.
Result<void> CollectGroupNames(const nodegraph::GraphReadView& view,
                               const MaterialNodeCatalog& catalog, const PastedNameGroup& group,
                               Allocator& allocator, Array<String>& names) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const MaterialNodeDefinition* definition = catalog.Find(node.type);
            if (definition == nullptr || !IsInGroup(group, definition->type)) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), definition->propertiesSchema());
            auto name = reader ? reader.Value().ReadText(group.field)
                               : Result<StringView>::Failure(reader.Error());
            if (!name) {
                if (name.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(name.Error());
                }

                continue;
            }

            String copied(allocator);
            Result<void> kept = copied.TryAssign(name.Value());
            if (kept) {
                kept = names.TryPushBack(Move(copied));
            }

            if (!kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RenamePastedNode(const MaterialNodeDefinition& definition,
                              const PastedNameGroup& group, nodegraph::GraphIdSource& source,
                              Allocator& allocator, Array<String>& names,
                              Array<uint8>& properties) noexcept {
    const TypeSchema& schema = definition.propertiesSchema();
    auto reader = nodegraph::NodePropertyReader::Open(allocator, properties.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto stored = reader.Value().ReadText(group.field);
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    const StringView base =
        stored.Value().IsEmpty() ? DefaultName(definition, group.field) : stored.Value();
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
        return Result<void>::Failure(declaration.Error());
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
                                       Span<const nodegraph::GraphIdMapping> ids,
                                       nodegraph::GraphIdSource& source, Allocator& allocator,
                                       Span<nodegraph::GraphNode> nodes) const noexcept {
    // 속성이 깨진 노드는 그대로 붙인다. 까닭은 번역이 진단한다.
    const auto isFatal = [](const Result<void>& result) noexcept {
        return !result && result.Error() == ErrorCode::OutOfMemory;
    };
    for (nodegraph::GraphNode& node : nodes) {
        const MaterialNodeDefinition* definition = catalog_.Find(node.type);
        if (definition == nullptr || definition->type != MaterialRerouteUsageNodeTypeName) {
            continue;
        }

        const Result<void> redirected =
            RedirectPastedUsage(*definition, ids, allocator, node.properties.bytes);
        if (isFatal(redirected)) {
            return Result<void>::Failure(redirected.Error());
        }
    }

    for (const PastedNameGroup& group : PastedNameGroups) {
        Array<String> names(allocator);
        bool isCollected = false;
        for (nodegraph::GraphNode& node : nodes) {
            const MaterialNodeDefinition* definition = catalog_.Find(node.type);
            if (definition == nullptr || !IsInGroup(group, definition->type)) {
                continue;
            }

            if (!isCollected) {
                if (auto collected = CollectGroupNames(view, catalog_, group, allocator, names);
                    !collected) {
                    return collected;
                }

                isCollected = true;
            }

            const Result<void> renamed = RenamePastedNode(*definition, group, source, allocator,
                                                          names, node.properties.bytes);
            // 새 id를 받지 못한 함수 핀을 옛 id로 붙이면 호출 노드의 핀이 섞인다.
            if (isFatal(renamed)) {
                return Result<void>::Failure(renamed.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material
