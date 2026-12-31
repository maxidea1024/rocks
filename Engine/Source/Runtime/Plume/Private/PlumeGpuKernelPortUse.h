#pragma once

#include <Base/Types.h>

namespace rocks {

struct PlumeCompiledSystemData;

namespace detail {

// compiled의 GPU kernel 포트 칸 가운데 포트 근원 source를 쓰는 것이 있는가(Docs/Design/Plume/
// 08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.4절). 칸 (쪽, slot)은 그 쪽 입자 스크립트
// ports[slot].source로 근원을 찾는다. slot이 스크립트 포트 수 밖이면 그 칸은 세지 않는다. 포트
// 문제(커브 LutRequiredForGpu·배열 ArrayTooLargeForGpu)가 GPU에서 쓰는 근원만 알리려고 쓴다.
bool PlumeGpuKernelUsesPortSource(const PlumeCompiledSystemData& compiled, uint32 source) noexcept;

} // namespace detail

} // namespace rocks
