#include "TextureStreamerLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <RenderData/RenderStreamSource.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

// 전송의 시작과 결과다(Docs/Design/TextureStreaming 5.7.2절).
namespace rocks {

namespace {

// 전송이 메모리 부족으로 끝난 뒤 새로 올리지 않고 쉬는 Tick 수다. 바로 다시 하면 메모리가 돌아올
// 때까지 매 프레임 같은 mip을 파일에서 읽는다. 메모리가 모자라다고 보는 동안도 이만큼이다.
constexpr uint32 RetryTicks = 30;

// 제한이 없는 풀은 가장 큰 값이므로 넘치지 않게 더한다.
constexpr uint64 AddSaturated(uint64 left, uint64 right) noexcept {
    return left + math::Min(right, NumericLimits<uint64>::Max() - left);
}

} // namespace

// ---- 결과 ----

void TextureStreamer::CollectTransfers() noexcept {
    results_.Clear();
    // 결과의 자리는 전송을 시작할 때 잡아 두었으므로 실패하지 않는다.
    (void)transfers_.Update(results_);
    for (const streaming::MipTransferResult& result : results_) {
        const usize slot = result.transfer.slot.index;
        if (slot >= activeTransfers_.Size()) {
            // 자리를 잡지 못해 바로 취소한 전송이다(StartTransfer).
            continue;
        }

        ActiveTransfer& active = activeTransfers_[slot];
        const uint32 index = active.texture;
        const uint32 pressureGeneration = active.pressureGeneration;
        fixedTransferBytes_ -= active.fixedBytes;
        active = {};

        // 그 사이 지운 등록의 결과면 버린다. 같은 자리를 다시 썼으면 전송 번호가 다르다.
        TextureRow* row = textures_.FindAt(index);
        if (row == nullptr || !row->transferring || row->transfer != result.transfer) {
            continue;
        }

        row->transferring = false;
        const uint32 previousMips = row->residentMips;
        row->residentMips = result.residentMips;
        row->requestedMips = result.residentMips;
        if (result.error == ErrorCode::None) {
            // 전에 실패한 올림은 지금의 상주 mip 수에서는 뜻이 없다.
            row->failedMips = 0;
            transferFailureLogged_ = false;
            shortTicks_ = 0;
            SettleShortage(*row);
            ReportChange(index, ErrorCode::None);
        } else if (result.isDeviceFull) {
            NoteDeviceFull(index, result, pressureGeneration);
        } else if (result.canRetry) {
            // 메모리가 모자란 것은 그 mip의 실패가 아니다. 아래의 UpdateTarget과 다음 계산이 다시
            // 올린다.
            retryTicks_ = RetryTicks;
            NoteTransferShortage(result.error);
        } else if (result.error != ErrorCode::Cancelled && !device_.IsLost()) {
            // 장치를 잃어서 끝난 것은 그 mip의 실패가 아니다. 장치를 다시 만들면 다시 올린다.
            (void)FailTransfer(index, result.targetMips, result.error);
        }

        NoteFixedSizeMips(*row, previousMips);
        UpdateTarget(index);
    }
}

void TextureStreamer::ReportChange(uint32 index, ErrorCode error) noexcept {
    // 자리는 등록할 때 잡아 두었다.
    const TextureRow& row = textures_.ElementAt(index);
    (void)changes_.TryPushBack({.texture = StreamedTextureId{textures_.HandleAt(index)},
                                .asset = row.desc.asset,
                                .handle = row.desc.handle,
                                .residentMips = row.residentMips,
                                .error = error});
}

TextureStreamer::TransferStart TextureStreamer::FailTransfer(uint32 index, uint32 targetMips,
                                                             ErrorCode error) noexcept {
    TextureRow& row = textures_.ElementAt(index);
    row.failedMips = targetMips;
    // 고정 목표보다 큰 mip을 읽던 전송이면 고정 목표까지는 아직 해 보지 않았다.
    if (targetMips > row.residentMips && targetMips <= FixedTarget(row)) {
        // 선택 mip이 안 되는 것은 필수 mip까지의 목표를 실패로 만들지 않는다.
        const bool optional = row.residentMips >= RequiredMips(row);
        row.optionalFailed = row.optionalFailed || optional;
        row.fixedFailed = !optional;
    }

    ReportChange(index, error);
    MarkTexture(index);
    Log::Warning(LogTextureStreamer,
                 "Texture {Asset} could not change from {Resident} to {Target} mips: {Error}",
                 row.desc.asset, row.residentMips, targetMips, ErrorCodeName(error));
    return TransferStart::Failed;
}

// ---- 시작 ----

bool TextureStreamer::Admits(const TextureRow& row, uint32 targetMips, bool fixed) noexcept {
    if (targetMips < row.residentMips) {
        // 지금 쓰는 양은 보지 않는다. 풀을 크게 줄이면 쓰는 양이 상한보다 한참 커서, 내림까지
        // 막으면 하나씩만 나가 오래 걸린다. 함께 내리는 양은 계획이 temporaryBytes로 막는다.
        return true;
    }

    const uint64 bytes = row.desc.plan.BytesFor(targetMips);
    // 곧 만들 것을 먼저 읽는다. 거꾸로 읽으면 그 사이 만든 텍스처가 두 값 모두에서 빠진다.
    const uint64 promised = transfers_.PromisedBytes();
    const graphics::DeviceMemoryUsage usage = device_.QueryMemoryUsage();
    const uint64 ceiling = MemoryCeiling();
    const uint64 used = AddSaturated(usage.streamedTextureBytes, promised);
    if (AddSaturated(used, bytes) <= ceiling) {
        return true;
    }

    // 고정 목표를 모두 올리고 나면 계획을 다 줄여도 자리가 모자란다. 스트리밍을 끈 장면이 그렇다.
    // 기다려도 나아지지 않으므로 시작한다. 전환하는 동안 겹치는 옛 텍스처는 부른
    // 쪽(StartFixedTransfers)이 막는다.
    const uint64 kept = AddSaturated(fixedBytes_, tailBytes_);
    if (fixed && AddSaturated(kept, row.desc.plan.BytesFor(row.residentMips)) > ceiling) {
        return true;
    }

    if (usage.retiringStreamedBytes != 0) {
        // 그리는 프레임이 없으면 다 쓴 옛 텍스처를 돌려받을 때가 없다.
        transfers_.RequestReclaim();
        return false;
    }

    // 돌아올 메모리가 없는데도 자리가 없으면 상한보다 큰 것이다. 하나만 보낸다. 계획이 고정 목표의
    // 몫을 아직 보지 못했으면 곧 줄일 것이 있다.
    const bool planSawFixed = plannedTextures_ == 0 || finishedSerial_ >= fixedSerial_;
    return transfers_.ActiveCount() == 0 && !shrinksLeft_ && (!fixed || planSawFixed);
}

TextureStreamer::TransferStart TextureStreamer::StartTransfer(uint32 index, uint32 targetMips,
                                                              bool fixed, bool urgent) noexcept {
    TextureRow& row = textures_.ElementAt(index);
    if (!Admits(row, targetMips, fixed)) {
        return TransferStart::Later;
    }

    // 결과를 받는 일이 실패하지 않도록 자리를 먼저 잡는다.
    if (!results_.TryEnsureCapacity(transfers_.ActiveCount() + 1)) {
        NoteTransferShortage(ErrorCode::OutOfMemory);
        return TransferStart::Later;
    }

    streaming::MipTransferDesc desc;
    desc.texture = row.desc.handle;
    desc.fullDesc = row.desc.fullDesc;
    desc.residentMips = row.residentMips;
    desc.targetMips = targetMips;
    // 고정 목표는 텍스처를 기다리는 사용자가 있어 늘 급하다. 그래도 소리보다 앞서지는 않는다.
    desc.priority =
        urgent ? render::RenderStreamPriority::Normal : render::RenderStreamPriority::Low;
    const bool grows = targetMips > row.residentMips;
    if (grows) {
        auto source =
            provider_.OpenMips(row.desc.asset, row.desc.handle, row.desc.plan.mipCount - targetMips,
                               targetMips - row.residentMips);
        if (!source) {
            // 메모리가 모자란 것은 그 mip의 실패가 아니다.
            if (source.Error() == ErrorCode::OutOfMemory) {
                NoteTransferShortage(source.Error());
                return TransferStart::Later;
            }

            return FailTransfer(index, targetMips, source.Error());
        }

        desc.source = source.Value();
    }

    // 새 mip들이 staging 예산보다 크면 들어가는 만큼만 올린다. 소스는 더 큰 mip까지 열려 있어도
    // 된다.
    desc.textureBytes = row.desc.plan.BytesFor(desc.targetMips);
    auto begun = transfers_.Begin(desc);
    while (!begun && begun.Error() == ErrorCode::InvalidArgument && grows &&
           desc.targetMips > row.residentMips + 1) {
        --desc.targetMips;
        desc.textureBytes = row.desc.plan.BytesFor(desc.targetMips);
        begun = transfers_.Begin(desc);
    }

    if (!begun) {
        if (desc.source != nullptr) {
            desc.source->OnRendererReleased();
        }

        const ErrorCode error = begun.Error();
        if (error == ErrorCode::OutOfMemory) {
            NoteTransferShortage(error);
        }

        // 줄여 본 것까지 모두 안 되므로 가장 작은 mip 수를 실패로 적는다.
        const bool later = error == ErrorCode::CapacityExceeded || error == ErrorCode::OutOfMemory;
        return later ? TransferStart::Later : FailTransfer(index, desc.targetMips, error);
    }

    const streaming::MipTransferHandle transfer = begun.Value();
    const usize slot = transfer.slot.index;
    if (slot >= activeTransfers_.Size() && !activeTransfers_.TryResize(slot + 1)) {
        // 결과를 등록에 이을 수 없으므로 되돌린다. 자리가 없는 결과는 CollectTransfers가 버린다.
        transfers_.Cancel(transfer);
        NoteTransferShortage(ErrorCode::OutOfMemory);
        return TransferStart::Later;
    }

    ActiveTransfer& active = activeTransfers_[slot];
    active.texture = index;
    active.fixedBytes = fixed ? row.desc.plan.BytesFor(row.residentMips) : 0;
    active.pressureGeneration = pressure_.Generation();
    fixedTransferBytes_ += active.fixedBytes;
    row.transfer = transfer;
    row.requestedMips = desc.targetMips;
    row.transferring = true;
    // 진행 중인 전송의 목표를 다음 계산이 알게 한다.
    MarkTexture(index);
    return TransferStart::Started;
}

void TextureStreamer::NoteTransferShortage(ErrorCode error) noexcept {
    shortTicks_ = RetryTicks;
    if (!transferFailureLogged_) {
        transferFailureLogged_ = true;
        Log::Error(LogTextureStreamer, "A texture mip transfer failed: {Error}; it is tried again",
                   ErrorCodeName(error));
    }
}

bool TextureStreamer::StartFixedTransfers() noexcept {
    // 메모리가 모자라 쉬는 동안에도 끝난 것은 줄에서 뺀다.
    bool blocked = retryTicks_ != 0 || isShrinkStuck_;
    const uint64 temporaryBytes = Room().temporaryBytes;
    bool roomLeft = !blocked;
    usize kept = 0;
    for (usize position = 0; position < waitingFixed_.Size(); ++position) {
        const StreamedTextureId id = waitingFixed_[position];
        TextureRow* row = textures_.Find(id.slot);
        if (row == nullptr) {
            continue;
        }

        const uint32 target = FixedTarget(*row);
        bool waits = target != 0 && !row->fixedFailed && row->residentMips < target;
        if (waits && !row->transferring && roomLeft && row->shortage.growthRest == 0) {
            // 새 텍스처는 어차피 남는다. 잠깐 더 쓰는 것은 그동안 함께 있는 옛 텍스처다. 하나도
            // 없을 때는 상한보다 큰 것도 하나 시작한다.
            const uint64 bytes = row->desc.plan.BytesFor(row->residentMips);
            roomLeft = fixedTransferBytes_ == 0 || (fixedTransferBytes_ < temporaryBytes &&
                                                    bytes <= temporaryBytes - fixedTransferBytes_);
            if (roomLeft) {
                // 필수 mip과 선택 mip은 파일이 다르다. 선택 파일의 실패가 필수 mip을 막지 않게
                // 나눠 올린다.
                const uint32 required = RequiredMips(*row);
                const uint32 step =
                    row->residentMips < required ? math::Min(target, required) : target;
                const TransferStart started = StartTransfer(id.slot.index, step, true, true);
                blocked = started == TransferStart::Later;
                roomLeft = !blocked;
                waits = started != TransferStart::Failed;
            }
        }

        row->waitingFixed = waits;
        if (waits) {
            waitingFixed_[kept++] = id;
        }
    }

    (void)waitingFixed_.TryRemoveAt(kept, waitingFixed_.Size() - kept);
    return !blocked;
}

// ---- 계획의 요청 ----

uint32 TextureStreamer::FindPlanned(streaming::StreamingTextureHandle texture) const noexcept {
    const usize slot = texture.slot.index;
    const uint32 index = slot < texturesByPlan_.Size() ? texturesByPlan_[slot] : NoIndex;
    const TextureRow* row = textures_.FindAt(index);
    const bool matches =
        row != nullptr && row->planned && row->planHandle == texture && FixedTarget(*row) == 0;
    return matches ? index : NoIndex;
}

void TextureStreamer::CancelRequested() noexcept {
    for (const streaming::StreamingTextureHandle texture : planner_.Cancellations()) {
        const uint32 index = FindPlanned(texture);
        if (index != NoIndex && textures_.ElementAt(index).transferring) {
            transfers_.Cancel(textures_.ElementAt(index).transfer);
        }
    }
}

bool TextureStreamer::StartRequests(Span<const streaming::MipTransferRequest> requests) noexcept {
    for (const streaming::MipTransferRequest& request : requests) {
        // 계산하는 동안 상주 mip 수가 바뀌었으면 버린다. 다음 계산이 새로 정한다.
        const uint32 index = FindPlanned(request.texture);
        if (index == NoIndex || textures_.ElementAt(index).transferring ||
            textures_.ElementAt(index).residentMips != request.residentMips) {
            continue;
        }

        if (request.targetMips < request.residentMips &&
            textures_.ElementAt(index).shortage.shrinkRest != 0) {
            continue;
        }

        if (StartTransfer(index, request.targetMips, false, request.urgent) ==
            TransferStart::Later) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
