#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// VM 정수 연산 뜻이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.12절 — UE VectorVM 정수 연산).
// 번역기가 상수를 접을 때 실행 결과와 같은 bit를 내도록 그래프 연산(PlumeScriptTranslatorOps.cpp)과
// 코드 노드(PlumeScriptTranslatorCodeTypes.cpp)가 함께 쓴다.
//
// 사용 예:
//   const int32 quotient = VmIntDivide(left, right);   // 0으로 나누면 0
namespace rocks::plume_compiler_detail {

// 자리 옮김 수의 mask다(VM shift는 아래 5 bit만 본다).
constexpr int32 VmIntShiftMask = 31;

// 2의 보수 감김 덧셈·뺄셈·곱셈이다(addi·subi·muli).
inline int32 VmIntAdd(int32 a, int32 b) noexcept {
    return static_cast<int32>(static_cast<uint32>(a) + static_cast<uint32>(b));
}

inline int32 VmIntSub(int32 a, int32 b) noexcept {
    return static_cast<int32>(static_cast<uint32>(a) - static_cast<uint32>(b));
}

inline int32 VmIntMul(int32 a, int32 b) noexcept {
    return static_cast<int32>(static_cast<uint32>(a) * static_cast<uint32>(b));
}

// divi 규칙이다(UE VVM_SafeIntDivide — 0으로 나누면 0, INT32_MIN / −1은 INT32_MAX).
inline int32 VmIntDivide(int32 a, int32 b) noexcept {
    if (b == 0) {
        return 0;
    }

    if (a == NumericLimits<int32>::Min() && b == -1) {
        return NumericLimits<int32>::Max();
    }

    return a / b;
}

// 코드 노드 정수 나머지다(subi(a, muli(b, divi(a, b))) — INT32_MIN % −1은 −1).
inline int32 VmIntRemainder(int32 a, int32 b) noexcept {
    return VmIntSub(a, VmIntMul(b, VmIntDivide(a, b)));
}

// bit_lshift·bit_rshift다(옮김 수는 & 31, 오른쪽은 산술 옮김).
inline int32 VmIntShiftLeft(int32 a, int32 b) noexcept {
    return static_cast<int32>(static_cast<uint32>(a) << (b & VmIntShiftMask));
}

inline int32 VmIntShiftRight(int32 a, int32 b) noexcept {
    return a >> (b & VmIntShiftMask);
}

} // namespace rocks::plume_compiler_detail
