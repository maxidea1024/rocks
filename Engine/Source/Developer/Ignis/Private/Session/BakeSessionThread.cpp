#include "BakeSessionThread.h"

#include "../IgnisAllocator.h"

#include <Ignis/BakeExtractResult.h>
#include <Ignis/ReadBakedDepthMaps.h>
#include <Ignis/ReadBakedVolume.h>
#include <Ignis/RunBakeWorker.h>

namespace rocks::bake_session {

namespace BakeSessionThread_cpp {

namespace {

// 결과가 온전하지 않은 것은 진단(IGN018)이 말한다.
BakeThreadOutcome OutcomeOf(ErrorCode error) noexcept {
    BakeThreadOutcome out;
    out.status = error == ErrorCode::Cancelled ? BakeWorkerRunStatus::Cancelled
                                               : BakeWorkerRunStatus::Failed;
    out.error =
        error == ErrorCode::Cancelled || error == ErrorCode::CorruptData ? ErrorCode::None : error;
    return out;
}

} // namespace

} // namespace BakeSessionThread_cpp

BakeSessionThread::BakeSessionThread() noexcept
    : depthMaps_(detail::IgnisAllocator()), images_(detail::IgnisAllocator()) {
}

BakeSessionThread::~BakeSessionThread() {
    Stop();
}

Result<void> BakeSessionThread::Start(const BakeSessionThreadDesc& desc) noexcept {
    desc_ = desc;
    platform::ThreadOptions options;
    options.name = "LightBakeSession";
    const platform::ThreadStatus started = thread_.Start(&Entry, this, options);
    return started == platform::ThreadStatus::Success ? Result<void>::Success()
                                                      : Result<void>::Failure(ErrorCode::NotReady);
}

void BakeSessionThread::Stop() noexcept {
    if (!thread_.IsJoinable()) {
        return;
    }

    {
        platform::LockGuard lock(mutex_);
        isStopping_ = true;
    }

    changed_.NotifyAll();
    (void)thread_.Join();
}

BakeThreadPhase BakeSessionThread::Phase() const noexcept {
    platform::LockGuard lock(mutex_);
    return phase_;
}

bool BakeSessionThread::TakeImages(Array<BakedLightmapImages>& out) noexcept {
    {
        platform::LockGuard lock(mutex_);
        if (images_.IsEmpty()) {
            return false;
        }

        out = Move(images_);
        images_ = Array<BakedLightmapImages>(detail::IgnisAllocator());
    }

    changed_.NotifyAll();
    return true;
}

void BakeSessionThread::Entry(void* context) noexcept {
    auto& self = *static_cast<BakeSessionThread*>(context);
    self.outcome_ = self.Run();
    self.SetPhase(BakeThreadPhase::Done);
}

BakeThreadOutcome BakeSessionThread::Run() noexcept {
    using namespace BakeSessionThread_cpp;
    if (auto ran = RunBakeWorker(desc_.worker, run_); !ran) {
        return OutcomeOf(ran.Error());
    }

    if (run_.status != BakeWorkerRunStatus::Ok) {
        BakeThreadOutcome out;
        out.status = run_.status;
        return out;
    }

    auto built = Build();
    // Build가 실패해도 까닭을 남긴다.
    if (auto added = run_.diagnostics.TryAppend(builder_.Diagnostics()); !added) {
        return OutcomeOf(added.Error());
    }

    if (!built) {
        return OutcomeOf(built.Error());
    }

    BakeThreadOutcome out;
    out.status = BakeWorkerRunStatus::Ok;
    return out;
}

Result<void> BakeSessionThread::Build() noexcept {
    const StringView outDirectory = desc_.worker.outDirectory;
    if (auto read = ReadBakedDepthMaps(*desc_.extracted, run_.file, outDirectory, depthMaps_,
                                       run_.diagnostics);
        !read) {
        return read;
    }

    if (auto read =
            ReadBakedVolume(*desc_.extracted, run_.file, outDirectory, volume_, run_.diagnostics);
        !read) {
        return read;
    }

    BakedLightmapBuildDesc build;
    build.extracted = desc_.extracted;
    build.run = &run_;
    build.outDirectory = outDirectory;
    build.scheduler = desc_.scheduler;
    build.cancel = desc_.worker.cancel;
    if (auto prepared = builder_.Prepare(build); !prepared) {
        return prepared;
    }

    SetPhase(BakeThreadPhase::Building);
    Array<BakedLightmapImages> images(detail::IgnisAllocator());
    while (!builder_.IsDone()) {
        if (auto waited = WaitUntilTaken(); !waited) {
            return waited;
        }

        if (auto built = builder_.BuildNext(images); !built) {
            return built;
        }

        platform::LockGuard lock(mutex_);
        images_ = Move(images);
        images = Array<BakedLightmapImages>(detail::IgnisAllocator());
    }

    return Result<void>::Success();
}

Result<void> BakeSessionThread::WaitUntilTaken() noexcept {
    platform::LockGuard lock(mutex_);
    while (!isStopping_ && !images_.IsEmpty()) {
        (void)changed_.Wait(mutex_);
    }

    return isStopping_ ? Result<void>::Failure(ErrorCode::Cancelled) : Result<void>::Success();
}

void BakeSessionThread::SetPhase(BakeThreadPhase phase) noexcept {
    platform::LockGuard lock(mutex_);
    phase_ = phase;
}

} // namespace rocks::bake_session
