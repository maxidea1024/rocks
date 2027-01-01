#include "BakeCandidate.h"

#include "../../IgnisAllocator.h"
#include "BuildBakeCandidate.h"

#include <Core/Assert.h>
#include <Progress/ProgressBinding.h>

namespace rocks::bake_session {

BakeCandidate::~BakeCandidate() {
    RequestStop();
    (void)Join();
}

Result<void> BakeCandidate::Start(World& world, EditorPackageSet& packages, BakeCandidateDesc desc,
                                  const CancelToken& cancel) noexcept {
    ROCKS_ASSERT(lane_.Get() == nullptr);
    auto stop = CancelSource::CreateLinked(detail::IgnisAllocator(), cancel);
    if (!stop) {
        return Result<void>::Failure(stop.Error());
    }

    desc_ = Move(desc);
    desc_.extract.cancel = stop.Value().Token();
    auto lane = UniquePtr<bake_extract::ExtractGameLane>::TryMake(detail::IgnisAllocator(), world,
                                                                  packages, Move(stop.Value()));
    if (!lane) {
        return Result<void>::Failure(lane.Error());
    }

    if (auto opened = lane.Value()->Open(); !opened) {
        return opened;
    }

    lane_ = Move(lane.Value());
    isDone_.Store<platform::MemoryOrder::Relaxed>(false);
    platform::ThreadOptions options;
    options.name = "LightBakeExtract";
    if (thread_.Start(&Entry, this, options) != platform::ThreadStatus::Success) {
        isDone_.Store<platform::MemoryOrder::Relaxed>(true);
        lane_.Reset();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Result<void>::Success();
}

void BakeCandidate::Entry(void* context) noexcept {
    auto& self = *static_cast<BakeCandidate*>(context);
    {
        // 붙일 수 없으면 진행이 보이지 않을 뿐이다.
        auto binding = ProgressBinding::Bind(self.desc_.progress, ProgressBindingRole::Primary);
        auto built = BuildBakeCandidate(*self.lane_, self.desc_, self.scene_);
        self.error_ = built ? ErrorCode::None : built.Error();
    }

    self.isDone_.Store<platform::MemoryOrder::Release>(true);
}

Result<void> BakeCandidate::Serve(uint64 budgetNanoseconds) noexcept {
    return lane_.Get() != nullptr ? lane_->Serve(budgetNanoseconds) : Result<void>::Success();
}

void BakeCandidate::RequestStop() noexcept {
    if (lane_.Get() != nullptr) {
        lane_->Close();
    }
}

Result<void> BakeCandidate::Join() noexcept {
    if (thread_.IsJoinable()) {
        (void)thread_.Join();
        stats_ = lane_->Stats();
        lane_.Reset();
    }

    return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
}

} // namespace rocks::bake_session
