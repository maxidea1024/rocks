#pragma once

#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>

// session 안의 값 버퍼 공용 도구다(VmSession·VmHostCalls — 정의는
// VmSessionEvents.cpp·VmSession.cpp).
namespace rocks::sparks {

// 두 Buf 값이 같은지다(SL 5.3절 Changed와 같은 비교 — 문자열 byte, 컨테이너·struct·Result는
// 원소별, Text는 execution의 host 같음 hook).
bool VmValuesSame(const VmBuffer* left, const VmBuffer* right,
                  const VmExecution& execution) noexcept;

// 표준 복제 컨테이너의 두 값이 같은지다(ScriptRuntime 56장 7b-D14). 원소를 ID(NetArray)나 key(Map·
// Set)로 짝지어 견주고, 원소의 순서와 버퍼의 배치는 보지 않는다. 짝을 찾을 메모리가 없으면 다르다고
// 본다. null은 빈 컨테이너다.
ROCKS_SPARKSVM_API bool VmNetValuesSame(const VmBuffer* left, const VmBuffer* right,
                                        const VmExecution& execution,
                                        Allocator& allocator) noexcept;

// 버퍼의 논리 크기다(원소 수 × 원소 크기 — instance 메모리 예산, SL 9.3절).
uint64 VmBufferLogicalBytes(const VmBuffer* buffer) noexcept;

} // namespace rocks::sparks
