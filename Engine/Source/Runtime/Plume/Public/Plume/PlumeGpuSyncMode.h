#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 배열 포트의 CPU·GPU 배열 동기화 방식이다(UE ENiagaraGpuSyncMode — Docs/Design/Plume/
// 09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.1절). CPU 단계(PU8f2)에서는 값만 저장한다. GPU 배열
// 동기화는 PU9다.
ROCKS_ENUM()
enum class PlumeGpuSyncMode : uint8 {
    // 동기화하지 않는다.
    None = 0,
    // CPU 배열을 GPU로 올린다(UE 기본).
    SyncCpuToGpu = 1,
    // GPU 배열을 CPU로 읽어 온다.
    SyncGpuToCpu = 2,
    // 두 쪽 모두다.
    SyncBoth = 3,
};

} // namespace rocks
