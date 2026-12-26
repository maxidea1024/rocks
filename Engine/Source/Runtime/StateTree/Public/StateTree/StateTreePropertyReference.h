#pragma once

#include <PropertyBinding/PropertyCopyEnd.h>
#include <StateTree/StateTreePropertyCopy.h>
#include <StateTree/StateTreePropertyRefType.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// property ref가 가리키는 소스 자리 하나다(UE FPropertyBindingBindingCollection의 PropertyAccess —
// Docs/Design/StateTree 8.7절). 컴파일이 만들고 template이 가진다(PropertyReferences). 같은 자리를
// 가리키는 ref들은 번호 하나를 나눈다.
//
// 사용 예:
//   const StateTreePropertyReference& reference = templ.PropertyReferences()[ref.index.value];
struct StateTreePropertyReference {
    // 소스 자리와 그 root 형식이다(StateTreePropertyCopy와 같다).
    StateTreeDataHandle sourceHandle;
    TypeId sourceType{};
    // 소스 값 자리다(단계는 CopySteps의 구간).
    PropertyCopyEnd source;
    // 소스 값의 형식이다(읽고 쓰는 C++ 형식과 정확히 같아야 한다).
    StateTreePropertyRefType type;
    // C++ 값과 주고받는 복사 종류다. PromoteArray면 묶음의 형식 지움 배열이라 C++ 배열의 주소가
    // 없다.
    PropertyCopyKind kind = PropertyCopyKind::Plain;
    // 소스 자리에 든 것이 매개변수 ref(StateTreeParameterRef)다. 실행이 그 번호의 참조로 이어 간다.
    bool indirect = false;
};

} // namespace rocks
