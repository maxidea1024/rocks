#include "ClipRetargetRun.h"

#include "ClipRetargetExitCode.h"
#include "ClipRetargetReport.h"

#include <AssetCommandlets/ContinueCommand.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Move.h>
#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <Task/WorkerScheduler.h>

namespace rocks::commandlet_host {

ClipRetargetRun::ClipRetargetRun(EditSession& session, const ClipRetargetArguments& arguments,
                                 CommandletOutput& output) noexcept
    : session_(session), arguments_(arguments), output_(output),
      allocator_(*session.context->allocator), choices_(allocator_), sources_(allocator_),
      plan_(allocator_) {
}

Result<int32> ClipRetargetRun::Run() noexcept {
    using Step = Result<int32> (ClipRetargetRun::*)() noexcept;
    constexpr Step Steps[] = {&ClipRetargetRun::FindAssets, &ClipRetargetRun::ReadChoices,
                              &ClipRetargetRun::CollectSources, &ClipRetargetRun::Plan};
    for (const Step step : Steps) {
        auto code = (this->*step)();
        if (!code || code.Value() != ContinueCommand) {
            return code;
        }
    }

    return Make();
}

Result<int32> ClipRetargetRun::FindAssets() noexcept {
    struct Wanted {
        StringView argument;
        AssetId* id;
    };

    const Wanted wanted[] = {{arguments_.retarget, &retarget_},
                             {arguments_.sourceMesh, &sourceMesh_},
                             {arguments_.targetMesh, &targetMesh_}};
    for (const Wanted& asset : wanted) {
        auto code = Result<int32>::Success(ClipRetargetFailed);
        if (!ResolveAssetArgument(output_, allocator_, ClipRetargetName, session_, asset.argument,
                                  *asset.id, code)) {
            return code;
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> ClipRetargetRun::ReadChoices() noexcept {
    return choices_.Read(output_, session_, arguments_, retarget_);
}

Result<int32> ClipRetargetRun::CollectSources() noexcept {
    for (const StringView argument : arguments_.sources) {
        auto code = sources_.Add(output_, session_, argument);
        if (!code || code.Value() != ContinueCommand) {
            return code;
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> ClipRetargetRun::Plan() noexcept {
    ClipRetargetRequest request;
    request.retarget = retarget_;
    request.sourceMesh = sourceMesh_;
    request.targetMesh = targetMesh_;
    request.assets = sources_.Assets();
    request.usesDefaultProfiles = arguments_.profiles.IsEmpty() && !arguments_.disablesProfiles;
    request.profiles = choices_.Profiles();
    request.gameValues = choices_.GameValues();
    request.folder = arguments_.folder;
    request.replaceFrom = arguments_.replaceFrom;
    request.replaceTo = arguments_.replaceTo;
    request.prefix = arguments_.prefix;
    request.suffix = arguments_.suffix;
    request.overwrites = arguments_.overwrites;
    request.keepsOnlyMovedBones = !arguments_.keepsAllBones;

    AssetDiagnostic failure;
    auto planned = PlanClipRetarget(*session_.service, request, allocator_, plan_, &failure);
    return planned ? Result<int32>::Success(ContinueCommand)
                   : Fail(arguments_.retarget, failure, planned.Error());
}

Result<int32> ClipRetargetRun::Fail(StringView argument, const AssetDiagnostic& failure,
                                    ErrorCode error) noexcept {
    auto entry = session_.service->Index().FindById(failure.asset);
    return WriteFailure(output_, allocator_, ClipRetargetName,
                        entry ? entry.Value()->path.View() : argument, session_.diagnostics,
                        failure, error);
}

Result<int32> ClipRetargetRun::Report(const ClipRetargetPlan& before) noexcept {
    ClipRetargetReport report(output_, allocator_, session_.types.Names(), sources_,
                              arguments_.isCheck);
    auto written = report.WriteItems(plan_);
    if (written) {
        written = report.WriteSkeletonChanges(before, plan_);
    }

    return written ? report.WriteTotals() : Result<int32>::Failure(written.Error());
}

Result<int32> ClipRetargetRun::Make() noexcept {
    // 실행은 더한 pose와 슬롯을 계획에서 뺀다. 무엇을 더했는지 적으려고 남긴다.
    ClipRetargetPlan before(allocator_);
    before.retargetSource = plan_.retargetSource;
    before.addsRetargetSource = plan_.addsRetargetSource;
    if (auto copied = before.newSlots.TryAppend(plan_.newSlots.View()); !copied) {
        return Result<int32>::Failure(copied.Error());
    }

    if (arguments_.isCheck) {
        return Report(before);
    }

    CookWorkScheduler workers(allocator_);
    // 작업 스레드를 띄우지 못하면 이 스레드가 모두 계산한다.
    WorkerScheduler alone(allocator_);
    ClipRetargetContext context;
    context.service = session_.service.Get();
    context.lock = &session_.lock;
    context.scheduler = workers.Get() != nullptr ? workers.Get() : &alone;
    AssetDiagnostic failure;
    auto ran = RunClipRetarget(context, plan_, allocator_, &failure);
    if (!ran && ran.Error() == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(ran.Error());
    }

    auto code = Report(before);
    if (code && !ran) {
        code = Fail(arguments_.targetMesh, failure, ran.Error());
    }

    if (!code) {
        return code;
    }

    auto flushed = FlushCache(output_, allocator_, ClipRetargetName, session_);
    return flushed ? Move(code) : Move(flushed);
}

} // namespace rocks::commandlet_host
