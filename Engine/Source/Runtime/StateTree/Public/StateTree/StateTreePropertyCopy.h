#pragma once

#include <Meta/TypeSchema.h>
#include <StateTree/StateTreeCopyEnd.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// property binding 복사 종류다(UE EPropertyCopyType — Docs/Design/StateTree 7.7절 표).
enum class StateTreeCopyKind : uint8 {
    // struct 통째 → 같은 struct 형식 멤버(값 연산 copy).
    Struct,
    // 객체 소스 통째나 객체의 ObjectRef 멤버 → WeakObjectRef 멤버(handle을 weak로).
    ObjectHandle,
    // 객체 소스 통째나 객체의 ObjectRef 멤버 → SoftObjectRef 멤버(객체의 에셋 id와 경로를 쓴다 —
    // 12.10절).
    ObjectSoft,
    // 같은 형식의 평범한 값(크기만큼 byte 복사).
    Plain,
    // 같은 형식이고 할당이 있을 수 있는 값·참조 파생(값 연산 copy — 실패할 수 있다).
    Complex,
    // bit 끝 값이 있는 Bool ↔ Bool.
    Bit,
    // 수 승격·강등(promoteFrom → promoteTo).
    Promote,
    // Array<A> → Array<B>(길이를 맞추고 원소마다 승격 또는 대상 원소 copy). 같은 형식이라도 한쪽이
    // 묶음의 형식 지움 Array면 이 종류다(8.2절).
    PromoteArray,
    // 묶음의 형식 지움 컨테이너 → 묶음의 같은 형식 컨테이너(대상 상자의 형식으로 깊은 복사
    // — 8.2절).
    BagContainer
};

// property binding 복사 하나다(UE FPropertyBindingCopyInfo — Docs/Design/StateTree 7.7절). 컴파일이
// 만들고 template이 가진다(Copies).
//
// 사용 예(실행 — SR2b3):
//   const StateTreePropertyCopy& copy = templ.Copies()[index];
//   const StateTreeCopyEnd& from = copy.output ? copy.target : copy.source;
struct StateTreePropertyCopy {
    // 소스 자리다: 문맥 data는 ContextData 번호, 노드는 그 노드 instance handle.
    StateTreeDataHandle sourceHandle;
    // 소스 root 형식이다(실행 중 view 검사 — 7.9절).
    TypeId sourceType{};
    StateTreeCopyEnd source;
    StateTreeCopyEnd target;
    StateTreeCopyKind kind = StateTreeCopyKind::Plain;
    // Promote·PromoteArray의 복사 방향 수 종류다(enum은 underlying 종류, 그 밖은 Opaque).
    ValueKind promoteFrom = ValueKind::Opaque;
    ValueKind promoteTo = ValueKind::Opaque;
    // 참이면 복사 방향이 대상 → 소스다(출력 binding).
    bool output = false;
    // 소스가 객체의 멤버면 거치는 객체 단계다(StateTreeTemplate::ObjectHops의 구간 — 12.10절).
    // 그때 source는 마지막 단계가 연 필드의 값에서 시작한다.
    uint8 objectHopsCount = 0;
    uint16 objectHopsBegin = 0;
};

} // namespace rocks
