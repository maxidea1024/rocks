#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeGpuSyncMode.h>

namespace rocks {

// 배열 포트 열둘의 공통 칸이다(UE UNiagaraDataInterfaceArray — Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.1절). 하위 class는 값 배열 칸 values를 더한다.
// - maxElements: 0보다 크면 스크립트 Add가 넘지 않는 원소 수다(Resize는 보지 않는다 — UE 그대로).
//   음수는 실행 객체 만들기(MakeRuntime)가 InvalidArgument로 거절한다.
// - gpuSyncMode: GPU 배열 동기화 방식(GPU 읽기가 CPU 수정을 보는가 — 08.30.2절, 쓰기·readback은
//   PU9g3b).
//
// 사용 예(효과 컴포넌트 override 객체):
//   port.maxElements = 64;   // 스크립트 Add는 64개까지
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(Abstract)
class ROCKS_PLUME_API ArrayPortBase : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit ArrayPortBase(Allocator& allocator) noexcept;

    ROCKS_PROPERTY() int32 maxElements = 0;
    ROCKS_PROPERTY() PlumeGpuSyncMode gpuSyncMode = PlumeGpuSyncMode::SyncCpuToGpu;
};

} // namespace rocks
