#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodPlannedStandIn.h>
#include <Object/AssetId.h>
#include <WorldStreamingEditor/HlodGridPlanner.h>

namespace rocks {

// 레벨 하나에서 구울 대신의 목록이다(PlanHlodStandIns).
struct HlodStandInPlan {
    explicit HlodStandInPlan(Allocator& allocator) noexcept
        : data(allocator), standIns(allocator), unusedParents(allocator) {
    }

    // 확정할 표다. publishId, hlodLevel과 actors의 key, content, assets는 비어 있다. 굽기가 채운다.
    HlodDataValues data;
    // data.actors와 같은 차례다.
    Array<HlodPlannedStandIn> standIns;
    // 결과가 늘 올라와 있어 부모가 쓰이지 않는 층이다(겹치지 않음). 굽기가 Warning으로 알린다.
    Array<AssetId> unusedParents;
    // None이 아니면 격자 설정이 어긋나 굽지 못한다. problemLayer의 결과를 담을 격자다.
    HlodGridProblem problem = HlodGridProblem::None;
    AssetId problemLayer;
};

} // namespace rocks
