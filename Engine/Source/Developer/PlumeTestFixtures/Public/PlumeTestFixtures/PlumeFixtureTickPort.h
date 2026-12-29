#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 인스턴스 데이터가 있는 시험 포트다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.9절). 서술은 PlumeFixtureTickPortDesc(멤버 핀 "Tick", 데이터 PlumeFixtureTickDataSize byte,
// 실행 bit PreTick·PostTick·TickGroups·FrameEnd, 함수 Scale·InitCount·PreTicks). 실행
// 객체(MakeRuntime)의 동작은 속성이 정한다:
// - scale: Scale 함수 배율(초기화 때 인스턴스 데이터에 복사한다).
// - failInit: 참이면 InitInstance가 InvalidArgument다.
// - reinitEvery: 0보다 크면 앞 tick이 그 수마다(데이터의 앞 tick 수가 배수일 때) 재초기화를
//   요청한다.
// - tickFirst·tickLast: TickGroups 값(tickLast가 음수면 제한 없음).
// 파생 PlumeFixtureRefreshPort가 같은 칸·실행 객체를 쓴다(서술 flag만 다르다).
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureTickPort : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixtureTickPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
    }

    // 다섯 속성이 모두 같으면 참이다(other는 같은 class — 부르는 쪽이 class를 본다).
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // 다섯 속성을 복사한다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    // 속성 사본으로 시험 실행 객체를 만든다(위 동작).
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    ROCKS_PROPERTY() float scale = 1.0f;
    ROCKS_PROPERTY() bool failInit = false;
    ROCKS_PROPERTY() int32 reinitEvery = 0;
    ROCKS_PROPERTY() int32 tickFirst = 0;
    ROCKS_PROPERTY() int32 tickLast = -1;
};

} // namespace rocks
