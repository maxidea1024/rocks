#include "PlumeNodePins.h"

#include <Core/Assert.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.generated.h>
#include <PlumeSchema/PlumeEventNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <PlumeSchema/PlumeSelectNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>

// 스크립트 그래프 도메인의 등록과 종류 조회다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.11.1·6.11.3·6.11.5절).
namespace rocks {

namespace {

// 종류 노드의 schema 판(6.11.3절 — 모두 1)이다.
constexpr uint32 PlumeCatalogNodeVersion = 1;

// 종류 하나의 등록 정보다(PlumeNodeKind 순서).
struct PlumeKindInfo {
    PlumeNodeKind kind;
    StringView displayName;
    StringView category;
    StringView tooltip;
    nodegraph::DynamicPinsFn dynamicPins;
};

constexpr PlumeKindInfo PlumeKindInfos[] = {
    {PlumeNodeKind::Input, "Input", "Parameters", "A script input parameter.",
     &plume_schema_pins::InputNodePins},
    {PlumeNodeKind::Output, "Output", "Output", "The output of the script or stage.",
     &plume_schema_pins::OutputNodePins},
    {PlumeNodeKind::MapGet, "Map Get", "Parameter Map", "Reads values from the parameter map.",
     &plume_schema_pins::MapGetNodePins},
    {PlumeNodeKind::MapSet, "Map Set", "Parameter Map", "Writes values to the parameter map.",
     &plume_schema_pins::PinListInputPins},
    {PlumeNodeKind::MapFor, "Map For", "Parameter Map",
     "Writes values to the parameter map once per iteration.",
     &plume_schema_pins::PinListInputPins},
    {PlumeNodeKind::Call, "Function Call", "Functions", "Calls a module or function script.",
     &plume_schema_pins::CallNodePins},
    {PlumeNodeKind::Assignment, "Assignment", "Parameter Map",
     "Assigns values to parameters in the map.", &plume_schema_pins::AssignmentNodePins},
    {PlumeNodeKind::Op, "Op", "Math", "A built-in operation.", &plume_schema_pins::OpNodePins},
    {PlumeNodeKind::CustomCode, "Custom Code", "Functions", "User shader code.",
     &plume_schema_pins::CustomCodeNodePins},
    {PlumeNodeKind::StaticSwitch, "Static Switch", "Flow",
     "Chooses its inputs at compile time from a static value.",
     &plume_schema_pins::StaticSwitchNodePins},
    {PlumeNodeKind::Select, "Select", "Flow", "Chooses its inputs from a selector value.",
     &plume_schema_pins::SelectNodePins},
    {PlumeNodeKind::If, "If", "Flow", "Chooses its inputs from a condition.",
     &plume_schema_pins::IfNodePins},
    {PlumeNodeKind::UsageSelect, "Select by Use", "Flow",
     "Chooses its inputs from the script usage.", &plume_schema_pins::UsageSelectNodePins},
    {PlumeNodeKind::TargetSelect, "Select by Sim Target", "Flow",
     "Chooses its inputs from the simulation target.", &plume_schema_pins::TargetSelectNodePins},
    {PlumeNodeKind::Convert, "Make, Break or Convert", "Conversion",
     "Moves components between values.", &plume_schema_pins::ConvertNodePins},
    {PlumeNodeKind::AutoConvert, "Auto Convert", "Conversion",
     "Converts between two connected types.", nullptr},
    {PlumeNodeKind::OutputTag, "Output Compile Tag", "Debug",
     "Reports values from the compiled script.", &plume_schema_pins::OutputTagNodePins},
    {PlumeNodeKind::ReadEvent, "Read Event", "Events", "Reads an event payload.",
     &plume_schema_pins::ReadEventNodePins},
    {PlumeNodeKind::WriteEvent, "Write Event", "Events", "Writes an event payload.",
     &plume_schema_pins::WriteEventNodePins},
    {PlumeNodeKind::EmitterRef, "Emitter", "Emitters", "Runs an emitter stage in a system script.",
     nullptr}};

static_assert(sizeof(PlumeKindInfos) / sizeof(PlumeKindInfos[0]) == PlumeNodeKindCount,
              "every node kind needs registration info");

// 핀 타입 표 이름의 접두다(6.11.1절 — 표 이름은 서로 달라야 경계 핀 타입 이름 조회가 된다).
constexpr StringView PinTypeNoneName = "none";
constexpr StringView PinTypeUserPrefix = "user#";
constexpr StringView PinTypeUnusedPrefix = "unused#";

// 10진 표기를 붙인다.
Result<void> AppendCatalogDecimal(String& out, uint32 value) noexcept {
    constexpr usize MaxDigits = 10;
    char digits[MaxDigits];
    usize count = 0;
    do {
        digits[MaxDigits - 1 - count] = static_cast<char>('0' + value % 10);
        value /= 10;
        ++count;
    } while (value != 0);

    return out.TryAppend(StringView(digits + MaxDigits - count, count));
}

// 비정적 자리 value(1..PlumeStaticPinTypeOffset-1)의 이름을 붙인다.
Result<void> AppendBaseTypeName(String& out, uint32 value) noexcept {
    if (value <= PlumeTypes::BuiltinCount) {
        return out.TryAppend(PlumeTypeRegistry::Name(PlumeTypeId{value}));
    }

    if (value >= PlumeTypes::FirstUserId) {
        if (auto prefix = out.TryAppend(PinTypeUserPrefix); !prefix) {
            return prefix;
        }

        return AppendCatalogDecimal(out, value);
    }

    if (auto prefix = out.TryAppend(PinTypeUnusedPrefix); !prefix) {
        return prefix;
    }

    return AppendCatalogDecimal(out, value);
}

// 정적 자리로 쓸 수 있는 기반 자리인지다(bool·int·사용자 자리 — 사용자 enum은 등록 뒤에 늘 수
// 있으므로 사용자 자리 전부).
bool CatalogStaticSlot(uint32 value) noexcept {
    return value == PlumeTypes::Bool.value || value == PlumeTypes::Int.value ||
           value >= PlumeTypes::FirstUserId;
}

// 핀 타입 id index의 표 이름을 붙인다.
Result<void> AppendPinTypeName(String& out, uint32 index) noexcept {
    if (index == 0) {
        return out.TryAppend(PinTypeNoneName);
    }

    if (index < PlumeStaticPinTypeOffset) {
        return AppendBaseTypeName(out, index);
    }

    const uint32 value = index - PlumeStaticPinTypeOffset;
    if (value == 0 || !CatalogStaticSlot(value)) {
        if (auto prefix = out.TryAppend(PinTypeUnusedPrefix); !prefix) {
            return prefix;
        }

        return AppendCatalogDecimal(out, index);
    }

    if (auto prefix = out.TryAppend(PlumeStaticPinTypePrefix); !prefix) {
        return prefix;
    }

    return AppendBaseTypeName(out, value);
}

nodegraph::PinTypeId CatalogMapType() noexcept {
    return PlumePinType(PlumeTypes::ParameterMap, false);
}

// 종류의 고정 핀을 out에 채운다(6.11.3절 표의 고정 이름 핀).
Result<void> BuildKindPins(PlumeNodeKind kind, NamePool& names,
                           Array<nodegraph::PinDescriptor>& out) noexcept {
    out.Clear();
    const auto add = [&names, &out](nodegraph::PinDirection direction, StringView name,
                                    nodegraph::PinTypeId type) noexcept {
        auto key = names.TryIntern(name);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        nodegraph::PinDescriptor pin = direction == nodegraph::PinDirection::Input
                                           ? nodegraph::InputPin(key.Value(), type, name)
                                           : nodegraph::OutputPin(key.Value(), type, name);
        if (type == CatalogMapType() || type == nodegraph::UnresolvedPinType) {
            pin.valuePolicy = nodegraph::PinValuePolicy::Hidden;
        }

        return out.TryPushBack(pin);
    };

    const auto mapPin = [&add](nodegraph::PinDirection direction, StringView name) noexcept {
        return add(direction, name, CatalogMapType());
    };

    constexpr auto In = nodegraph::PinDirection::Input;
    constexpr auto Out = nodegraph::PinDirection::Output;
    switch (kind) {
    case PlumeNodeKind::MapGet:
        return mapPin(In, plume_schema_pins::SourcePinName);
    case PlumeNodeKind::MapSet:
    case PlumeNodeKind::Assignment:
    case PlumeNodeKind::OutputTag:
    case PlumeNodeKind::ReadEvent: {
        if (auto source = mapPin(In, plume_schema_pins::SourcePinName); !source) {
            return source;
        }

        return mapPin(Out, plume_schema_pins::DestPinName);
    }
    case PlumeNodeKind::MapFor: {
        if (auto source = mapPin(In, plume_schema_pins::SourcePinName); !source) {
            return source;
        }

        if (auto count = add(In, plume_schema_pins::IterationCountPinName,
                             PlumePinType(PlumeTypes::Int, false));
            !count) {
            return count;
        }

        return mapPin(Out, plume_schema_pins::DestPinName);
    }
    case PlumeNodeKind::WriteEvent: {
        if (auto source = mapPin(In, plume_schema_pins::SourcePinName); !source) {
            return source;
        }

        if (auto condition =
                add(In, plume_schema_pins::ConditionPinName, PlumePinType(PlumeTypes::Bool, false));
            !condition) {
            return condition;
        }

        return mapPin(Out, plume_schema_pins::DestPinName);
    }
    case PlumeNodeKind::If:
        return add(In, plume_schema_pins::ConditionPinName, PlumePinType(PlumeTypes::Bool, false));
    case PlumeNodeKind::EmitterRef: {
        if (auto input = mapPin(In, plume_schema_pins::InputMapPinName); !input) {
            return input;
        }

        return mapPin(Out, plume_schema_pins::OutputMapPinName);
    }
    case PlumeNodeKind::AutoConvert: {
        if (auto input =
                add(In, plume_schema_pins::AutoConvertInPinName, nodegraph::UnresolvedPinType);
            !input) {
            return input;
        }

        return add(Out, plume_schema_pins::AutoConvertOutPinName, nodegraph::UnresolvedPinType);
    }
    default:
        return Result<void>::Success();
    }
}

Guid KindPropertiesStruct(PlumeNodeKind kind) noexcept {
    switch (kind) {
    case PlumeNodeKind::Input:
        return GeneratedType<PlumeInputNodeProperties>::Id();
    case PlumeNodeKind::Output:
        return GeneratedType<PlumeOutputNodeProperties>::Id();
    case PlumeNodeKind::MapGet:
    case PlumeNodeKind::MapSet:
    case PlumeNodeKind::MapFor:
    case PlumeNodeKind::If:
    case PlumeNodeKind::UsageSelect:
    case PlumeNodeKind::TargetSelect:
        return GeneratedType<PlumePinListProperties>::Id();
    case PlumeNodeKind::Call:
        return GeneratedType<PlumeCallNodeProperties>::Id();
    case PlumeNodeKind::Assignment:
        return GeneratedType<PlumeAssignmentNodeProperties>::Id();
    case PlumeNodeKind::Op:
        return GeneratedType<PlumeOpNodeProperties>::Id();
    case PlumeNodeKind::CustomCode:
        return GeneratedType<PlumeCustomCodeNodeProperties>::Id();
    case PlumeNodeKind::StaticSwitch:
        return GeneratedType<PlumeStaticSwitchNodeProperties>::Id();
    case PlumeNodeKind::Select:
        return GeneratedType<PlumeSelectNodeProperties>::Id();
    case PlumeNodeKind::Convert:
        return GeneratedType<PlumeConvertNodeProperties>::Id();
    case PlumeNodeKind::OutputTag:
        return GeneratedType<PlumeOutputTagNodeProperties>::Id();
    case PlumeNodeKind::ReadEvent:
    case PlumeNodeKind::WriteEvent:
        return GeneratedType<PlumeEventNodeProperties>::Id();
    case PlumeNodeKind::EmitterRef:
        return GeneratedType<PlumeEmitterRefNodeProperties>::Id();
    case PlumeNodeKind::AutoConvert:
        break;
    }

    // 자동 변환은 NodeGraph 변환 노드라 속성이 없다(6.11.2절 7).
    return Guid{};
}

} // namespace

PlumeSchemaCatalog::PlumeSchemaCatalog(Allocator& allocator) noexcept
    : allocator_(allocator), schema_(*this, allocator), entries_(allocator),
      pinTypeNames_(allocator), pinTypeInfos_(allocator) {
}

PlumeSchemaCatalog::~PlumeSchemaCatalog() noexcept {
    ROCKS_ASSERT(!registered_ && !schemaRegistered_);
}

Result<void> PlumeSchemaCatalog::Register(nodegraph::NodeTypeRegistry& registry,
                                          ModuleLease lease) noexcept {
    if (registered_ || schemaRegistered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto built = BuildPinTypes(); !built) {
        Rollback(registry);
        return built;
    }

    NamePool& names = registry.Names();
    auto domain = names.TryIntern(PlumeSchemaDomainName);
    if (!domain) {
        Rollback(registry);
        return Result<void>::Failure(domain.Error());
    }

    domain_ = domain.Value();
    for (uint32 index = 0; index < PlumeNodeKindCount; ++index) {
        auto type = names.TryIntern(PlumeNodeTypeName(static_cast<PlumeNodeKind>(index)));
        if (!type) {
            Rollback(registry);
            return Result<void>::Failure(type.Error());
        }

        typeNames_[index] = type.Value();
    }

    auto schema = registry.RegisterSchema(schema_, lease);
    if (!schema) {
        Rollback(registry);
        return Result<void>::Failure(schema.Error());
    }

    schemaId_ = schema.Value();
    schemaRegistered_ = true;
    if (auto types = RegisterTypes(registry, Move(lease)); !types) {
        Rollback(registry);
        return types;
    }

    registered_ = true;
    return Result<void>::Success();
}

Result<void> PlumeSchemaCatalog::BuildPinTypes() noexcept {
    pinTypeNames_.Clear();
    pinTypeInfos_.Clear();
    Array<uint32> ends(allocator_);
    if (auto reserved = ends.TryReserve(PlumePinTypeCount); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < PlumePinTypeCount; ++index) {
        if (auto appended = AppendPinTypeName(pinTypeNames_, index); !appended) {
            return appended;
        }

        (void)ends.TryPushBack(static_cast<uint32>(pinTypeNames_.View().ByteCount()));
    }

    // 이름 버퍼가 다 자란 뒤에 view를 만든다(자라는 동안 옮겨질 수 있다).
    if (auto reserved = pinTypeInfos_.TryReserve(PlumePinTypeCount); !reserved) {
        return reserved;
    }

    const StringView all = pinTypeNames_.View();
    uint32 begin = 0;
    for (const uint32 end : ends) {
        (void)pinTypeInfos_.TryPushBack(
            nodegraph::PinTypeInfo{StringView(all.Data() + begin, end - begin)});
        begin = end;
    }

    pinTypes_ = nodegraph::PinTypeTable{pinTypeInfos_.View()};
    return Result<void>::Success();
}

Result<void> PlumeSchemaCatalog::RegisterTypes(nodegraph::NodeTypeRegistry& registry,
                                               ModuleLease lease) noexcept {
    NamePool& names = registry.Names();
    Array<nodegraph::PinDescriptor> pins(allocator_);
    if (auto reserved = entries_.TryReserve(PlumeNodeKindCount); !reserved) {
        return reserved;
    }

    for (const PlumeKindInfo& info : PlumeKindInfos) {
        if (auto built = BuildKindPins(info.kind, names, pins); !built) {
            return built;
        }

        const Name type = typeNames_[static_cast<uint32>(info.kind)];
        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = type;
        descriptor.schemaVersion = PlumeCatalogNodeVersion;
        descriptor.propertiesStruct = KindPropertiesStruct(info.kind);
        descriptor.staticPins = pins.View();
        descriptor.dynamicPins = info.dynamicPins;
        descriptor.menu.displayName = info.displayName;
        descriptor.menu.category = info.category;
        descriptor.menu.tooltip = info.tooltip;
        // 출력 노드는 지우거나 복제하지 않는다(6.11.3절). 나머지는 기본에 비활성을 더한다.
        descriptor.capabilities =
            info.kind == PlumeNodeKind::Output
                ? nodegraph::NodeCapabilities::None
                : nodegraph::DefaultNodeCapabilities | nodegraph::NodeCapabilities::AllowDisable;
        auto registered = registry.RegisterNodeType(domain_, descriptor, lease);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        (void)entries_.TryPushBack(Entry{type, registered.Value()});
    }

    return Result<void>::Success();
}

void PlumeSchemaCatalog::Rollback(nodegraph::NodeTypeRegistry& registry) noexcept {
    while (!entries_.IsEmpty()) {
        (void)registry.UnregisterNodeType(entries_[entries_.Size() - 1].id);
        (void)entries_.TryPopBack();
    }

    if (schemaRegistered_) {
        (void)registry.UnregisterSchema(schemaId_);
        schemaRegistered_ = false;
    }

    domain_ = Name();
    for (Name& name : typeNames_) {
        name = Name();
    }

    pinTypes_ = nodegraph::PinTypeTable{};
    pinTypeInfos_.Clear();
    pinTypeNames_.Clear();
}

Result<void> PlumeSchemaCatalog::Unregister(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (!registered_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    while (!entries_.IsEmpty()) {
        auto removed = registry.UnregisterNodeType(entries_[entries_.Size() - 1].id);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            return removed;
        }

        (void)entries_.TryPopBack();
    }

    auto schema = registry.UnregisterSchema(schemaId_);
    if (!schema && schema.Error() != ErrorCode::NotFound) {
        return schema;
    }

    schemaRegistered_ = false;
    registered_ = false;
    Rollback(registry);
    return Result<void>::Success();
}

Name PlumeSchemaCatalog::TypeName(PlumeNodeKind kind) const noexcept {
    const auto index = static_cast<uint32>(kind);
    return index < PlumeNodeKindCount ? typeNames_[index] : Name();
}

bool PlumeSchemaCatalog::FindKind(Name type, PlumeNodeKind& out) const noexcept {
    if (type.IsNone()) {
        return false;
    }

    for (uint32 index = 0; index < PlumeNodeKindCount; ++index) {
        if (typeNames_[index] == type) {
            out = static_cast<PlumeNodeKind>(index);
            return true;
        }
    }

    return false;
}

} // namespace rocks
