#include "PlumeCurvePortIssues.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectRegistry.h>
#include <Plume/CurvePortBase.generated.h>
#include <Plume/CurvePortBase.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledGpuKernelData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeGpuKernelPort.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>

// 커브 포트 문제다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.4절).
namespace rocks::detail {

namespace {

// compiled의 GPU kernel 포트 칸 가운데 근원 source를 쓰는 것이 있는가.
bool CurveIssueUsedOnGpu(const PlumeCompiledSystemData& compiled, uint32 source) noexcept {
    for (const PlumeCompiledEmitterData& emitter : compiled.emitters) {
        if (!emitter.hasGpuKernel) {
            continue;
        }

        for (const PlumeGpuKernelPort& port : emitter.gpuKernel.ports) {
            const PlumeCompiledScriptData& script =
                port.side == 0 ? emitter.particleSpawn : emitter.particleUpdate;
            if (port.slot < script.ports.Size() && script.ports[port.slot].source == source) {
                return true;
            }
        }
    }

    return false;
}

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
        !CurveIssueUsedOnGpu(*context.compiled, context.source)) {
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
