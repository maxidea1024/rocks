#pragma once

#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Core/Containers/Span.h>

namespace rocks {

struct EnvQueryContextData;

// Actor item 형식이다(UE UEnvQueryItemType_Actor — Docs/Design/AiRuntime 11.4절). 값은 World
// ObjectHandle(세대 handle — UE FWeakObjectPtr처럼 Actor가 사라지면 풀리지 않는다)이고 위치·
// 회전은 Actor transform, 풀리지 않으면 AiInvalidLocation·AiInvalidRotation이다.
//
// 사용 예:
//   instance.AddItemData<EnvQueryItemTypeActor>(enemy);
//   EnvQueryItemTypeActor::SetContextHelper(contextData, querierActor);
class ROCKS_AI_API EnvQueryItemTypeActor final : public EnvQueryItemTypeActorBase {
public:
    using ValueType = ObjectHandle;

    static const EnvQueryItemTypeActor& Get() noexcept;

    static ObjectHandle Value(const uint8* raw) noexcept;
    static void SetValue(uint8* raw, ObjectHandle value) noexcept;

    // context 자료를 Actor 하나·여럿으로 채운다(null도 값 하나 — UE SetContextHelper). 오류: 할당
    // 실패(자료는 빈다).
    static Result<void> SetContextHelper(EnvQueryContextData& data, ObjectHandle actor) noexcept;
    static Result<void> SetContextHelper(EnvQueryContextData& data,
                                         Span<const ObjectHandle> actors) noexcept;

    Vec3d ItemLocation(World& world, const uint8* raw) const noexcept override;
    Rotator<double> ItemRotation(World& world, const uint8* raw) const noexcept override;
    ObjectHandle ItemActor(const uint8* raw) const noexcept override;

private:
    EnvQueryItemTypeActor() noexcept;
};

} // namespace rocks
