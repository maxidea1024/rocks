#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeParameterRef.h>

namespace rocks {

// 스크립트가 값의 사본이 아니라 소스 자리를 읽고 쓰는 ref다(UE 스크립트 노드의
// FStateTreeBlueprintPropertyRef 변수 — Docs/Design/StateTree 13.11절). 노드 instance의
// references에 두고 ref 멤버를 매개변수나 다른 노드의 출력에 묶는다. 스크립트가 부르는
// ReadReference(name)와 WriteReference(name)가 그 자리와 같은 이름의 필드 사이를 옮긴다.
//
// 사용 예(노드를 만드는 코드 — 스크립트에는 var Health: float32가 있다):
//   StateTreeScriptReference health(allocator);
//   if (auto named = health.name.TryAppend("Health"); !named) { return named; }
//   health.ref = StateTreeParameterRef::To<float>();
ROCKS_STRUCT()
struct StateTreeScriptReference {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptReference(Allocator& allocator) noexcept : name(allocator) {
    }

    // 스크립트 필드의 이름이자 스크립트가 넘기는 이름이다. 한 노드 안에서 겹치지 않고 inputs와
    // outputs의 이름과도 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Reference") String name;
    // 가리킬 형식은 필드의 형식과 같아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Reference") StateTreeParameterRef ref;
};

} // namespace rocks
