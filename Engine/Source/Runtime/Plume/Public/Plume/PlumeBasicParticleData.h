#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// Export 포트가 handler에 보내는 입자 하나다(UE FBasicParticleData — Docs/Design/Plume/
// 09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.3절). position은 시뮬레이션 위치(cm — World
// 위치는 handler가 받는 simulationPositionOffset을 더한 값), size는 그래프가 넘긴 크기, velocity는
// cm/s다.
//
// 사용 예(handler 안):
//   for (const PlumeBasicParticleData& particle : data) {
//       const Vec3d world = particle.position + simulationPositionOffset;
//   }
//
// Sparks에서는 칸 셋을 읽기만 한다(ScriptReadOnly).
ROCKS_STRUCT(ScriptType)
struct PlumeBasicParticleData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec3d position = Vec3d::Zero();
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float size = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec3d velocity = Vec3d::Zero();
};

} // namespace rocks
