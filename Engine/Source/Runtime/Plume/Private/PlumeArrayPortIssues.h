#pragma once

#include "PlumeArrayPortElement.h"
#include "PlumeGpuKernelPortUse.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumeArrayIssueKind.h>
#include <Plume/PlumePortIssueKindDesc.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectRegistry.h>
#include <Plume/PlumeArrayPortTraits.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>

#endif

namespace rocks::detail {

#if ROCKS_WITH_EDITOR_DATA

// 배열 포트 class Port의 문제 수집이다(Docs/Design/Plume/08-Simulation/
// 08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.2절). 판정: 근원이 GPU kernel 포트 칸에 쓰이고
// (PlumeGpuKernelUsesPortSource) 포트 객체 values의 (원소 수 + 1) × 성분 수가
// PlumeGpuPortDataMaxWords보다 크다. 근원이 없으면(PlumePortIssueNoSource) 판정하지 않는다. 오류:
// 근원이 있는데 compiled가 null이거나 근원 번호가 범위 밖이면 InvalidArgument, 포트 빌리기 오류,
// 문제 할당 실패는 OutOfMemory.
template <class Port>
Result<void> CollectArrayPortIssues(const PlumePortIssueContext& context,
                                    Array<PlumePortIssue>& out) noexcept {
    using Element = typename PlumeArrayPortTraits<Port>::Element;
    if (context.source == PlumePortIssueNoSource) {
        return Result<void>::Success();
    }

    if (context.compiled == nullptr || context.source >= context.compiled->portSources.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!PlumeGpuKernelUsesPortSource(*context.compiled, context.source)) {
        return Result<void>::Success();
    }

    auto borrowed = context.registry.Resolve<Port>(context.access, context.port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const uint64 words = (static_cast<uint64>(read.Value()->values.Size()) + 1) *
                         PlumeArrayElement<Element>::Components;
    if (words <= PlumeGpuPortDataMaxWords) {
        return Result<void>::Success();
    }

    auto added = out.TryEmplaceBack(out.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->kind = static_cast<uint32>(PlumeArrayIssueKind::ArrayTooLargeForGpu);
    return Result<void>::Success();
}

#endif

// 종류 테이블이다(Rocks 추가 — UE는 GPU 배열 크기를 검사하지 않는다, PUD496).
inline constexpr PlumePortIssueKindDesc ArrayIssueKinds[] = {
    {static_cast<uint32>(PlumeArrayIssueKind::ArrayTooLargeForGpu),
     PlumePortIssueSeverity::Error,
     {"Plume.ArrayPort.ArrayTooLargeForGpuSummary", "Array too large for GPU"},
     {"Plume.ArrayPort.ArrayTooLargeForGpu",
      "This array holds more than 65536 values with its default element, so GPU simulations "
      "that read it complete with an error."},
     nullptr},
};

} // namespace rocks::detail
