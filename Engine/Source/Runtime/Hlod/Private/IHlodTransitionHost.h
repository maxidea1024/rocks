#pragma once

#include "HlodStandInState.h"

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// 전환 판정(HlodTransition)이 월드 스트리밍과 렌더 장면을 보는 창이다. 판정을 그 둘 없이 시험할 수
// 있게 나눴다. 이 안에서 HlodTransition을 부르지 않는다.
class IHlodTransitionHost {
public:
    virtual ~IHlodTransitionHost() = default;

    // 층 상태와 hlod.enabled가 cell의 편입을 허락하는지다.
    virtual bool IsCellAllowed(uint32 cell) const noexcept = 0;
    // 마지막 판정이 cell의 편입을 바라는지다.
    virtual bool IsCellWanted(uint32 cell) const noexcept = 0;
    // cell의 준비나 편입이 실패했는지다.
    virtual bool HasCellFailed(uint32 cell) const noexcept = 0;

    // 편입된 대신이 바로 그릴 수 있는지다(바라는 텍스처까지). 더 올 것이 없으면 참이다.
    virtual bool IsStandInReady(uint32 standIn) const noexcept = 0;
    // 올라온 셀의 렌더 Component 하나가 바로 그릴 수 있는지다. 사라졌거나 더 올 것이 없으면 참이다.
    virtual bool IsComponentReady(ObjectHandle component) const noexcept = 0;

    // 편입된 대신의 상태가 바뀌었다.
    virtual void ApplyStandIn(uint32 standIn, HlodStandInState state) noexcept = 0;
};

} // namespace rocks::detail
