#pragma once

#include <Base/Types.h>

namespace rocks {

// 이미터 하나의 CPU 입자 상한이다(UE fx.MaxNiagaraCPUParticlesPerEmitter 기본값). PU12에서 CVar로
// 옮긴다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.6절).
inline constexpr int32 PlumeMaxCpuParticlesPerEmitter = 1000000;

} // namespace rocks
