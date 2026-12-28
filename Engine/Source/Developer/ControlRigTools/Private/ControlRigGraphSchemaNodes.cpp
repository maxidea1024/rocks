#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigValueType.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigGraphSchema.h>
#include <ControlRigTools/ControlRigPinType.h>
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

using Kind = ControlRigFlowKind;

constexpr StringView NameField = "name";
constexpr StringView TypeField = "type";
constexpr StringView IsArrayField = "isArray";
constexpr StringView EnumTypeField = "enumType";

bool IsFlow(const ControlRigCatalogNode* type, Kind kind) noexcept {
    return type != nullptr && type->flow != nullptr && type->flow->kind == kind;
}

// 노드의 속성에 있는 이름이다. 노드의 바이트를 가리킨다. 읽을 수 없으면 비어 있다. 컴파일이
// 진단한다. 오류: 할당 실패.
Result<StringView> ReadNodeName(const nodegraph::GraphNode& node, const ControlRigCatalogNode& type,
                                Allocator& allocator) noexcept {
    using Read = Result<StringView>;
    auto reader =
        OpenRigNodeProperties(type.Properties()(), node.properties.bytes.View(), allocator);
    auto name = reader ? reader.Value().ReadText(NameField) : Read::Failure(reader.Error());
    if (!name && name.Error() != ErrorCode::OutOfMemory) {
        return Read::Success(StringView());
    }

    return name;
}

// 문서에 있는 이벤트의 이름을 모은다.
Result<void> CollectEventNames(const nodegraph::GraphDocument& document,
                               const ControlRigCatalog& catalog, Allocator& allocator,
                               Array<String>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const ControlRigCatalogNode* type = catalog.Find(node.type);
            if (!IsFlow(type, Kind::NamedEvent)) {
                continue;
            }

            auto read = ReadNodeName(node, *type, allocator);
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            if (read.Value().IsEmpty()) {
                continue;
            }

            String name(allocator);
            if (auto assigned = name.TryAssign(read.Value()); !assigned) {
                return assigned;
            }

            if (auto pushed = out.TryPushBack(Move(name)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 새 이벤트의 이름이나, 부를 이벤트의 이름(이름순으로 첫째)이다. 없으면 비어 있다.
Result<void> ChooseEventName(const Array<String>& names, Kind kind, StringBuilder<>& out) noexcept {
    if (kind == Kind::NamedEvent) {
        return nodegraph::MakeUniqueNodeName(names.View(), "Event", out);
    }

    const String* first = nullptr;
    for (const String& each : names) {
        if (first == nullptr || nodegraph::CompareNameText(each.View(), first->View()) < 0) {
            first = &each;
        }
    }

    return first != nullptr ? out.TryAppend(first->View()) : Result<void>::Success();
}

// source에서 fields만 빼고 옮긴 것에 write가 나머지를 적어 properties를 바꾼다.
template <typename Write>
Result<void> RewriteFields(const TypeSchema& schema, Span<const StringView> fields,
                           Allocator& allocator, Array<uint8>& properties, Write write) noexcept {
    auto reader = OpenRigNodeProperties(schema, properties.View(), allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), fields); !copied) {
        return copied;
    }

    if (auto written = write(writer); !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    properties.Clear();
    return properties.TryAppend(bytes.Value().View());
}

} // namespace

Result<void> ControlRigGraphSchema::WriteNewNodeProperties(
    const nodegraph::GraphReadView& view, const nodegraph::NodeTypeDescriptor& type,
    nodegraph::GraphIdSource* ids, Allocator& allocator, Array<uint8>& out) const noexcept {
    out.Clear();
    const ControlRigCatalogNode* created = catalog_.Find(type.type);
    if (created == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const RigPropertiesSchemaFn properties = created->Properties();
    if (properties == nullptr) {
        return Result<void>::Success();
    }

    nodegraph::NodePropertyWriter writer(allocator, properties());
    const bool isNamed = IsFlow(created, Kind::NamedEvent) || IsFlow(created, Kind::CallEvent);
    // 시험 노드(ids 없음)는 문서에 들어가지 않으므로 이름을 정하지 않는다.
    if (isNamed && ids != nullptr) {
        Array<String> names(allocator);
        if (auto collected = CollectEventNames(view.Document(), catalog_, allocator, names);
            !collected) {
            return collected;
        }

        StringBuilder<> name(allocator);
        if (auto chosen = ChooseEventName(names, created->flow->kind, name); !chosen) {
            return chosen;
        }

        if (!name.View().IsEmpty()) {
            if (auto written = writer.WriteText(NameField, name.View()); !written) {
                return written;
            }
        }
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

Result<void> ControlRigGraphSchema::FitNewNodeToPin(const nodegraph::NodeTypeDescriptor& type,
                                                    const nodegraph::PinDescriptor& from,
                                                    Allocator& allocator,
                                                    Array<uint8>& properties) const noexcept {
    const ControlRigCatalogNode* created = catalog_.Find(type.type);
    const bool picksType = IsFlow(created, Kind::GetVariable) ||
                           IsFlow(created, Kind::SetVariable) || IsFlow(created, Kind::Constant);
    const bool isSwitch = IsFlow(created, Kind::Switch);
    const ControlRigEnum* found = catalog_.PinTypes().Enum(from.type);
    if ((!picksType && !isSwitch) || !IsRigValuePinType(from.type) ||
        (isSwitch && (found == nullptr || IsRigArrayPinType(from.type)))) {
        return Result<void>::Success();
    }

    const StringView fields[] = {EnumTypeField, TypeField, IsArrayField};
    // Switch에는 열거형만 있다.
    const Span<const StringView> changed(fields, isSwitch ? 1 : 3);
    return RewriteFields(
        created->Properties()(), changed, allocator, properties,
        [&](nodegraph::NodePropertyWriter& writer) noexcept {
            if (found != nullptr) {
                if (auto written = writer.WriteText(EnumTypeField, found->name.View()); !written) {
                    return written;
                }
            }

            if (isSwitch) {
                return Result<void>::Success();
            }

            if (auto written = writer.WriteEnum(TypeField, RigPinValueType(from.type)); !written) {
                return written;
            }

            return writer.WriteBool(IsArrayField, IsRigArrayPinType(from.type));
        });
}

Result<void>
ControlRigGraphSchema::AdjustPastedNodes(const nodegraph::GraphReadView& view,
                                         Span<const nodegraph::GraphIdMapping> ids,
                                         nodegraph::GraphIdSource& source, Allocator& allocator,
                                         Span<nodegraph::GraphNode> nodes) const noexcept {
    (void)ids;
    (void)source;
    Array<String> names(allocator);
    bool isCollected = false;
    for (nodegraph::GraphNode& node : nodes) {
        const ControlRigCatalogNode* type = catalog_.Find(node.type);
        if (!IsFlow(type, Kind::NamedEvent)) {
            continue;
        }

        auto name = ReadNodeName(node, *type, allocator);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (name.Value().IsEmpty()) {
            continue;
        }

        if (!isCollected) {
            if (auto collected = CollectEventNames(view.Document(), catalog_, allocator, names);
                !collected) {
                return collected;
            }

            isCollected = true;
        }

        StringBuilder<> unique(allocator);
        if (auto made = nodegraph::MakeUniqueNodeName(names.View(), name.Value(), unique); !made) {
            return made;
        }

        // 함께 붙인 이벤트끼리도 겹치지 않게 한다.
        String kept(allocator);
        if (auto assigned = kept.TryAssign(unique.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = names.TryPushBack(Move(kept)); !pushed) {
            return pushed;
        }

        if (unique.View() == name.Value()) {
            continue;
        }

        const StringView fields[] = {NameField};
        if (auto rewritten =
                RewriteFields(type->Properties()(), fields, allocator, node.properties.bytes,
                              [&](nodegraph::NodePropertyWriter& writer) noexcept {
                                  return writer.WriteText(NameField, unique.View());
                              });
            !rewritten) {
            return rewritten;
        }
    }

    return Result<void>::Success();
}

Span<const StringView> ControlRigGraphSchema::NodeIdentityFields(
    const nodegraph::NodeTypeDescriptor& type) const noexcept {
    static constexpr StringView EventFields[] = {NameField};
    return IsFlow(catalog_.Find(type.type), Kind::NamedEvent) ? Span<const StringView>(EventFields)
                                                              : Span<const StringView>();
}

Result<void>
ControlRigGraphSchema::DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                         const nodegraph::GraphNode& node, Allocator& allocator,
                                         nodegraph::GraphNodeTitle& out) const noexcept {
    (void)view;
    out.Clear();
    const ControlRigCatalogNode* type = catalog_.Find(node.type);
    StringView verb;
    if (IsFlow(type, Kind::CallEvent)) {
        verb = "Call ";
    } else if (IsFlow(type, Kind::GetVariable)) {
        verb = "Get ";
    } else if (IsFlow(type, Kind::SetVariable)) {
        verb = "Set ";
    } else if (!IsFlow(type, Kind::NamedEvent)) {
        return Result<void>::Success();
    }

    auto name = ReadNodeName(node, *type, allocator);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto added = out.name.TryAppend(verb); !added) {
        return added;
    }

    return out.name.TryAppend(name.Value());
}

} // namespace rocks
