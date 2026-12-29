#pragma once

#include <Core/Result.h>
#include <Plume/PlumePortBindInfo.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

// SkeletalMeshPort 함수 하나를 결합한다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.3절): 이름·판 11·성분 수가 맞고 specifier가 없으면 행
// 함수와 인스턴스 데이터 data를 준다. 그 밖은 NotFound다. 삼각형·정점 함수는 PU8g4c, UV 찾기는
// PU8g4d가 더한다(그 전에는 NotFound).
Result<PlumeVmBoundExternal> BindSkeletalMeshPortFunction(const PlumePortBindInfo& info,
                                                          void* data) noexcept;

} // namespace rocks
