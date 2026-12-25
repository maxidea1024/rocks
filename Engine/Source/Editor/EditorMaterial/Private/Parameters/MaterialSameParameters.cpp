#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialSameParameters.h"

#include "../GraphTools/MaterialNodeValue.h"
#include "MaterialParameterList.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

namespace {

using material::MaterialNodeDefinition;
using material::MaterialParameterMetadata;
using material::MaterialParameterType;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

constexpr StringView SameParameterIdField = "parameterId";

// 값이 아니면서 파라미터마다 하나인 필드다.
constexpr StringView SameParameterCommonFields[] = {SameParameterIdField, "group", "sortPriority",
                                                    "shared"};

// 파라미터 종류마다 값을 담는 필드다. 종류에 없는 이름은 건너뛴다.
constexpr StringView SameParameterValueFields[] = {
    "defaultValue",   "defaultR", "defaultG",       "defaultB",          "defaultA",
    "curve",          "atlas",    "texture",        "textureCollection", "sparseVolumeTexture",
    "virtualTexture", "font",     "fontTexturePage"};

bool HasParameterField(const TypeSchema& schema, StringView field) noexcept {
    for (const FieldSchema& entry : schema.fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == field) {
            return true;
        }
    }

    return false;
}

// 값을 서로 옮길 수 있는지다. 종류가 같아도 값의 필드가 다르면 옮기지 않는다(Scalar와 Curve Atlas
// Row — UE와 같다).
bool SameParameterValues(const MaterialNodeDefinition& left,
                         const MaterialNodeDefinition& right) noexcept {
    if (&left == &right) {
        return true;
    }

    for (const StringView field : SameParameterValueFields) {
        if (HasParameterField(left.propertiesSchema(), field) !=
            HasParameterField(right.propertiesSchema(), field)) {
            return false;
        }
    }

    return true;
}

// from의 파라미터 값을 target Record에 옮긴다. target의 나머지 필드는 그대로다.
Result<void> CopyParameterFields(Allocator& allocator, const MaterialNodeDefinition& fromDefinition,
                                 Span<const uint8> from, const MaterialNodeDefinition& definition,
                                 Array<uint8>& target) noexcept {
    const TypeSchema& schema = definition.propertiesSchema();
    const TypeSchema& fromSchema = fromDefinition.propertiesSchema();
    auto source = NodePropertyReader::Open(allocator, from, fromSchema);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto rest = NodePropertyReader::Open(allocator, target.View(), schema);
    if (!rest) {
        return Result<void>::Failure(rest.Error());
    }

    // 두 schema가 함께 가진 파라미터 필드다.
    Array<StringView> copied(allocator);
    const auto collect = [&](Span<const StringView> fields) noexcept {
        for (const StringView field : fields) {
            if (HasParameterField(schema, field) && HasParameterField(fromSchema, field)) {
                if (auto added = copied.TryPushBack(field); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    if (auto listed = collect(SameParameterCommonFields); !listed) {
        return listed;
    }

    if (auto listed = collect(SameParameterValueFields); !listed) {
        return listed;
    }

    NodePropertyWriter writer(allocator, schema);
    if (&schema == &fromSchema) {
        for (const StringView field : copied) {
            if (auto written = writer.CopyField(field, source.Value()); !written) {
                return written;
            }
        }
    } else {
        MaterialParameterMetadata metadata;
        if (auto read = fromDefinition.parameterValue(source.Value(), metadata); !read) {
            return Result<void>::Failure(read.Error());
        }

        if (metadata.type == MaterialParameterType::Vector) {
            // Channel Mask와 Vector는 기록하지 않은 색의 뜻이 다르다. 읽은 색을 쓴다.
            MaterialNodeValue color;
            for (usize index = 0; index < MaterialNodeValueChannels; ++index) {
                color.channels[index] = metadata.defaults[index];
            }

            if (auto written =
                    WriteMaterialNodeValue(allocator, writer, MaterialVectorParameterColor, color);
                !written) {
                return written;
            }
        }

        Array<StringView> others(allocator);
        for (const FieldSchema& entry : fromSchema.fields) {
            const StringView field(entry.name.Data(), entry.name.Size());
            if (copied.Contains(field)) {
                continue;
            }

            if (auto added = others.TryPushBack(field); !added) {
                return added;
            }
        }

        if (auto written = writer.CopyMatchingFields(source.Value(), others.View()); !written) {
            return written;
        }
    }

    if (auto written = writer.CopyFieldsExcept(rest.Value(), copied.View()); !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    target = Move(bytes.Value());
    return Result<void>::Success();
}

// properties의 id를 새로 받는다.
Result<void> RenewParameterId(Allocator& allocator, const MaterialNodeDefinition& definition,
                              nodegraph::GraphIdSource& ids, Array<uint8>& properties) noexcept {
    auto reader =
        NodePropertyReader::Open(allocator, properties.View(), definition.propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto id = ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    NodePropertyWriter writer(allocator, definition.propertiesSchema());
    if (auto written = writer.WriteGuid(SameParameterIdField, id.Value()); !written) {
        return written;
    }

    const StringView replaced[] = {SameParameterIdField};
    if (auto written = writer.CopyFieldsExcept(reader.Value(), replaced); !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    properties = Move(bytes.Value());
    return Result<void>::Success();
}

// 고친 노드 하나를 맞춘다.
class SameParameterMatch {
public:
    SameParameterMatch(Allocator& allocator, nodegraph::GraphIdSource& ids,
                       GraphNodePropertyChange& change,
                       Span<const MaterialParameterEntry> parameters) noexcept
        : allocator_(allocator), ids_(ids), change_(change), parameters_(parameters),
          asked_(change.nodes.Size()) {
    }

    Result<void> Run() noexcept {
        for (usize index = 0; index < asked_; ++index) {
            const MaterialParameterEntry* entry = Find(change_.nodes[index].place);
            if (entry == nullptr) {
                continue;
            }

            if (auto matched = Match(index, *entry); !matched) {
                return matched;
            }
        }

        return MatchDescriptions();
    }

private:
    const MaterialParameterEntry* Find(const GraphNodePlace& place) const noexcept {
        for (const MaterialParameterEntry& entry : parameters_) {
            if (entry.place == place) {
                return &entry;
            }
        }

        return nullptr;
    }

    // 함께 고치는 노드의 색인이다(없으면 IndexNone).
    usize EditOf(const GraphNodePlace& place) const noexcept {
        for (usize index = 0; index < change_.nodes.Size(); ++index) {
            if (change_.nodes[index].place == place) {
                return index;
            }
        }

        return IndexNone;
    }

    // 문서에서 entry 노드의 속성이다.
    Span<const uint8> Stored(const MaterialParameterEntry& entry) const noexcept {
        const nodegraph::Graph* graph = change_.view.FindGraph(entry.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change_.view.FindNode(*graph, entry.place.node) : nullptr;
        return node != nullptr ? node->properties.bytes.View() : Span<const uint8>();
    }

    // 고친 뒤의 이름을 out에 담는다.
    Result<void> EditedName(const MaterialNodeDefinition& definition, Span<const uint8> properties,
                            String& out) const noexcept {
        auto reader =
            NodePropertyReader::Open(allocator_, properties, definition.propertiesSchema());
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        MaterialParameterMetadata metadata;
        if (auto read = definition.parameterValue(reader.Value(), metadata); !read) {
            return Result<void>::Failure(read.Error());
        }

        return out.TryAssign(metadata.name);
    }

    static bool Shares(const MaterialParameterEntry& left,
                       const MaterialParameterEntry& right) noexcept {
        return left.type == right.type && SameParameterValues(*left.definition, *right.definition);
    }

    Result<void> Match(usize index, const MaterialParameterEntry& entry) noexcept {
        String name(allocator_);
        if (auto read = EditedName(*entry.definition, change_.nodes[index].properties.View(), name);
            !read) {
            return read;
        }

        const bool isRenamed = nodegraph::CompareNameText(name.View(), entry.name.View()) != 0;
        return isRenamed ? Rename(index, entry, name.View()) : Spread(index, entry);
    }

    // 이름이 바뀐 노드가 따를 파라미터를 찾아 맞춘다.
    Result<void> Rename(usize index, const MaterialParameterEntry& entry,
                        StringView name) noexcept {
        Array<uint8>& properties = change_.nodes[index].properties;
        bool isIdShared = entry.parameterId == Guid{};
        for (const MaterialParameterEntry& other : parameters_) {
            // 함께 고치는 노드는 옛 이름을 떠났을 수 있다.
            if (EditOf(other.place) != IndexNone) {
                continue;
            }

            if (Shares(entry, other) && SameMaterialParameterName(other.name.View(), name)) {
                return CopyParameterFields(allocator_, *other.definition, Stored(other),
                                           *entry.definition, properties);
            }

            isIdShared = isIdShared || other.parameterId == entry.parameterId;
        }

        // 여러 노드의 이름을 한꺼번에 바꾸면 모두 첫 노드의 파라미터가 된다.
        for (usize before = 0; before < index; ++before) {
            const MaterialParameterEntry* other = Find(change_.nodes[before].place);
            if (other == nullptr || !Shares(entry, *other)) {
                continue;
            }

            String taken(allocator_);
            if (auto read =
                    EditedName(*other->definition, change_.nodes[before].properties.View(), taken);
                !read) {
                return read;
            }

            if (SameMaterialParameterName(taken.View(), name)) {
                return CopyParameterFields(allocator_, *other->definition,
                                           change_.nodes[before].properties.View(),
                                           *entry.definition, properties);
            }
        }

        return isIdShared ? RenewParameterId(allocator_, *entry.definition, ids_, properties)
                          : Result<void>::Success();
    }

    // 이름이 같은 나머지 노드에 값을 옮긴다.
    Result<void> Spread(usize index, const MaterialParameterEntry& entry) noexcept {
        for (const MaterialParameterEntry& other : parameters_) {
            if (!Shares(entry, other) ||
                !SameMaterialParameterName(entry.name.View(), other.name.View()) ||
                EditOf(other.place) != IndexNone) {
                continue;
            }

            GraphNodePropertyEdit edit(allocator_);
            edit.place = other.place;
            if (auto copied = edit.properties.TryAppend(Stored(other)); !copied) {
                return copied;
            }

            if (auto copied = CopyParameterFields(allocator_, *entry.definition,
                                                  change_.nodes[index].properties.View(),
                                                  *other.definition, edit.properties);
                !copied) {
                return copied;
            }

            if (auto added = change_.nodes.TryPushBack(Move(edit)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> MatchDescriptions() noexcept {
        const usize asked = change_.descriptions.Size();
        for (usize index = 0; index < asked; ++index) {
            const MaterialParameterEntry* entry = Find(change_.descriptions[index].place);
            if (entry == nullptr) {
                continue;
            }

            for (const MaterialParameterEntry& other : parameters_) {
                if (!Shares(*entry, other) ||
                    !SameMaterialParameterName(entry->name.View(), other.name.View()) ||
                    HasDescription(other.place)) {
                    continue;
                }

                GraphNodeDescriptionEdit edit(allocator_);
                edit.place = other.place;
                Result<void> added =
                    edit.description.TryAssign(change_.descriptions[index].description.View());
                if (added) {
                    added = change_.descriptions.TryPushBack(Move(edit));
                }

                if (!added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    bool HasDescription(const GraphNodePlace& place) const noexcept {
        for (const GraphNodeDescriptionEdit& edit : change_.descriptions) {
            if (edit.place == place) {
                return true;
            }
        }

        return false;
    }

    Allocator& allocator_;
    nodegraph::GraphIdSource& ids_;
    GraphNodePropertyChange& change_;
    Span<const MaterialParameterEntry> parameters_;
    // 사용자가 고친 노드의 수다(그 뒤는 우리가 더한 것이다).
    const usize asked_;
};

// place가 파라미터 노드인지다.
bool IsParameterPlace(const GraphNodePropertyChange& change,
                      const material::MaterialNodeCatalog& catalog,
                      const GraphNodePlace& place) noexcept {
    const nodegraph::Graph* graph = change.view.FindGraph(place.graph);
    const nodegraph::GraphNode* node =
        graph != nullptr ? change.view.FindNode(*graph, place.node) : nullptr;
    const MaterialNodeDefinition* definition = node != nullptr ? catalog.Find(node->type) : nullptr;
    return definition != nullptr && definition->parameterValue != nullptr;
}

} // namespace

Result<void> MatchSameMaterialParameters(Allocator& allocator,
                                         const material::MaterialNodeCatalog& catalog,
                                         nodegraph::GraphIdSource& ids,
                                         GraphNodePropertyChange& change) noexcept {
    // 파라미터를 고칠 때만 문서를 훑는다.
    bool isNeeded = false;
    for (const GraphNodePropertyEdit& edit : change.nodes) {
        isNeeded = isNeeded || IsParameterPlace(change, catalog, edit.place);
    }

    for (const GraphNodeDescriptionEdit& edit : change.descriptions) {
        isNeeded = isNeeded || IsParameterPlace(change, catalog, edit.place);
    }

    if (!isNeeded) {
        return Result<void>::Success();
    }

    Array<MaterialParameterEntry> parameters(allocator);
    if (auto listed = CollectMaterialParameters(allocator, change.view, catalog, parameters);
        !listed) {
        return listed;
    }

    SameParameterMatch match(allocator, ids, change, parameters.View());
    return match.Run();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
