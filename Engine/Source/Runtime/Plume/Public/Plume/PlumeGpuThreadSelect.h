#pragma once

#include <Base/Types.h>
#include <Plume/PlumeGpuThreadValue.h>
#include <Plume/PlumeUniformSource.h>

// uniform 하나가 GPU thread가 고르는 값인지 정하는 규칙이다(Docs/Design/Plume/08-Simulation/
// 08.27-Pu9b1GpuCompileFormat.ko.md 8.27.1절 5항). 시스템 컴파일러가 thread uniform 표를 만들 때와
// 컴파일 형식 읽기가 표를 대조할 때 같은 규칙을 쓴다.
// 고르는 uniform: 근원 kind Engine, previous 아님, emitter == 그 이미터 번호, slotCount == 1,
// 엔진 상수(PlumeEngineConstants()[source.index])가 ExecutionCount·EmitterSpawnInterval·
// EmitterInterpSpawnStartDt·EmitterSpawnGroup·EmitterTotalSpawnedParticles 가운데 하나. 갱신
// 스크립트(spawn 거짓)는 ExecutionCount만 고른다.
//
// 사용 예:
//   PlumeGpuThreadValue value;
//   if (PlumeSelectGpuThreadValue(uniform.source, uniform.slotCount, emitter, true, value)) {
//       table.TryPushBack({static_cast<uint16>(uniform.firstSlot), value});
//   }
//
// 스레드: 상태가 없어 어느 스레드에서든 부를 수 있다.
namespace rocks {

// 고르는 uniform이면 참이고 out에 값을 둔다. 엔진 상수 번호가 범위 밖이면 거짓이다.
ROCKS_PLUME_API bool PlumeSelectGpuThreadValue(const PlumeUniformSource& source, uint32 slotCount,
                                               int32 emitter, bool spawn,
                                               PlumeGpuThreadValue& out) noexcept;

} // namespace rocks
