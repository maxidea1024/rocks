#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeChannelVariable.h>

namespace rocks {

// 효과 채널 자산이다(Docs/Design/Plume/12-GameplayIntegration.ko.md 12.4절, UE
// UNiagaraDataChannel). 처리기 종류·설정(구체 처리기 Global·Islands·GameplayBurst — MapBase는
// 추상 기반)은 PU11에서 더한다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeChannel final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    // 기본 가시성 bit다.
    static constexpr uint32 VisibleToGame = 1u << 0;
    static constexpr uint32 VisibleToCpu = 1u << 1;
    static constexpr uint32 VisibleToGpu = 1u << 2;
    static constexpr uint32 VisibleToAll = VisibleToGame | VisibleToCpu | VisibleToGpu;

    explicit PlumeChannel(Allocator& allocator) noexcept : variables(allocator) {
    }

    ROCKS_PROPERTY() Array<PlumeChannelVariable> variables;
    ROCKS_PROPERTY() uint32 visibility = VisibleToAll;
    // 프레임당 원소 수 상한이다(0 = 제한 없음). 넘으면 버리고 센다.
    ROCKS_PROPERTY() int32 maxElementsPerFrame = 0;
    // 이전 프레임 데이터를 남긴다(12.4절 이전 프레임 읽기 — UE bKeepPreviousFrameData 기본 참).
    ROCKS_PROPERTY() bool keepPreviousFrameData = true;
    // 쓰기는 마지막 쓰기 tick 단계까지, 읽기는 그 뒤로 강제한다(UE
    // bEnforceTickGroupReadWriteOrder 기본 거짓). 단계 값(finalWriteTickGroup)은 PU11에서 더한다.
    ROCKS_PROPERTY() bool enforceTickGroupReadWriteOrder = false;
};

} // namespace rocks
