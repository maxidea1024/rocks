#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuild/HlodPartialProblem.h>
#include <HlodBuild/HlodStandInScope.h>

namespace rocks {

// 대신마다 무엇을 할지다(PlanPartialHlod).
struct HlodPartialPlan {
    explicit HlodPartialPlan(Allocator& allocator) noexcept : scopes(allocator) {
    }

    // HlodStandInPlan::standIns와 같은 차례다. 비면 모두 Chosen이다.
    Array<HlodStandInScope> scopes;
    // None이 아니면 일부만 구울 수 없다. scopes는 쓰지 않는다.
    HlodPartialProblem problem = HlodPartialProblem::None;
};

} // namespace rocks
