#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 문맥·외부 data가 꼭 있어야 하는지다(UE EStateTreeExternalDataRequirement — 값 순서 그대로).
enum class StateTreeExternalDataRequirement : uint8 {
    // 실행 때 호환 view가 있어야 한다(없으면 Start·Stop·Tick이 Failed —
    // Docs/Design/StateTree 6.6절).
    Required,
    // 없어도 되지만 있으면 호환 형식이어야 한다.
    Optional
};

// 스키마가 정하는 문맥 data 하나다(UE FStateTreeExternalDataDesc의 스키마 몫 — 6.3절). C++ 값이고
// 저장하지 않는다. 컴파일이 template 서술(StateTreeDataDesc)로 옮긴다.
//
// 사용 예(스키마의 ContextDataDescs):
//   static const StateTreeExternalDataDesc Descs[] = {
//       {TypeIdOf<Actor>(), "Actor", ActorContextId, StateTreeExternalDataRequirement::Required}};
//   return Span<const StateTreeExternalDataDesc>(Descs);
struct StateTreeExternalDataDesc {
    // 클래스(Object 파생·interface) 또는 리플렉션 struct다. 등록된 형식이어야 한다.
    TypeId type;
    // 문맥 data 이름이다(실행 문맥 SetContextDataByName의 키 — 비지 않고 겹치지 않는다).
    StringView name;
    // binding 소스 id다(에셋 안 다른 id와 겹치지 않는다 — 3.7절 8).
    Guid id;
    StateTreeExternalDataRequirement requirement = StateTreeExternalDataRequirement::Required;
};

} // namespace rocks
