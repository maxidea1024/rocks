#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

// 프레임의 순서와 상주 계산이다(Docs/Design/TextureStreaming 5.7.2절).
namespace rocks {

namespace {

constexpr LogCategory LogTextureStreamer{"WorldIntegration.TextureStreamer"};

bool AreSame(const streaming::StreamingViewpoint& left,
             const streaming::StreamingViewpoint& right) noexcept {
    return left.position == right.position && left.sampleWidth == right.sampleWidth &&
           left.boost == right.boost && left.fixedDistance == right.fixedDistance;
}

bool AreSame(Span<const streaming::StreamingViewpoint> left,
             Span<const streaming::StreamingViewpoint> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!AreSame(left[index], right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

void TextureStreamer::Tick(const TextureStreamerInput& input) noexcept {
    changes_.Clear();
    if (shutDown_) {
        return;
    }

    retryTicks_ -= retryTicks_ != 0 ? 1u : 0u;
    shortTicks_ -= shortTicks_ != 0 ? 1u : 0u;
    const bool stored = StoreInput(input);
    const bool collected = CollectCycle();
    CollectTransfers();

    // 내림이 메모리를 먼저 돌려준다. 고정 목표가 자리가 없어 멈췄으면 계획의 올림은 이번에 하지
    // 않는다: 작은 올림이 staging을 계속 나눠 가져 큰 고정 전송이 끝내 시작하지 못하는 일을 막는다.
    // 메모리가 모자라 쉬는 동안에도 올리지 않는다.
    if (collected) {
        CancelRequested();
        StartRequests(planner_.StreamOuts());
    }

    if (StartFixedTransfers() && collected) {
        StartRequests(planner_.StreamIns());
    }

    if (!cycleRunning_) {
        SettleWatchedUsers();
        SettleWatchedAssets();
        if (stored) {
            StartCycle(input);
        }
    }
}

bool TextureStreamer::StoreInput(const TextureStreamerInput& input) noexcept {
    if (input.nonStreamingBytes != nonStreamingBytes_ ||
        input.drawnFramesKnown != drawnFramesKnown_) {
        nonStreamingBytes_ = input.nonStreamingBytes;
        drawnFramesKnown_ = input.drawnFramesKnown;
        ++changeSerial_;
    }

    if (AreSame(viewpoints_.View(), input.viewpoints)) {
        return true;
    }

    ++changeSerial_;
    viewpoints_.Clear();
    if (!viewpoints_.TryAppend(input.viewpoints)) {
        LogPlanFailure(ErrorCode::OutOfMemory);
        return false;
    }

    return true;
}

// ---- 계산 ----

void TextureStreamer::RunCycle() noexcept {
    // 바뀐 기록을 옮기는 Begin도 여기서 한다. 기록이 많으면 게임 lane에서 하기에 무겁다.
    if (auto begun = planner_.Begin(cycleInput_); !begun) {
        cycleError_ = begun.Error();
        cycleDone_ = true;
        return;
    }

    // worker 안에서는 ParallelFor가 나누지 않으므로 scheduler를 주지 않는다.
    Result<bool> done = planner_.Advance();
    while (done && !done.Value()) {
        done = planner_.Advance();
    }

    cycleError_ = done ? ErrorCode::None : done.Error();
    cycleDone_ = true;
}

void TextureStreamer::StopCycleTask() noexcept {
    if (!cycleTask_.IsValid()) {
        return;
    }

    // worker가 아직 꺼내지 않았으면 도로 가져온다. 바쁜 worker를 기다리지 않는다.
    auto revoked = cycleTask_.TryRevoke();
    if (!revoked || !revoked.Value()) {
        (void)cycleTask_.Wait();
    }

    cycleTask_.Reset();
}

void TextureStreamer::WaitForCycle() noexcept {
    if (!cycleRunning_) {
        return;
    }

    StopCycleTask();

    // 작업이 없었거나, 회수했거나, scheduler가 작업을 취소했다.
    if (!cycleDone_) {
        RunCycle();
    }
}

bool TextureStreamer::CollectCycle() noexcept {
    if (!cycleRunning_ || --cycleTicks_ != 0) {
        return false;
    }

    WaitForCycle();
    cycleRunning_ = false;
    if (cycleError_ != ErrorCode::None) {
        LogPlanFailure(cycleError_);
        return false;
    }

    planFailureLogged_ = false;
    finishedSerial_ = cycleSerial_;
    planStats_ = planner_.Stats();
    if (planner_.Cancellations().IsEmpty() && planner_.StreamOuts().IsEmpty() &&
        planner_.StreamIns().IsEmpty() && planStats_.deferredTransfers == 0) {
        settledSerial_ = cycleSerial_;
    }

    return true;
}

void TextureStreamer::StartCycle(const TextureStreamerInput& input) noexcept {
    // 앞 계산이 새 요청을 내지 않았고 그 뒤로 바뀐 것이 없으면 다시 해도 같다. 그린 신호가 있으면
    // 프레임이 지나는 것만으로 숨은 텍스처의 요구가 바뀌므로 계속 계산한다.
    if (settledSerial_ == changeSerial_ && !drawnFramesKnown_) {
        return;
    }

    if (!SyncPlan()) {
        LogPlanFailure(ErrorCode::OutOfMemory);
        return;
    }

    cycleSerial_ = changeSerial_;
    if (plannedTextures_ == 0) {
        // 스트리밍이 꺼져 있으면 여기다. 정할 것이 없으므로 계산하지 않고, 등록을 훑지도 않는다.
        planStats_ = {};
        planFailureLogged_ = false;
        settledSerial_ = cycleSerial_;
        return;
    }

    cycleViewpoints_.Clear();
    if (!cycleViewpoints_.TryAppend(viewpoints_.View())) {
        LogPlanFailure(ErrorCode::OutOfMemory);
        return;
    }

    for (streaming::StreamingViewpoint& viewpoint : cycleViewpoints_) {
        viewpoint.boost *= boost_;
    }

    streaming::ResidencyInput& plan = cycleInput_;
    plan.viewpoints = cycleViewpoints_.View();
    plan.confirmedFrame = input.confirmedFrame;
    plan.drawnFramesKnown = input.drawnFramesKnown;
    plan.nonStreamingBytes = input.nonStreamingBytes;
    for (const TextureRow& row : textures_) {
        if (FixedTarget(row) != 0) {
            const uint32 mips = row.transferring ? math::Max(row.residentMips, row.requestedMips)
                                                 : row.residentMips;
            plan.nonStreamingBytes += row.desc.plan.BytesFor(mips);
        }
    }

    // 작업 하나가 끝까지 계산하므로 계획 안에서는 나누지 않는다.
    streaming::ResidencySettings settings = settings_;
    settings.framesPerUpdate = 1;
    if (auto set = planner_.SetSettings(settings); !set) {
        LogPlanFailure(set.Error());
        return;
    }

    ++cyclesStarted_;
    cycleRunning_ = true;
    cycleDone_ = false;
    cycleError_ = ErrorCode::None;
    cycleTicks_ = settings_.framesPerUpdate;
    if (scheduler_ != nullptr) {
        // 내지 못하면 거두는 Tick이 바로 계산한다. 결과와 거두는 때는 같다.
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator_, [this](WorkerTaskContext&) noexcept { RunCycle(); });
        if (body) {
            if (auto task = scheduler_->Submit(Move(body.Value()))) {
                cycleTask_ = Move(task.Value());
            }
        }
    }
}

// ---- 계획에 넣기 ----

bool TextureStreamer::SyncPlan() noexcept {
    for (const streaming::TextureUseHandle use : removedUses_) {
        (void)planner_.RemoveUse(use);
    }

    removedUses_.Clear();
    for (const streaming::StreamingTextureHandle texture : removedTextures_) {
        (void)planner_.RemoveTexture(texture);
    }

    removedTextures_.Clear();

    // 텍스처를 먼저 넣는다. 기록은 텍스처의 계획 핸들을 가리킨다.
    usize done = 0;
    while (done < dirtyTextures_.Size() && SyncTexture(dirtyTextures_[done])) {
        ++done;
    }

    (void)dirtyTextures_.TryRemoveAt(0, done);
    if (!dirtyTextures_.IsEmpty()) {
        return false;
    }

    done = 0;
    while (done < dirtyUses_.Size() && SyncUse(dirtyUses_[done])) {
        ++done;
    }

    (void)dirtyUses_.TryRemoveAt(0, done);
    return dirtyUses_.IsEmpty();
}

bool TextureStreamer::SyncTexture(uint32 index) noexcept {
    TextureRow* row = textures_.FindAt(index);
    if (row == nullptr || !row->dirty) {
        return true;
    }

    const bool primary = assets_.ElementAt(row->asset).primary.slot == textures_.HandleAt(index);
    if (FixedTarget(*row) != 0) {
        if (row->planned) {
            (void)planner_.RemoveTexture(row->planHandle);
            row->planned = false;
            --plannedTextures_;
            if (primary) {
                MarkUsesOfAsset(row->asset);
            }
        }

        row->dirty = false;
        return true;
    }

    streaming::StreamingTextureDesc desc = row->desc.plan;
    const AssetRow& asset = assets_.ElementAt(row->asset);
    // 지형 맵과 멀리 있는 물체를 합친 텍스처의 해상도는 전역 값으로 깎지 않는다.
    desc.mipBias += desc.terrain || desc.hierarchicalLod ? 0 : mipBias_;
    desc.forceResident = desc.forceResident || (primary && asset.unmeasured != 0);
    // 크기를 정하지 않는 쓰임만 있는 텍스처는 그리는 동안 다 올린다. 쓰임이 없으면 올리지 않는다.
    desc.usesComplete = !primary || asset.ignored == 0;
    if (!row->planned) {
        auto added = planner_.AddTexture(desc, row->residentMips);
        if (!added) {
            return false;
        }

        const usize slot = added.Value().slot.index;
        if (slot >= texturesByPlan_.Size() && !texturesByPlan_.TryResize(slot + 1)) {
            (void)planner_.RemoveTexture(added.Value());
            return false;
        }

        texturesByPlan_[slot] = index;
        row->planHandle = added.Value();
        row->planned = true;
        ++plannedTextures_;
        if (primary) {
            MarkUsesOfAsset(row->asset);
        }
    } else if (row->descChanged && !planner_.UpdateTexture(row->planHandle, desc)) {
        return false;
    }

    (void)planner_.SetResidency(row->planHandle, row->residentMips,
                                row->transferring ? row->requestedMips : row->residentMips);
    if (row->failedMips != 0) {
        // 실패한 목표가 지금의 상주 mip 수와 같으면 계획이 거절하고, 그때는 알릴 것도 없다.
        (void)planner_.ReportFailure(row->planHandle, row->failedMips);
        row->failedMips = 0;
    }

    row->descChanged = false;
    row->dirty = false;
    return true;
}

bool TextureStreamer::SyncUse(uint32 index) noexcept {
    UseRow* row = uses_.FindAt(index);
    if (row == nullptr || !row->dirty) {
        return true;
    }

    const TextureRow* texture = textures_.Find(assets_.ElementAt(row->asset).primary.slot);
    const bool wanted = texture != nullptr && texture->planned;
    if (row->planned && (!wanted || row->planTexture != texture->planHandle)) {
        (void)planner_.RemoveUse(row->planHandle);
        row->planned = false;
    }

    if (wanted) {
        streaming::TextureUseDesc desc;
        desc.texelFactor = row->texelFactor;
        desc.bounds = users_.ElementAt(row->user).bounds;
        if (row->planned) {
            (void)planner_.UpdateUse(row->planHandle, desc);
        } else {
            auto added = planner_.AddUse(texture->planHandle, desc);
            if (!added) {
                return false;
            }

            row->planHandle = added.Value();
            row->planTexture = texture->planHandle;
            row->planned = true;
        }
    }

    row->dirty = false;
    return true;
}

// ---- 상태 ----

bool TextureStreamer::IsSettled() const noexcept {
    return shutDown_ || (settledSerial_ == changeSerial_ && waitingFixed_.IsEmpty() &&
                         transfers_.ActiveCount() == 0);
}

void TextureStreamer::LogPlanFailure(ErrorCode error) noexcept {
    if (!planFailureLogged_) {
        planFailureLogged_ = true;
        Log::Error(LogTextureStreamer,
                   "The texture residency could not be updated: {Error}; textures keep their "
                   "current mips until it can",
                   ErrorCodeName(error));
    }
}

void TextureStreamer::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    // 결과를 쓰지 않으므로 worker가 꺼내지 않은 계산은 하지 않는다.
    StopCycleTask();
    cycleRunning_ = false;
    plannedTextures_ = 0;

    // 전송 큐가 정한 순서다(MipTransferQueue.h). 결과의 자리는 전송을 시작할 때 잡아 두었다.
    transfers_.CancelAll();
    transfers_.WaitForReads();
    results_.Clear();
    (void)transfers_.Update(results_);
    // 넘긴 전송이 없으면 lane을 기다리지 않는다. 호스트가 lane을 먼저 멈췄을 수도 있다.
    if (transfers_.ActiveCount() != 0) {
        if (auto drained = lane_.Drain(render::RenderDrainReason::Shutdown); !drained) {
            // lane에 남은 전송은 끝낼 수 없다. 이어지는 큐의 파괴가 Fatal로 멈춘다.
            Log::Error(LogTextureStreamer,
                       "The render lane could not finish the running mip transfers: {Error}",
                       ErrorCodeName(drained.Error()));
        }

        (void)transfers_.Update(results_);
    }

    results_.Clear();
    changes_.Clear();
    activeTransfers_.Clear();
    fixedTransferBytes_ = 0;
    waitingFixed_.Clear();
    watchedUsers_.Clear();
    watchedAssets_.Clear();
    settlingAssets_ = 0;
    dirtyTextures_.Clear();
    dirtyUses_.Clear();
    removedTextures_.Clear();
    removedUses_.Clear();
    texturesByPlan_.Clear();
    uses_.Clear();
    users_.Clear();
    textures_.Clear();
    assets_.Clear();
    assetIndices_.Clear();
}

} // namespace rocks
