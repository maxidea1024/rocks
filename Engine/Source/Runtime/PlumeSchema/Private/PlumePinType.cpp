#include <NodeGraph/NodeTypeDescriptor.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePinType.h>

// 핀 타입 id 규칙과 노드 종류 이름이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.1·
// 6.11.3절).
namespace rocks {

namespace {

// PlumeNodeKind 순서다.
constexpr StringView PlumeNodeTypeNames[] = {
    "Plume.Input",       "Plume.Output",       "Plume.MapGet",     "Plume.MapSet",
    "Plume.MapFor",      "Plume.Call",         "Plume.Assignment", "Plume.Op",
    "Plume.CustomCode",  "Plume.StaticSwitch", "Plume.Select",     "Plume.If",
    "Plume.UsageSelect", "Plume.TargetSelect", "Plume.Convert",    "Plume.AutoConvert",
    "Plume.OutputTag",   "Plume.ReadEvent",    "Plume.WriteEvent", "Plume.EmitterRef"};

static_assert(sizeof(PlumeNodeTypeNames) / sizeof(PlumeNodeTypeNames[0]) == PlumeNodeKindCount,
              "every node kind needs a type name");

} // namespace

nodegraph::PinTypeId PlumePinType(PlumeTypeId type, bool isStatic) noexcept {
    if (!type.IsValid() || type.value >= PlumeStaticPinTypeOffset) {
        return 0;
    }

    return type.value + (isStatic ? PlumeStaticPinTypeOffset : 0);
}

PlumePinTypeRef PlumePinTypeOf(nodegraph::PinTypeId pin) noexcept {
    if (pin == 0 || pin >= PlumePinTypeCount) {
        return PlumePinTypeRef{};
    }

    const bool isStatic = pin >= PlumeStaticPinTypeOffset;
    const uint32 value = isStatic ? pin - PlumeStaticPinTypeOffset : pin;
    if (value == 0) {
        return PlumePinTypeRef{};
    }

    return PlumePinTypeRef{PlumeTypeId{value}, isStatic};
}

bool PlumeCanBeStatic(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Bool || type == PlumeTypes::Int) {
        return true;
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->typeClass == PlumeTypeClass::Enum;
}

bool PlumeIsKnownPinType(PlumePinTypeRef ref) noexcept {
    if (!ref.type.IsValid() || PlumeTypeRegistry::Layout(ref.type) == nullptr) {
        return false;
    }

    return !ref.isStatic || PlumeCanBeStatic(ref.type);
}

StringView PlumeNodeTypeName(PlumeNodeKind kind) noexcept {
    const auto index = static_cast<uint32>(kind);
    return index < PlumeNodeKindCount ? PlumeNodeTypeNames[index] : StringView();
}

} // namespace rocks
