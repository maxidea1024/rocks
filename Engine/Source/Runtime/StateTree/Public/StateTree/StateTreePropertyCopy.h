#pragma once

#include <Meta/TypeSchema.h>
#include <PropertyBinding/PropertyCopy.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// property binding 복사 하나다(UE FPropertyBindingCopyInfo — Docs/Design/StateTree 7.7절). 컴파일이
// 만들고 template이 가진다(Copies). 두 끝과 복사 종류는 PropertyCopy에 있고, 여기에는 실행 중
// 소스를 찾는 칸이 있다.
//
// 사용 예(실행 — SR2b3):
//   const StateTreePropertyCopy& copy = templ.Copies()[index];
//   const PropertyCopyEnd& from = copy.output ? copy.target : copy.source;
struct StateTreePropertyCopy : PropertyCopy {
    // 소스 자리다: 문맥 data는 ContextData 번호, 노드는 그 노드 instance handle.
    StateTreeDataHandle sourceHandle;
    // 소스 root 형식이다(실행 중 view 검사 — 7.9절).
    TypeId sourceType{};
    // 참이면 복사 방향이 대상 → 소스다(출력 binding).
    bool output = false;
    // 소스가 객체의 멤버면 거치는 객체 단계다(StateTreeTemplate::ObjectHops의 구간 — 12.10절).
    // 그때 source는 마지막 단계가 연 필드의 값에서 시작한다.
    uint8 objectHopsCount = 0;
    uint16 objectHopsBegin = 0;
};

} // namespace rocks
