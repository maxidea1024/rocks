#include <PoseRetargetTools/ClipRetargetBatch.h>

#include "ClipRetargetPlanner.h"
#include "ClipRetargetRunner.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks {

Result<void> PlanClipRetarget(AssetService& service, const ClipRetargetRequest& request,
                              Allocator& allocator, ClipRetargetPlan& out,
                              AssetDiagnostic* failure) noexcept {
    clip_retarget::ClipRetargetPlanner planner(service, request, allocator);
    return planner.Run(out, failure);
}

Result<void> RunClipRetarget(const ClipRetargetContext& context, ClipRetargetPlan& plan,
                             Allocator& allocator, AssetDiagnostic* failure) noexcept {
    if (context.service == nullptr || context.lock == nullptr || context.scheduler == nullptr) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    clip_retarget::ClipRetargetRunner runner(context, plan, allocator);
    return runner.Run(failure);
}

} // namespace rocks
