#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// curl noise 장을 표본하는
// 포트다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2절, UE
// UNiagaraDataInterfaceCurlNoise). seed가 3D simplex noise 세 장의 offset을 정하고, 함수
// SampleNoiseField(XYZ vec3 → Value vec3)가 그 장의 curl(발산 없는 흐름)을 돌려준다. 멤버 핀은
// "NoiseField"다. offset은 칸이 아니라 실행 객체가 seed에서 만든다(seed와 어긋날 길이 없다).
//
// 사용 예(입자 속도에 흐름을 더하는 스크립트의 포트 기본값):
//   port.seed = 7;   // 다른 이미터와 다른 흐름
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다. 실행 객체의 VM 함수는 worker가 동시에
// 부른다(읽기만).
ROCKS_CLASS()
class ROCKS_PLUME_API CurlNoisePort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit CurlNoisePort(Allocator& allocator) noexcept;

    // seed가 같은가(UE Equals — Seed만).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // seed를 복사한다(UE CopyToInternal). 오류: 없음(늘 성공).
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // seed에서 offset을 만든 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    // noise 장을 정하는 값이다(UE Seed, 기본 0).
    ROCKS_PROPERTY() uint32 seed = 0;
};

} // namespace rocks
