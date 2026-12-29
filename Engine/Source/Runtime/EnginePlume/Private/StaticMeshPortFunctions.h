#pragma once

#include <Core/Result.h>
#include <Plume/PlumePortBindInfo.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

// StaticMeshPort 함수 하나를
// 결합한다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 "결합"): 이름·판
// 4·성분 수가 맞고 specifier가 없으면 행 함수와 인스턴스 데이터 data를 준다. 그 밖은 NotFound다. UV
// 찾기 함수는 PU8g3c가 더한다.
Result<PlumeVmBoundExternal> BindStaticMeshPortFunction(const PlumePortBindInfo& info,
                                                        void* data) noexcept;

} // namespace rocks
