#include "RetargetProbeStep.h"

#include <Core/Move.h>

namespace rocks::retarget_test {

namespace {

class ProbeWork final : public RetargetStepWork {
public:
    explicit ProbeWork(ProbeLog& log) noexcept : log_(log) {
    }

    void Forget() noexcept override {
        ++log_.forgets;
    }

private:
    ProbeLog& log_;
};

} // namespace

UniquePtr<RetargetStep> ProbeStep::Make(ProbeLog& log, Allocator& allocator) noexcept {
    auto made = UniquePtr<ProbeStep>::TryMake(allocator, log);
    return made ? UniquePtr<RetargetStep>(Move(made.Value())) : UniquePtr<RetargetStep>();
}

Result<UniquePtr<RetargetStep>> ProbeStep::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = Make(log_, allocator);
    return made.Get() != nullptr ? Made::Success(Move(made))
                                 : Made::Failure(ErrorCode::OutOfMemory);
}

Result<bool> ProbeStep::Bind(RetargetBindContext& context) noexcept {
    if (!log_.binds) {
        context.Report(RetargetBindIssue::Kind::NoChains);
    }

    return Result<bool>::Success(log_.binds);
}

Result<UniquePtr<RetargetStepWork>> ProbeStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<ProbeWork>::TryMake(allocator, log_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ++log_.works;
    return Made::Success(Move(made.Value()));
}

bool ProbeStep::Run(RetargetFrame& frame, RetargetStepWork&) const noexcept {
    ++log_.runs;
    log_.pelvis = frame.pelvis;
    log_.deltaSeconds = frame.deltaSeconds;
    for (uint32 bone = 0; log_.pose != nullptr && bone < log_.pose->Size(); ++bone) {
        if (frame.target.IsEvaluated(bone)) {
            (*log_.pose)[bone] = frame.target.Component(bone);
        }
    }

    return log_.succeeds;
}

} // namespace rocks::retarget_test
