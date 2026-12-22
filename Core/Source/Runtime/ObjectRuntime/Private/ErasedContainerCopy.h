#pragma once

#include <Object/RuntimeTypeOps.h>

// 형식 지움 컨테이너 상자의 배치 사이 복사다(Docs/Design/StateTree 2.13·8.2절). 상자 값 연산 copy는
// 원천 상자의 형식(원천 배치가 소유한 struct 값 연산)을 옮기므로 배치 사이에는 쓰지 않는다 — 원천
// 배치가 거둬지면 매달린다. 묶음 옮기기(PropertyBag)와 값 자리 복사(ValueLocation)가 같이 쓴다.
//
// 사용 예:
//   // 대상 상자가 이미 가진 형식으로 복사한다.
//   auto copied = detail::CopyErasedArrayValue(from, to, to.Inner());
namespace rocks::detail {

class ErasedArray;
class ErasedMap;

// Array 상자를 대상 상자의 원소 형식 그대로 깊은 복사한다. inner는 대상 배치의 struct 값
// 연산이다(enum 원소면 nullptr). 새 배열에 만든 뒤 교환한다. 원소 형식이 맞지 않으면
// InvalidArgument, 할당 실패는 OutOfMemory이고 실패하면 대상은 그대로다.
Result<void> CopyErasedArrayValue(const ErasedArray& from, ErasedArray& to,
                                  const RuntimeValueOps* inner) noexcept;

// Set·Map 상자를 대상 상자의 형식(대상 배치의 필드 스키마 — 파생 대상으로 옮겨도 대상 type) 그대로
// 깊은 복사한다. inner는 대상 배치의 struct 값 연산이다(struct 값 Map만). 칸 표현은 종류만으로
// 정해지므로 종류가 같으면 칸을 그대로 옮긴다. 새 상자에 만든 뒤 교환한다. 오류는
// CopyErasedArrayValue와 같다.
Result<void> CopyErasedMapValue(const ErasedMap& from, ErasedMap& to,
                                const RuntimeValueOps* inner) noexcept;

} // namespace rocks::detail
