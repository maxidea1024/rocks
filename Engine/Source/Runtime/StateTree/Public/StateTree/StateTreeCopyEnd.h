#pragma once

#include <Base/Types.h>
#include <Object/ValueLocation.h>

namespace rocks {

struct RuntimeValueOps;

// property binding 복사 한쪽 끝 값이다(binding의 소스 또는 대상 — Docs/Design/StateTree 7.7절).
// 값 자리는 template 공용 단계 pool(StateTreeTemplate::CopySteps)의 {stepsBegin, stepsCount}이고
// 끝 값의 연산은 생성 thunk·값 연산 표(정적 수명)다. 매개변수 묶음 struct 멤버의 연산만 묶음 배치가
// 소유하며, template이 쥔 root lease(BindingTypes)가 배치를 붙잡는다(8.2절).
//
// 사용 예(실행 — SR2b3):
//   Span<const ValueLocationStep> steps = templ.CopySteps().Slice(end.stepsBegin, end.stepsCount);
//   void* value = ResolveValueSteps(steps, instanceMemory, &miss);
struct StateTreeCopyEnd {
    uint16 stepsBegin = 0;
    uint8 stepsCount = 0;
    // 빈 경로(struct 통째)다 — ops는 null이고 복사는 다른 끝의 ops로 한다.
    bool whole = false;
    // 끝 값의 값 연산 표다(통째 값·bit는 null). slotAccess가 있으면 그 native 형식의 것이다.
    const RuntimeValueOps* ops = nullptr;
    // 끝 값이 C++ 형식 값의 주소가 없는 묶음 멤버·원소일 때 접근 표다(그 밖은 null — 8.2절).
    const ValueSlotAccess* slotAccess = nullptr;
    // BagContainer 복사 방향 대상 상자의 복사 함수다(그 밖은 null).
    ValueContainerCopy erasedCopy = nullptr;
    // PromoteArray 배열의 원소 주소 함수와 원소 값 연산 표다(그 밖은 null).
    ValueElementAddress elementAddress = nullptr;
    const RuntimeValueOps* elementOps = nullptr;
    // PromoteArray 배열이 묶음의 enum 원소 Array일 때 원소 접근 표다(그때 elementOps는 null).
    const ValueSlotAccess* elementSlotAccess = nullptr;
    // bit 끝 값의 읽기·쓰기다(steps는 bit를 담은 struct까지).
    ValueBitRead readBit = nullptr;
    ValueBitWrite writeBit = nullptr;
    // PromoteArray 복사 방향 대상 배열의 길이 함수다(그 밖은 null).
    ValueArrayResize arrayResize = nullptr;
};

} // namespace rocks
