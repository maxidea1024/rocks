#pragma once

#include <Object/DetachedPath.h>
#include <ObjectSerialization/ClassDefaults.h>

// 컨테이너 값 하나를 저장 payload로 통째로 되돌린다(Docs/Design/WholeValueRevert.ko.md 3.3·3.4절,
// 연산 RevertOperation::Kind::DecodeValue). 계획은 값 없이 payload 전체를 검증하고 참조를 풀어
// 연산에 적는다. 적용은 분리된 값(DetachedValue)에 읽는다. 게시는 부르는 쪽(ApplyRevert)이 한다.
namespace rocks::graph_detail {

// 계획이 형식·이름·참조 대상을 찾는 곳이다. registry·access가 null이면 참조를 풀지 않는다(클래스
// 기본값 — 참조가 늘 null이다).
struct RevertValueSource {
    TypeRegistry& types;
    NamePool* names = nullptr;
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    RevertReferenceResolver resolve = nullptr;
    void* user = nullptr;
};

// operation(steps·wire·payload를 채운 DecodeValue)을 검증하고 푼 참조를 operation.references에
// 적는다. type은 대상 객체의 타입이다. 값은 바꾸지 않는다.
//
// 오류: 상자에 담을 수 없는 값(강한 참조·Registry 컨테이너·복사할 수 없는 NATIVE를 담음)과 형식을
// 얻을 수 없는 InstancedStruct·PropertyBag 내용 Unsupported, 어느 컨테이너든 MaxElements 초과
// CapacityExceeded, resolver 없는 0 아닌 참조 번호 InvalidArgument, wire 불일치 TypeMismatch,
// payload 손상 CorruptData, resolver·Name intern·ClassRef 판정의 오류, 할당 실패.
Result<void> PlanRevertValue(Allocator& scratch, const RevertValueSource& source,
                             const TypeLease& type, RevertOperation& operation) noexcept;

// operation의 값을 box(그 자리에서 분리한 값)에 읽는다. 정적 배열·InstancedStruct·PropertyBag은
// 기본값에서 시작한다(payload에 없는 멤버에 옛 값이 남지 않게). struct 검증 hook은 부르지 않는다
// (붙일 때 부르는 쪽이 한 번 부른다). 계획 뒤 죽었거나 파괴가 요청된 weak 대상은 null이다. 실패하면
// box의 값은 정해지지 않는다. operation은 바꾸지 않는다(계획 하나를 여러 객체에 쓴다).
Result<void> ApplyRevertValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const TypeLease& type, const RevertOperation& operation,
                              DetachedValue& box) noexcept;

} // namespace rocks::graph_detail
