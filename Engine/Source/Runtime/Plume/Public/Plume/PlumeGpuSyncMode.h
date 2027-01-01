#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 배열 포트의 CPU·GPU 배열 동기화 방식이다(UE ENiagaraGpuSyncMode — Docs/Design/Plume/
// 09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.1절). GPU 읽기(PU9g3a)는 SyncCpuToGpu·SyncBoth면
// CPU 스크립트가 바꾼 배열을, 아니면 실행 객체 배열을 읽는다(08.30.2절). GPU 쓰기와 readback은
// PU9g3b다.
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
