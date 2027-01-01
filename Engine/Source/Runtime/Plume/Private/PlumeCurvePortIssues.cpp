#include "PlumeCurvePortIssues.h"

#include "PlumeGpuKernelPortUse.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectRegistry.h>
#include <Plume/CurvePortBase.generated.h>
#include <Plume/CurvePortBase.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>

// 커브 포트 문제다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.4절).
namespace rocks::detail {

namespace {

// 포트 객체의 useLut이다.
Result<bool> CurveIssueUseLut(const PlumePortIssueContext& context) noexcept {
    auto borrowed = context.registry.Resolve<CurvePortBase>(context.access, context.port);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(read.Value()->useLut);
}

} // namespace

Result<void> CollectCurvePortIssues(const PlumePortIssueContext& context,
                                    Array<PlumePortIssue>& out) noexcept {
    if (context.source != PlumePortIssueNoSource &&
        (context.compiled == nullptr || context.source >= context.compiled->portSources.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto useLut = CurveIssueUseLut(context);
    if (!useLut) {
        return Result<void>::Failure(useLut.Error());
    }

    if (useLut.Value() || context.source == PlumePortIssueNoSource ||
        !PlumeGpuKernelUsesPortSource(*context.compiled, context.source)) {
        return Result<void>::Success();
    }

    auto added = out.TryEmplaceBack(out.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->kind = static_cast<uint32>(PlumeCurveIssueKind::LutRequiredForGpu);
    return Result<void>::Success();
}

Result<void> FixCurveUseLut(const PlumePortIssueContext& context, const PlumePortIssue&) noexcept {
    auto borrowed = context.registry.ResolveForWrite<CurvePortBase>(context.access, context.port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto write = borrowed.Value().Get();
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    write.Value()->useLut = true;
    return Result<void>::Success();
}

} // namespace rocks::detail

#endif
