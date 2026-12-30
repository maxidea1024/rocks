#pragma once

#include <Ai/Eqs/Items/EnvQueryItemType.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 위치·회전을 가진 item 형식의 기반이다(UE UEnvQueryItemType_VectorBase — Docs/Design/AiRuntime
// 11.4절). 거리·방향 시험이 이 형식의 item만 받는다. blackboard는 Vector key에 위치를 쓴다.
//
// 사용 예:
//   const auto& vectors = EnvQueryItemTypeVectorBase::Get();
//   if (type.IsChildOf(vectors)) { location = static_cast<const EnvQueryItemTypeVectorBase&>(type)
//                                               .ItemLocation(world, raw); }
class ROCKS_AI_API EnvQueryItemTypeVectorBase : public EnvQueryItemType {
public:
    // 추상 기반의 계층 표지다(값을 갖지 않는다).
    static const EnvQueryItemTypeVectorBase& Get() noexcept;

    // item 위치다(기본 0 — UE GetItemLocation).
    virtual Vec3d ItemLocation(World& world, const uint8* raw) const noexcept;

    // item 회전이다(기본 0 — UE GetItemRotation).
    virtual Rotator<double> ItemRotation(World& world, const uint8* raw) const noexcept;

    // "(X=…,Y=…,Z=…)"다(UE 소수점 없는 위치).
    Result<void> AppendDescription(World& world, const uint8* raw,
                                   String& out) const noexcept override;

    // Vector key면 위치를 쓴다.
    bool StoreInBlackboard(World& world, BlackboardComponent& blackboard, BlackboardKey key,
                           const uint8* raw) const noexcept override;

protected:
    constexpr EnvQueryItemTypeVectorBase(StringView name, uint16 valueSize,
                                         const EnvQueryItemType* parent) noexcept
        : EnvQueryItemType(name, valueSize, parent) {
    }
};

} // namespace rocks
