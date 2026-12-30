#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEmitterBinding.h>
#include <Plume/PlumePortAttributeReads.h>

namespace rocks {

// 같은 시스템 인스턴스 안의 한 이미터 입자 속성을 읽는 포트다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md, UE UNiagaraDataInterfaceParticleRead "Particle Attribute
// Reader"). 멤버 핀은 "Particle Reader"다. 읽는 길은 둘이다.
// - 영속 ID로 읽기(Get {T} By ID — 원천 이미터에 영속 ID가 켜져 있어야 한다).
// - 행 색인으로 읽기(Get {T} By Index — 0 ≤ 색인 < 입자 수).
// 속성 함수 20개는 specifier "Attribute"에 `Particles.` 없는 속성 이름을 받는다(예: "Color").
// 그 밖에 GetLocalSpace·Get Num Spawned Particles·Get ID At Spawn Index·Get Num Particles·Get
// Particle Index·Get Particle Index From ID Table이 있다. 모두 지난 Tick 결과(자기 이미터면 지난
// 프레임)를 읽는다. 읽지 못한 행은 (거짓, 기본값)이고, 결합·속성 문제는 인스턴스 초기화 때
// Warning으로 알린다.
//
// 읽는 이미터는 실행 차례 의존이 되고(Other — EmitterDependencies), 그 이미터는 속성 다듬기에서
// 빠진다(ReadsEmitterAttributes). User 변수로 만들 수 없다(class flag NoUserParameter).
//
// 사용 예(이미터 B의 입자 갱신에서 이미터 A의 색을 ID로 읽음):
//   port.emitterBinding.mode = PlumeEmitterBindingMode::Other;
//   port.emitterBinding.emitterName.TryAssign("A");
//   // 그래프: Get Color By ID(Particle Reader = port, Particle ID = ...), specifier Attribute =
//   Color
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_PLUME_API ParticleReadPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit ParticleReadPort(Allocator& allocator) noexcept;

    // 결합이 같은가(UE Equals — 이름은 ASCII 대소문자 무시).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 결합 두 칸을 복사한다. 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 결합 사본을 가진 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
    // Other이고 이름이 비지 않으면 그 이름 하나를 더한다(Self는 더하지 않는다 — UE도 자기 의존은
    // 실행 차례에서 건너뛴다). 오류: 할당 실패.
    Result<void> EmitterDependencies(Array<String>& out) const noexcept override;
    // Other면 이름(비지 않으면)을, Self면 owner를 알린다(UE HasInternalAttributeReads).
    // 오류: 할당 실패.
    Result<void> ReadsEmitterAttributes(PlumePortAttributeReads& out) const noexcept override;

    // 읽는 이미터다. 기본 mode는 Other다(UE 기본값).
    ROCKS_PROPERTY() PlumeEmitterBinding emitterBinding;
};

} // namespace rocks
