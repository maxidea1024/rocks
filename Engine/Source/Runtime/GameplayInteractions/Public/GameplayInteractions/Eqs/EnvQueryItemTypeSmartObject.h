#pragma once

#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Math/Vector3.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// Smart Object의 자리를 담는 EQS item 형식이다(UE UEnvQueryItemType_SmartObject —
// Docs/Design/SmartObject 7.1절). 거리와 방향 시험은 자리의 위치를 본다. 자리의 handle은 저장하지
// 않는 값이라 질의가 끝난 뒤 자리가 없어졌을 수 있다.
//
// 사용 예:
//   if (result->itemType->IsChildOf(EnvQueryItemTypeSmartObject::Get())) {
//       const SmartObjectSlotHandle best =
//           EnvQueryItemTypeSmartObject::Value(result->ItemRawMemory(0)).slot;
//   }
class ROCKS_GAMEPLAYINTERACTIONS_API EnvQueryItemTypeSmartObject final
    : public EnvQueryItemTypeVectorBase {
public:
    struct ValueType {
        // item을 만들 때 자리의 월드 위치다.
        Vec3d location;
        SmartObjectSlotHandle slot;
    };

    static const EnvQueryItemTypeSmartObject& Get() noexcept;

    static ValueType Value(const uint8* raw) noexcept;
    static void SetValue(uint8* raw, const ValueType& value) noexcept;

    Vec3d ItemLocation(World& world, const uint8* raw) const noexcept override;
    // Vector key면 위치를, SmartObjectSlotHandle을 담는 Struct key면 자리를 쓴다.
    bool StoreInBlackboard(World& world, BlackboardComponent& blackboard, BlackboardKey key,
                           const uint8* raw) const noexcept override;

private:
    // Get()만 만든다(형식은 주소로 비교한다).
    EnvQueryItemTypeSmartObject() noexcept;
};

} // namespace rocks
