#include "ControlRigCallTarget.h"

#include <ControlRig/RigControlValueProperties.generated.h>
#include <ControlRig/RigAttributeProperties.generated.h>
#include <ControlRig/RigMetadataProperties.generated.h>
#include <ControlRig/RigModuleMetadataProperties.generated.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigSpaceValueProperties.generated.h>
#include <ControlRig/RigValueType.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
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
constexpr StringView RigField = "rig";

bool IsFlow(const ControlRigCatalogNode* type, Kind kind) noexcept {
    return type != nullptr && type->flow != nullptr && type->flow->kind == kind;
}

// 노드의 속성에 있는 이름이다. 노드의 바이트를 가리킨다. 읽을 수 없으면 비어 있다. 컴파일이
// 진단한다. 오류: 할당 실패.
Result<StringView> ReadRigNodeName(const nodegraph::GraphNode& node,
                                   const ControlRigCatalogNode& type,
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

// 함수의 시작 노드나 부르는 노드에 보일 함수의 이름이다. 이 문서의 함수를 부르면 함수의 지금
// 이름이고, 다른 rig의 것이면 마지막으로 가져온 이름이다. 오류: 할당 실패.
Result<StringView> FunctionTitle(const nodegraph::GraphDocument& document,
                                 const nodegraph::GraphNode& node,
                                 const ControlRigCatalogNode& type,
                                 const ControlRigCatalog& catalog, Allocator& allocator) noexcept {
    using Read = Result<StringView>;
    if (type.flow->kind == Kind::CallFunction) {
        auto target = ControlRigCallTarget::Read(node.properties.bytes.View(), allocator);
        if (!target) {
            return Read::Failure(target.Error());
        }

        const ControlRigFunctionNodes found =
            target.Value().rig == Guid{}
                ? FindControlRigFunction(document, target.Value().function, catalog)
                : ControlRigFunctionNodes();
        if (found.isValid) {
            return ReadRigNodeName(*found.input, *catalog.Find(found.input->type), allocator);
        }
    }

    return ReadRigNodeName(node, type, allocator);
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

            auto read = ReadRigNodeName(node, *type, allocator);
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

// Get Control Value와 Set Control Value에서 type과 이을 수 있는 핀의 타입이다. 없으면 거짓이다.
bool FindControlValueType(RigValueType type, RigControlValueType& out) noexcept {
    // 회전은 각도로 읽고 쓴다. 저절로 바뀐다.
    const RigValueType wanted = type == RigValueType::Quaternion ? RigValueType::Rotator : type;
    for (uint32 index = 0; index < RigControlValueTypeCount; ++index) {
        out = static_cast<RigControlValueType>(index);
        if (RigPinValueTypeOf(out) == wanted) {
            return true;
        }
    }

    return false;
}

// To World Space와 To Rig Space의 것이다. 벡터는 자리로 본다.
bool FindSpaceValueType(RigValueType type, RigSpaceValueType& out) noexcept {
    switch (type) {
    case RigValueType::Vec3:
        out = RigSpaceValueType::Position;
        return true;
    case RigValueType::Quaternion:
    case RigValueType::Rotator:
        out = RigSpaceValueType::Rotation;
        return true;
    case RigValueType::Transform:
        out = RigSpaceValueType::Transform;
        return true;
    default:
        return false;
    }
}

template <typename T>
Result<void> WriteType(const TypeSchema& schema, T type, Allocator& allocator,
                       Array<uint8>& properties) noexcept {
    const StringView fields[] = {TypeField};
    return RewriteFields(schema, fields, allocator, properties,
                         [type](nodegraph::NodePropertyWriter& writer) noexcept {
                             return writer.WriteEnum(TypeField, type);
                         });
}

// 메타데이터 노드의 타입을 끌어온 핀에 맞출지다. hasItem은 노드에 핀 Item이 있는지다.
bool FindMetadataType(const RigNodeType& node, bool hasItem, RigValueType type, bool isArray,
                      bool isFromOutput, RigMetadataType& out) noexcept {
    // 값 하나와 배열은 노드가 따로다.
    if (static_cast<uint32>(type) >= RigMetadataTypeCount ||
        node.key.EndsWith("MetadataArray") != isArray) {
        return false;
    }

    // 요소나 이름의 출력은 값이 아니라 Item이나 Name에 이으려는 것일 수 있다. 배열은 값뿐이다.
    const bool isUnclear =
        !isArray && (type == RigValueType::Name || (hasItem && type == RigValueType::Element));
    // 읽는 노드의 값은 Default와 Value 양쪽에 있고 쓰는 노드의 값은 입력뿐이다.
    const bool isWriter = node.kind == RigNodeKind::Execution;
    if (isFromOutput ? isUnclear : isWriter) {
        return false;
    }

    out = static_cast<RigMetadataType>(type);
    return true;
}

// 애니메이션 속성 노드의 타입을 끌어온 핀에 맞출지다.
bool FindAttributeType(const RigNodeType& node, RigValueType type, bool isFromOutput,
                       RigAttributeType& out) noexcept {
    // 이름의 출력은 값이 아니라 Name이나 Bone에 이으려는 것일 수 있다. 읽는 노드의 값은 Default와
    // Value 양쪽에 있고 쓰는 노드의 값은 입력뿐이다.
    const bool isWriter = node.kind == RigNodeKind::Execution;
    if (isFromOutput ? type == RigValueType::Name : isWriter) {
        return false;
    }

    // 각도로 적은 회전은 저절로 바뀐다.
    const RigValueType wanted = type == RigValueType::Rotator ? RigValueType::Quaternion : type;
    for (uint32 number = 0; number < RigAttributeTypeCount; ++number) {
        const auto each = static_cast<RigAttributeType>(number);
        if (RigPinValueTypeOf(each) == wanted) {
            out = each;
            return true;
        }
    }

    return false;
}

// 값의 타입을 속성으로 고르는 엔진 노드를 끌어온 핀에 맞춘다. 맞는 타입이 없으면 그대로 둔다.
Result<void> FitValueType(const RegisteredRigNode& node, const nodegraph::PinDescriptor& from,
                          Allocator& allocator, Array<uint8>& properties) noexcept {
    if (node.type.properties == nullptr || !IsRigValuePinType(from.type)) {
        return Result<void>::Success();
    }

    const TypeSchema& schema = node.type.properties();
    const RigValueType type = RigPinValueType(from.type);
    const bool isArray = IsRigArrayPinType(from.type);
    const bool isFromOutput = from.direction == nodegraph::PinDirection::Output;
    const bool hasItem = &schema == &GeneratedType<RigMetadataProperties>::Schema();
    if (hasItem || &schema == &GeneratedType<RigModuleMetadataProperties>::Schema()) {
        RigMetadataType found = RigMetadataType::Float;
        return FindMetadataType(node.type, hasItem, type, isArray, isFromOutput, found)
                   ? WriteType(schema, found, allocator, properties)
                   : Result<void>::Success();
    }

    if (isArray) {
        return Result<void>::Success();
    }

    if (&schema == &GeneratedType<RigAttributeProperties>::Schema()) {
        RigAttributeType found = RigAttributeType::Float;
        return FindAttributeType(node.type, type, isFromOutput, found)
                   ? WriteType(schema, found, allocator, properties)
                   : Result<void>::Success();
    }

    if (&schema == &GeneratedType<RigSpaceValueProperties>::Schema()) {
        RigSpaceValueType found = RigSpaceValueType::Position;
        return FindSpaceValueType(type, found) ? WriteType(schema, found, allocator, properties)
                                               : Result<void>::Success();
    }

    // 읽는 노드의 값은 출력이고 쓰는 노드의 값은 입력이다. 반대쪽 핀에서 끌어오면 다른 핀에
    // 이으려는 것이다.
    const bool isWriter = node.type.kind == RigNodeKind::Execution;
    RigControlValueType found = RigControlValueType::Float;
    if (&schema == &GeneratedType<RigControlValueProperties>::Schema() &&
        isWriter == isFromOutput && FindControlValueType(type, found)) {
        return WriteType(schema, found, allocator, properties);
    }

    return Result<void>::Success();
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
    if (created != nullptr && created->flow == nullptr) {
        return FitValueType(created->node, from, allocator, properties);
    }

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
                                         const nodegraph::GraphPasteContext& context,
                                         nodegraph::GraphIdSource& source, Allocator& allocator,
                                         Span<nodegraph::GraphNode> nodes) const noexcept {
    (void)context;
    (void)source;
    Array<String> names(allocator);
    bool isCollected = false;
    for (nodegraph::GraphNode& node : nodes) {
        const ControlRigCatalogNode* type = catalog_.Find(node.type);
        if (!IsFlow(type, Kind::NamedEvent)) {
            continue;
        }

        auto name = ReadRigNodeName(node, *type, allocator);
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

Result<void>
ControlRigGraphSchema::AdjustForeignNodes(Guid sourceAsset, Guid targetAsset, Allocator& allocator,
                                          Span<nodegraph::GraphNode> nodes) const noexcept {
    for (nodegraph::GraphNode& node : nodes) {
        const ControlRigCatalogNode* type = catalog_.Find(node.type);
        if (!IsFlow(type, Kind::CallFunction)) {
            continue;
        }

        auto target = ControlRigCallTarget::Read(node.properties.bytes.View(), allocator);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        // 읽을 수 없는 노드와 셋째 rig의 함수를 부르는 노드는 그대로 둔다.
        const Guid rig = target.Value().rig;
        if (target.Value().function == Guid{} || (rig != Guid{} && rig != targetAsset)) {
            continue;
        }

        const Guid changed = rig == Guid{} ? sourceAsset : Guid{};
        const StringView fields[] = {RigField};
        if (auto rewritten =
                RewriteFields(type->Properties()(), fields, allocator, node.properties.bytes,
                              [changed](nodegraph::NodePropertyWriter& writer) noexcept {
                                  return writer.WriteGuid(RigField, changed);
                              });
            !rewritten) {
            return rewritten;
        }
    }

    return Result<void>::Success();
}

bool ControlRigGraphSchema::CanPlaceNode(const nodegraph::Graph& context,
                                         const nodegraph::NodeTypeDescriptor& type) const noexcept {
    const ControlRigCatalogNode* placed = catalog_.Find(type.type);
    if (placed == nullptr || placed->flow == nullptr) {
        return true;
    }

    const bool isFunction = IsControlRigFunction(context);
    if (!IsBuiltWithControlRigFunction(placed->flow->kind)) {
        return !isFunction || !IsControlRigEvent(placed->flow->kind);
    }

    // context에는 놓은 노드가 이미 있다. 접힌 그래프 안에 놓았으면 context에 없다.
    uint32 count = 0;
    for (const nodegraph::GraphNode& node : context.nodes) {
        count += node.type == type.type ? 1 : 0;
    }

    return isFunction && count == 1;
}

Span<const StringView> ControlRigGraphSchema::NodeIdentityFields(
    const nodegraph::NodeTypeDescriptor& type) const noexcept {
    static constexpr StringView NameFields[] = {NameField};
    const ControlRigCatalogNode* found = catalog_.Find(type.type);
    return IsFlow(found, Kind::NamedEvent) || IsFlow(found, Kind::FunctionInput)
               ? Span<const StringView>(NameFields)
               : Span<const StringView>();
}

Result<void>
ControlRigGraphSchema::DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                         const nodegraph::GraphNode& node, Allocator& allocator,
                                         nodegraph::GraphNodeTitle& out) const noexcept {
    out.Clear();
    const ControlRigCatalogNode* type = catalog_.Find(node.type);
    // 함수의 노드는 메뉴 이름이 없으므로 여기서 언제나 제목을 준다.
    if (IsFlow(type, Kind::FunctionOutput)) {
        return out.name.TryAppend(type->DisplayName());
    }

    if (IsFlow(type, Kind::CallFunction) || IsFlow(type, Kind::FunctionInput)) {
        auto name = FunctionTitle(view.Document(), node, *type, catalog_, allocator);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        return out.name.TryAppend(name.Value().IsEmpty() ? type->DisplayName() : name.Value());
    }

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

    auto name = ReadRigNodeName(node, *type, allocator);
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
