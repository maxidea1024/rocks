#include "../GameplayInteractionsLog.h"

#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/TypeTraits.h>
#include <GameplayInteractions/Eqs/EnvQueryItemTypeSmartObject.h>
#include <Platform/Memory.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>

// Smart Object의 자리를 담는 EQS item 형식이다(UE EnvQueryItemType_SmartObject.cpp —
// Docs/Design/SmartObject 7.1절).
namespace rocks {

static_assert(IsTriviallyCopyableV<EnvQueryItemTypeSmartObject::ValueType>,
              "EQS item values are copied as bytes (AiRuntime AID65)");

EnvQueryItemTypeSmartObject::EnvQueryItemTypeSmartObject() noexcept
    : EnvQueryItemTypeVectorBase("SmartObject", sizeof(ValueType),
                                 &EnvQueryItemTypeVectorBase::Get()) {
}

const EnvQueryItemTypeSmartObject& EnvQueryItemTypeSmartObject::Get() noexcept {
    static const EnvQueryItemTypeSmartObject smartObjects;
    return smartObjects;
}

EnvQueryItemTypeSmartObject::ValueType
EnvQueryItemTypeSmartObject::Value(const uint8* raw) noexcept {
    // item 자료는 정렬되어 있지 않을 수 있다.
    ValueType value;
    platform::MemoryCopy(&value, raw, sizeof(ValueType));
    return value;
}

void EnvQueryItemTypeSmartObject::SetValue(uint8* raw, const ValueType& value) noexcept {
    platform::MemoryCopy(raw, &value, sizeof(ValueType));
}

Vec3d EnvQueryItemTypeSmartObject::ItemLocation(World& world, const uint8* raw) const noexcept {
    static_cast<void>(world);
    return Value(raw).location;
}

bool EnvQueryItemTypeSmartObject::StoreInBlackboard(World& world, BlackboardComponent& blackboard,
                                                    BlackboardKey key,
                                                    const uint8* raw) const noexcept {
    if (EnvQueryItemTypeVectorBase::StoreInBlackboard(world, blackboard, key, raw)) {
        return true;
    }

    if (!blackboard.IsKeyOfKind(key, BlackboardKeyKind::Struct)) {
        return false;
    }

    const auto written = blackboard.SetValueAsStruct(key, Value(raw).slot);
    // 다른 struct를 담는 key는 맞지 않는 key일 뿐이다.
    if (!written && written.Error() != ErrorCode::TypeMismatch) {
        Log::Error(LogGameplayInteractions,
                   "An EQS smart object slot can't be stored in the blackboard: {Error}",
                   ErrorCodeName(written.Error()));
    }

    return written.IsOk();
}

} // namespace rocks
