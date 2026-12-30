#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEmitterBinding.h>

namespace rocks {

// 이미터의 시뮬레이션 밖 속성(공간·경계)을 읽고 쓰는 포트다(Docs/Design/Plume/09-DataPorts/
// 09.12-Pu8fDataPorts.ko.md 9.12.3절, UE UNiagaraDataInterfaceEmitterProperties). 멤버 핀은
// "Emitter"다. 함수:
// - GetLocalSpace(→ IsLocalSpace bool): 그 이미터가 로컬 공간인가.
// - GetBounds(→ Valid bool, Local Min vec3, Local Max vec3): 지난 계산의 이미터 경계(소유자 로컬).
// - GetFixedBounds(→ 같은 셋): 실행 중 고정 경계(9.12.4절 실행 칸 — 무효면 정한 적 없음).
// - SetFixedBounds(Execute bool, Valid bool, Local Min, Local Max): 실행 중 고정 경계를 정하거나
//   지운다. exec 핀이 있고 이미터·시스템 단계에서만 부른다. 잘못된 상자는 무시하고 경고한다.
// 결합을 못 풀면 함수는 기본값(거짓·0)이고 인스턴스 초기화 때 Warning이 남는다.
//
// 사용 예(Programmable 경계 이미터의 경계를 시스템 갱신에서 정함):
//   port.emitterBinding.mode = PlumeEmitterBindingMode::Self;
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_PLUME_API EmitterPropertiesPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit EmitterPropertiesPort(Allocator& allocator) noexcept;

    // 결합이 같은가(UE Equals — 이름은 ASCII 대소문자 무시).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 결합 두 칸을 복사한다. 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 결합 사본을 가진 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    ROCKS_PROPERTY() PlumeEmitterBinding emitterBinding;
};

} // namespace rocks
