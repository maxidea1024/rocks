#pragma once

#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Actor를 가리키는 item 형식의 기반이다(UE UEnvQueryItemType_ActorBase — Docs/Design/AiRuntime
// 11.4절). blackboard는 부모(Vector key 위치)가 못 쓰면 Object key에 Actor를 쓴다. 설명은 Actor
// 이름(풀리지 않으면 None)이다.
//
// 사용 예:
//   const ObjectHandle actor =
//       static_cast<const EnvQueryItemTypeActorBase&>(type).ItemActor(raw);
class ROCKS_AI_API EnvQueryItemTypeActorBase : public EnvQueryItemTypeVectorBase {
public:
    // 추상 기반의 계층 표지다.
    static const EnvQueryItemTypeActorBase& Get() noexcept;

    // item Actor다(기본 null — UE GetActor).
    virtual ObjectHandle ItemActor(const uint8* raw) const noexcept;

    Result<void> AppendDescription(World& world, const uint8* raw,
                                   String& out) const noexcept override;

    bool StoreInBlackboard(World& world, BlackboardComponent& blackboard, BlackboardKey key,
                           const uint8* raw) const noexcept override;

protected:
    constexpr EnvQueryItemTypeActorBase(StringView name, uint16 valueSize,
                                        const EnvQueryItemType* parent) noexcept
        : EnvQueryItemTypeVectorBase(name, valueSize, parent) {
    }
};

} // namespace rocks
