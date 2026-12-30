#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Export 포트의 GPU readback 칸 수를 정하는 방식이다(UE ENDIExport_GPUAllocationMode —
// Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.1절). 값만 저장하고 CPU 실행은
// 읽지 않는다(GPU 경로는 PU9).
// - FixedSize: 인스턴스마다 gpuAllocationFixedSize개.
// - PerParticle: 입자 수 × gpuAllocationPerParticleSize개.
ROCKS_ENUM()
enum class PlumeExportGpuAllocationMode : uint8 {
    FixedSize,
    PerParticle
};

} // namespace rocks
