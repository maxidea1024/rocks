#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Diagnostics/Log.h>
#include <Object/EditChange.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/WorldLog.h>

// Actor 필드 편집 가능 판정이 함께 쓰는 본체다(공개 API 아님): Actor 필드 찾기와, label을 잠근
// World Actor(WorldSettings·LevelScript — UE bActorLabelEditable = false)의 판정.
namespace rocks::detail {

// 도구 이름이 toolName인 Actor 필드의 FieldId다(부르는 쪽이 한 번만 찾아 둔다 — 생성 스키마는 정적
// 수명). toolName은 ROCKS_PROPERTY Name이라 C++ 이름(label_)이 아니라 실효 도구 이름과 비교한다.
inline Guid FindActorFieldId(StringView toolName) noexcept {
    for (const FieldSchema& schema : GeneratedType<Actor>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(schema);
        if (StringView(name.Data(), name.Size()) == toolName) {
            return schema.id;
        }
    }

    // 계약 위반이다(필드 이름이 바뀜) — 잠금이 꺼지므로 크게 알린다.
    Log::Error(LogWorld, "The Actor schema has no field named {Name}; the field is not locked",
               toolName);
    return Guid{};
}

// 사용자·도구 편집이 label을 바꾸려 하면 거짓이다(undo·복사는 UE도 CanEditChange를 거치지
// 않는다). 그 밖의 필드는 참이다.
inline bool CanEditLockedLabelActor(const EditQuery& query) noexcept {
    if (query.origin != EditOrigin::User && query.origin != EditOrigin::Tool) {
        return true;
    }

    static const Guid labelField = FindActorFieldId(Actor::LabelFieldName);
    return labelField == Guid{} || query.memberField != labelField;
}

} // namespace rocks::detail
#endif
