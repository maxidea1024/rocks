#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeExportGpuAllocationMode.h>
#include <Plume/PlumeUserParameterBinding.h>

namespace rocks {

// 입자 값을 모아 시뮬레이션 뒤 handler에 보내는 포트다(UE UNiagaraDataInterfaceExport —
// Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md). 멤버 핀은 "Export interface"다.
// 함수:
// - ExportParticleData(Store Data bool, Position vec3, Size float, Velocity vec3 → WasExported
// bool):
//   Store Data가 참이고 handler가 있으면 값을 모으고 참이다. exec 핀이 있다.
// - StoreParticleData(같은 입력 → Success bool): 같은 동작의 옛 함수다(SoftDeprecated).
// 모은 값은 뒤 tick이 미룬 호출로 넘기고, World가 Plume 무리 tick 밖에서 handler의
// IPlumeParticleCallbackHandler::ReceiveParticleData를 부른다.
//
// 사용 예(User.Handler에 넣은 객체가 받는다):
//   port.callbackHandlerParameter.name = handlerName; // "User.Handler"의 Name
//   effect.SetObject("User.Handler", handlerObject);
//
// 칸:
// - callbackHandlerParameter: handler 객체를 담은 User 매개변수(타입 Object). 비면 모으지 않는다.
// - gpuAllocationMode·gpuAllocationFixedSize·gpuAllocationPerParticleSize: GPU readback 칸(PU9 —
//   CPU 실행은 읽지 않는다). gpuAllocationPerParticleSize가 음수이거나 유한하지 않으면
//   MakeRuntime이 InvalidArgument다(UE ClampMin 0).
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_PLUME_API ExportPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit ExportPort(Allocator& allocator) noexcept;

    // 칸 넷이 같은가(UE Equals — binding 이름은 Name 비교로 ASCII 대소문자 무시).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 칸 넷을 복사한다(참조 칸이 없어 두 Registry 사이도 같다). 실패하지 않는다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // binding 이름 사본을 가진 실행 객체다. 이름은 source.registry의 NamePool로 읽는다.
    // 오류: gpuAllocationPerParticleSize가 음수·유한하지 않음, 이름이 있는데 registry·NamePool이
    // 없음(InvalidArgument), 이름 읽기 실패, 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    ROCKS_PROPERTY() PlumeUserParameterBinding callbackHandlerParameter;
    ROCKS_PROPERTY()
    PlumeExportGpuAllocationMode gpuAllocationMode = PlumeExportGpuAllocationMode::FixedSize;
    ROCKS_PROPERTY() int32 gpuAllocationFixedSize = 64;
    ROCKS_PROPERTY() float gpuAllocationPerParticleSize = 1.0f;
};

} // namespace rocks
