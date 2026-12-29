#include "TextureStreamerLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderLane.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

// 프레임의 순서와 상주 계산이다(Docs/Design/TextureStreaming 5.7.2절).
namespace rocks {

namespace {

// 기록이 이만큼 늘 때마다 계산을 한 프레임 더 늦게 거둔다. 기록 10만 개의 계산이 worker 하나에서 약
// 7–11 ms라(Docs/Design/TextureStreaming 4.10절) 초당 60프레임이면 거둘 때까지 끝난다. 걸린 시간이
// 아니라 수로 정하므로 결과가 worker의 빠르기에 따라 달라지지 않는다.
constexpr usize UsesPerExtraTick = 100000;

// 운영체제가 준 장치 메모리를 다시 묻는 간격(Tick)이다. 드라이버를 부르는 일이라 프레임마다 하지
// 않는다.
constexpr uint32 DeviceBudgetTicks = 60;

bool AreSame(const ConvexVolume<double>& left, const ConvexVolume<double>& right) noexcept {
    bool same = left.planeCount == right.planeCount;
    for (uint32 index = 0; same && index < left.planeCount; ++index) {
        same = left.planes[index].normal == right.planes[index].normal &&
               left.planes[index].distance == right.planes[index].distance;
    }

    return same;
}

bool AreSame(const streaming::StreamingViewpoint& left,
             const streaming::StreamingViewpoint& right) noexcept {
    return left.position == right.position && left.sampleWidth == right.sampleWidth &&
           left.boost == right.boost && left.fixedDistance == right.fixedDistance &&
           left.world == right.world && AreSame(left.frustum, right.frustum);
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

streaming::StreamingUseKind PlanKindOf(TextureUseKind kind) noexcept {
    switch (kind) {
    case TextureUseKind::Ignored:
        return streaming::StreamingUseKind::Unsized;
    case TextureUseKind::FullMips:
        return streaming::StreamingUseKind::FullMips;
    case TextureUseKind::FixedSize:
        return streaming::StreamingUseKind::FixedSize;
    case TextureUseKind::Measured:
        break;
    }

    return streaming::StreamingUseKind::Distance;
}

uint32 AddSaturated(uint32 left, uint32 right) noexcept {
    return left + math::Min(right, NumericLimits<uint32>::Max() - left);
}

} // namespace

void TextureStreamer::Tick(const TextureStreamerInput& input) noexcept {
    changes_.Clear();
    if (shutDown_) {
        return;
    }

    retryTicks_ -= retryTicks_ != 0 ? 1u : 0u;
    shortTicks_ -= shortTicks_ != 0 ? 1u : 0u;
    elapsedFrames_ = AddSaturated(elapsedFrames_, 1);
    UpdateDeviceBytes();
    const bool stored = StoreInput(input);
    const bool collected = CollectCycle();
    CollectTransfers();
    if (CheckDeviceLost()) {
        // 만들 수 있는 것이 없다. 진행 중이던 전송의 결과만 받는다.
        // 받고 기다리는 쪽에 끝났다고 답한다.
        StepPins();
        SettleWatchedUsers();
        SettleWatchedWorlds();
        return;
    }

    StepShortages();

    // 내림이 메모리를 먼저 돌려준다. 고정 목표가 자리가 없어 멈췄으면 계획의 올림은 이번에 하지
    // 않는다: 작은 올림이 staging을 계속 나눠 가져 큰 고정 전송이 끝내 시작하지 못하는 일을 막는다.
    // 메모리가 모자라 쉬는 동안에도 올리지 않는다.
    if (collected) {
        CancelRequested();
        FindStuckShrinks();
        const bool started = StartRequests(planner_.StreamOuts());
        shrinksLeft_ = !started || planStats_.deferredStreamOuts != 0;
    }

    if (StartFixedTransfers() && collected) {
        (void)StartRequests(planner_.StreamIns());
    }

    // 여기까지의 실패를 본 뒤, 다음 계산이 기한이 지난 pin을 보기 전이다.
    StepPins();

    if (!cycleRunning_) {
        SettleWatchedUsers();
        SettleWatchedWorlds();
        if (stored) {
            StartCycle(input);
        }
    }
}

void TextureStreamer::UpdateDeviceBytes() noexcept {
    const bool limited = settings_.poolBytes != NumericLimits<uint64>::Max();
    uint64 bytes = streaming::UnknownDeviceBytes;
    if (limited && deviceSettings_.percent != 0) {
        if (deviceBudgetTicks_ == 0) {
            deviceBudgetTicks_ = DeviceBudgetTicks;
            deviceBudgetBytes_ = device_.QueryMemoryBudget();
        }

        --deviceBudgetTicks_;
        bytes = deviceBudget_.Update(deviceSettings_, deviceBudgetBytes_,
                                     device_.QueryMemoryUsage().otherBytes);
        if (settings_.limitToDevice && deviceBudgetBytes_ == 0 && !deviceBudgetFailureLogged_) {
            deviceBudgetFailureLogged_ = true;
            Log::Warning(LogTextureStreamer,
                         "The graphics device does not report how much video memory is available; "
                         "render.texture_streaming.limit_to_vram has no effect");
        }
    } else {
        // 다시 켜면 바로 묻는다.
        deviceBudgetTicks_ = 0;
    }

    if (bytes != deviceBytes_) {
        deviceBytes_ = bytes;
        ++changeSerial_;
    }
}

bool TextureStreamer::StoreInput(const TextureStreamerInput& input) noexcept {
    if (input.nonStreamingBytes != nonStreamingBytes_) {
        nonStreamingBytes_ = input.nonStreamingBytes;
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
        // 물체가 화면을 벗어난 지 지난 프레임을 잃지 않게 다음 계산에 준다.
        elapsedFrames_ = AddSaturated(elapsedFrames_, cycleElapsedFrames_);
        LogPlanFailure(cycleError_);
        return false;
    }

    planFailureLogged_ = false;
    finishedSerial_ = cycleSerial_;
    planStats_ = planner_.Stats();
    CollectPins();
    const bool settled = planner_.Cancellations().IsEmpty() && planner_.StreamOuts().IsEmpty() &&
                         planner_.StreamIns().IsEmpty() && planStats_.deferredTransfers == 0;
    // 프레임이 지나 숨은 것이 생긴 계산은 바뀐 것이 없어도 요청을 낸다. 그 요청을 시작하지 못할 수
    // 있으므로 전의 표시를 지운다. 그러지 않으면 카메라가 움직일 때까지 다시 하지 않는다.
    settledSerial_ = settled ? cycleSerial_ : 0;

    return true;
}

void TextureStreamer::StartCycle(const TextureStreamerInput& input) noexcept {
    // 앞 계산이 새 요청을 내지 않았고, 그 뒤로 바뀐 것이 없고, 프레임이 지나는 것만으로 숨은 것이
    // 될 물체나 돌아올 예산도 없으면 다시 해도 같다. 쉬는 동안의 프레임은 세지 않는다: 오래 쉰 뒤
    // 카메라를 돌려도 방금까지 보던 것은 아직 보이는 것이다.
    if (settledSerial_ == changeSerial_ && !ChangesWithTime()) {
        elapsedFrames_ = 0;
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
        shrinksLeft_ = false;
        isShrinkStuck_ = false;
        planFailureLogged_ = false;
        settledSerial_ = cycleSerial_;
        elapsedFrames_ = 0;
        return;
    }

    cycleViewpoints_.Clear();
    if (!cycleViewpoints_.TryAppend(viewpoints_.View()) || !ListCyclePins()) {
        LogPlanFailure(ErrorCode::OutOfMemory);
        return;
    }

    for (streaming::StreamingViewpoint& viewpoint : cycleViewpoints_) {
        // 화각이 아주 좁은 카메라 하나가 곱을 넘치게 하면 계획이 모든 World의 계산을 거절한다.
        viewpoint.boost = static_cast<float>(
            math::Min(static_cast<double>(viewpoint.boost) * static_cast<double>(boost_),
                      static_cast<double>(NumericLimits<float>::Max())));
    }

    streaming::ResidencyInput& plan = cycleInput_;
    plan.viewpoints = cycleViewpoints_.View();
    plan.pins = cyclePins_.View();
    plan.elapsedFrames = elapsedFrames_;
    plan.nonStreamingBytes = input.nonStreamingBytes;
    plan.fixedBytes = fixedBytes_;
    plan.deviceBytes = deviceBytes_;
    // 배운 상한 안으로 줄인 몫이다. 낮추지 않았으면 계획이 스스로 구하는 값과 같다.
    const streaming::StreamingRoom room = Room();
    plan.shareLimitBytes = room.shareBytes;

    // 작업 하나가 끝까지 계산하므로 계획 안에서는 나누지 않는다.
    streaming::ResidencySettings settings = settings_;
    settings.framesPerUpdate = 1;
    settings.temporaryBytes = room.temporaryBytes;
    if (auto set = planner_.SetSettings(settings); !set) {
        LogPlanFailure(set.Error());
        return;
    }

    cycleElapsedFrames_ = elapsedFrames_;
    elapsedFrames_ = 0;
    ++cyclesStarted_;
    cycleRunning_ = true;
    cycleDone_ = false;
    cycleError_ = ErrorCode::None;
    cycleTicks_ = AddSaturated(settings_.framesPerUpdate,
                               static_cast<uint32>(uses_.Size() / UsesPerExtraTick));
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
    desc.globalMipBias = desc.terrain || desc.hierarchicalLod ? 0 : mipBias_;
    const streaming::TextureMipLimit limit =
        streaming::SelectTextureMipLimit(row->desc.group, groupLevels_);
    desc.mipBias = limit.mipBias;
    desc.groupMaxMips = limit.maxMips;
    // 자리를 모르는 사용자가 있으면 늘 보이는 것으로 친다. 자리를 아는 쓰임은 기록으로 넣는다.
    desc.usedAnywhere = primary && asset.unmeasured != 0;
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
    // 계획에서 빼고 다시 넣은 등록은 적어 둔 실패가 없다. 두 계산 사이에 목표가 갔다가 돌아오면
    // 뺀 적이 없으므로 여기서 지운다.
    if (row->forgetsPlanFailures) {
        (void)planner_.ClearFailures(row->planHandle);
        row->forgetsPlanFailures = false;
    }

    if (row->failedMips != 0) {
        // 실패한 목표가 지금의 상주 mip 수와 같으면 계획이 거절하고, 그때는 알릴 것도 없다.
        (void)planner_.ReportFailure(row->planHandle, row->failedMips);
        row->failedMips = 0;
    }

    // 고정 목표였다가 돌아온 등록에도 지난 값이 남지 않게 늘 넣는다.
    (void)planner_.SetMemoryLimit(row->planHandle, MemoryLimitOf(*row));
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
        const UserRow& user = users_.ElementAt(row->user);
        desc.kind = PlanKindOf(row->kind);
        desc.texelFactor = row->texelFactor;
        desc.bounds = user.place.bounds;
        desc.boundsMargin = user.place.margin;
        desc.world = user.world;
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

bool TextureStreamer::ChangesWithTime() const noexcept {
    return planStats_.expiringUses != 0 || planStats_.growingBudgetBytes != 0;
}

bool TextureStreamer::IsSettled() const noexcept {
    return shutDown_ ||
           (settledSerial_ == changeSerial_ && !ChangesWithTime() && waitingFixed_.IsEmpty() &&
            memoryRests_ == 0 && transfers_.ActiveCount() == 0 &&
            (viewpoints_.IsEmpty() || FixedSizeUsersLeft() == 0));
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
            // 비우기 표지를 게시하지 못했다(느린 lane은 끝까지 기다린다). lane에 남은 전송은 끝낼
            // 수 없으므로 이어지는 큐의 파괴가 Fatal로 멈춘다.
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
    fixedBytes_ = 0;
    tailBytes_ = 0;
    shrinksLeft_ = false;
    isShrinkStuck_ = false;
    memoryRests_ = 0;
    waitingFixed_.Clear();
    shortTextures_.Clear();
    watchedUsers_.Clear();
    watchedWorlds_.Clear();
    dirtyTextures_.Clear();
    dirtyUses_.Clear();
    removedTextures_.Clear();
    removedUses_.Clear();
    texturesByPlan_.Clear();
    uses_.Clear();
    users_.Clear();
    assetWorlds_.Clear();
    pins_.Clear();
    textures_.Clear();
    assets_.Clear();
    assetIndices_.Clear();
}

} // namespace rocks
