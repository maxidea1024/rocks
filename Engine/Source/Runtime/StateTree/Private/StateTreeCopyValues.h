#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <StateTree/StateTreePropertyCopy.h>

namespace rocks {

// property binding 복사 하나의 값 쓰기다(UE FPropertyBindingBindingCollection::PerformCopy —
// Docs/Design/StateTree 7.7·7.9절). 복사 방향의 두 끝 값 주소를 받아 복사 종류대로 쓴다. 자리
// 찾기(소스 view·단계 풀기)는 실행기 몫이다(StateTreeExecutionBindings.cpp).
//
// 사용 예:
//   if (auto written = StateTreeCopyValues::Copy(copy, from, fromValue, to, toValue, allocator);
//       !written) { /* Error 뒤 requestedStop = Failed */ }
class StateTreeCopyValues {
public:
    // fromValue(복사 방향 소스 끝 값 — bit 끝 값은 bit를 담은 struct)를 toValue에 쓴다. from·to는
    // 복사 방향의 끝(출력 binding이면 copy.target·copy.source)이다. kind가 ObjectHandle이면 Fatal
    // 이다(WriteWeakHandle). 오류: 값 연산 copy·배열 길이 함수의 오류(할당 실패 — 대상 값은 copy
    // 계약대로 그대로, 배열 승격은 길이를 바꾼 뒤의 원소 실패면 앞 원소만 바뀐 채).
    static Result<void> Copy(const StateTreePropertyCopy& copy, const StateTreeCopyEnd& from,
                             void* fromValue, const StateTreeCopyEnd& to, void* toValue,
                             Allocator& allocator) noexcept;

    // 객체 handle을 WeakObjectRef<T> 값에 쓴다(ObjectHandle 종류 — 모든 T의 배치가 같다).
    static void WriteWeakHandle(void* weakValue, ObjectHandle handle) noexcept;

    // 수 하나를 from 종류에서 to 종류로 바꿔 쓴다(7.7절 승격 표 — 정수 넓히기는 그대로, 실수 →
    // 정수는 0 쪽 자르기·대상 범위 포화·NaN 0, 정수 → 실수는 가까운 값, Float64 → Float32는 IEEE
    // 변환). 표에 없는 종류는 Fatal이다.
    static void Promote(ValueKind from, const void* source, ValueKind to, void* target) noexcept;
};

} // namespace rocks
