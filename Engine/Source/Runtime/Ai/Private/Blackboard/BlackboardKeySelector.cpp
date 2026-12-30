#include "../AiLog.h"
#include "BlackboardKeyRules.h"

#include <Ai/Blackboard/BlackboardKeyFilter.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Core/Text/String.h>
#include <Object/TypeRegistry.h>

// blackboard key 선택자다(UE FBlackboardKeySelector — Docs/Design/AiRuntime 2.7절).
namespace rocks {

namespace {

bool BlackboardFilterAllowsAny(const Array<BlackboardKeyFilter>& filters,
                               const BlackboardKeyType& keyType, TypeRegistry& types) noexcept {
    if (filters.IsEmpty()) {
        return true;
    }

    for (const BlackboardKeyFilter& filter : filters) {
        if (filter.Allows(keyType, types)) {
            return true;
        }
    }

    return false;
}

} // namespace

bool BlackboardKeyFilter::Allows(const BlackboardKeyType& keyType,
                                 TypeRegistry& types) const noexcept {
    if (keyType.kind != kind) {
        return false;
    }

    switch (kind) {
    case BlackboardKeyKind::Object:
    case BlackboardKeyKind::Class: {
        // UE: FilterObject->BaseClass == BaseClass ||
        // BaseClass->IsChildOf(FilterObject->BaseClass). 0 TypeId는 Object다(모든 클래스가 그
        // 파생).
        if (keyType.baseClass == baseClass || baseClass == Guid{}) {
            return true;
        }

        if (keyType.baseClass == Guid{}) {
            return false;
        }

        auto derived = types.IsA(keyType.baseClass, baseClass);
        return derived && derived.Value();
    }
    case BlackboardKeyKind::Enum:
        return keyType.enumType == enumType;
    case BlackboardKeyKind::Struct:
        // UE: FilterClass->DefaultValue.GetScriptStruct() == DefaultValue.GetScriptStruct().
        return keyType.StructType() == structType;
    default:
        return true;
    }
}

Result<void> BlackboardKeySelector::TryCopyFrom(const BlackboardKeySelector& other) noexcept {
    Array<BlackboardKeyFilter> filters(allowedTypes.GetAllocator());
    auto copied = filters.TryAppend(other.allowedTypes);
    if (!copied) {
        return copied;
    }

    allowedTypes = Move(filters);
    selectedKeyName = other.selectedKeyName;
    noneIsAllowedValue = other.noneIsAllowedValue;
    selectedKeyId = other.selectedKeyId;
    selectedKeyKind = other.selectedKeyKind;
    return Result<void>::Success();
}

Result<void> BlackboardKeySelector::AddFilter(BlackboardKeyKind kind, const Guid& baseClass,
                                              const Guid& enumType) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = kind;
    filter.baseClass = baseClass;
    filter.enumType = enumType;
    return allowedTypes.TryPushBack(filter);
}

Result<void> BlackboardKeySelector::AddStructFilter(const Guid& structType) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Struct;
    filter.structType = structType;
    return allowedTypes.TryPushBack(filter);
}

Result<void> BlackboardKeySelector::AddObjectFilter(const Guid& baseClass) noexcept {
    return AddFilter(BlackboardKeyKind::Object, baseClass, Guid{});
}

Result<void> BlackboardKeySelector::AddClassFilter(const Guid& baseClass) noexcept {
    return AddFilter(BlackboardKeyKind::Class, baseClass, Guid{});
}

Result<void> BlackboardKeySelector::AddEnumFilter(const Guid& enumType) noexcept {
    return AddFilter(BlackboardKeyKind::Enum, Guid{}, enumType);
}

Result<void> BlackboardKeySelector::AddIntFilter() noexcept {
    return AddFilter(BlackboardKeyKind::Int, Guid{}, Guid{});
}

Result<void> BlackboardKeySelector::AddFloatFilter() noexcept {
    return AddFilter(BlackboardKeyKind::Float, Guid{}, Guid{});
}

Result<void> BlackboardKeySelector::AddBoolFilter() noexcept {
    return AddFilter(BlackboardKeyKind::Bool, Guid{}, Guid{});
}

Result<void> BlackboardKeySelector::AddVectorFilter() noexcept {
    return AddFilter(BlackboardKeyKind::Vector, Guid{}, Guid{});
}

Result<void> BlackboardKeySelector::AddRotatorFilter() noexcept {
    return AddFilter(BlackboardKeyKind::Rotator, Guid{}, Guid{});
}

Result<void> BlackboardKeySelector::AddStringFilter() noexcept {
    return AddFilter(BlackboardKeyKind::String, Guid{}, Guid{});
}

Result<void> BlackboardKeySelector::AddNameFilter() noexcept {
    return AddFilter(BlackboardKeyKind::Name, Guid{}, Guid{});
}

bool BlackboardKeySelector::ResolveSelectedKey(const BlackboardLayout& layout,
                                               TypeRegistry& types) noexcept {
    if (selectedKeyName.IsNone() && noneIsAllowedValue) {
        return true;
    }

    if (selectedKeyName.IsNone()) {
        // UE InitSelection: 안쪽 루프만 끊으므로 부모 쪽 에셋의 첫 맞는 key가 앞의 것을 덮는다.
        for (usize level = 0; level < layout.ChainLength(); ++level) {
            const usize first = layout.ChainFirstKey(level);
            const usize count = layout.ChainKeyCount(level);
            for (usize index = first; index < first + count; ++index) {
                const BlackboardKey key = static_cast<BlackboardKey>(index);
                if (BlackboardFilterAllowsAny(allowedTypes, *layout.KeyType(key), types)) {
                    selectedKeyName = layout.KeyName(key);
                    break;
                }
            }
        }
    }

    selectedKeyId = layout.KeyId(selectedKeyName);
    if (selectedKeyId == InvalidBlackboardKey) {
        String keyText(allowedTypes.GetAllocator());
        (void)blackboard::AppendNameText(layout.Names(), selectedKeyName, keyText);
        Log::Warning(LogBlackboard,
                     "Failed to find key '{Key}' in BB asset {Asset}. BB Key Selector will be set "
                     "to 'Invalid'",
                     keyText.View(), layout.AssetName());
        return noneIsAllowedValue;
    }

    selectedKeyKind = layout.KeyType(selectedKeyId)->kind;
    return true;
}

} // namespace rocks
