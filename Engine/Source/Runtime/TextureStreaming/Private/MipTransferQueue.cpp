#include <TextureStreaming/MipTransferQueue.h>

#include <Base/Checked.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Span.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Meta/LaneTransfer.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderStreamSource.h>

namespace rocks::streaming {

namespace detail {

namespace {

// 전송 하나가 읽는 mip 수의 상한이다. 모든 backend의 텍스처 mip 상한과 같다.
constexpr uint32 MaxTransferMips = 16;

} // namespace

// 전송의 단계다. 괄호는 그 단계의 전송을 만질 수 있는 쪽이다.
enum class MipTransferPhase : uint8 {
    // 읽기가 남았다(IO callback은 자기 읽기의 표시만 한다).
    Reading,
    // 읽기가 모두 끝나 다음 Update를 기다린다(게임 lane).
    Ready,
    // 렌더 lane 작업을 냈다(그 작업).
    OnLane,
    // 끝났다. 결과를 넘기는 일만 남았다(게임 lane).
    Done
};

// mip 하나의 읽기다. IO가 주소를 쥐므로 전송과 함께 고정된다.
struct MipRead {
    render::RenderStreamRead read;
    MipTransferState* transfer = nullptr;
    // 소스에 냈는가다(게임 lane만 본다).
    bool issued = false;
    // 끝났는가다(잠금).
    bool done = false;
};

struct MipTransferState {
    MipTransferQueue* queue = nullptr;
    MipTransferDesc desc;
    graphics::StagingBuffer staging;
    MipRead reads[MaxTransferMips];
    uint32 readCount = 0;
    // 남은 읽기의 취소를 소스에 요청했는가다(게임 lane만 본다). 한 번만 요청한다.
    bool readsCancelled = false;

    // 아래는 큐의 잠금이 지킨다.
    MipTransferPhase phase = MipTransferPhase::Reading;
    uint32 pendingReads = 0;
    ErrorCode error = ErrorCode::None;
    bool canRetry = false;
    // MipTransferResult의 두 값이다. 렌더 lane이 끝내기 전에 적는다.
    bool isDeviceFull = false;
    uint64 liveBytes = 0;
    bool cancelled = false;
    // 진단용 staging 크기다. 놓으면 0이다.
    uint64 stagingBytes = 0;
    // promisedBytes_에 더해 둔 바이트다.
    uint64 promisedBytes = 0;
    // 렌더 lane에 넘기는 순서다: 급한 것 먼저, 그 안에서는 order가 작은 것 먼저.
    bool isUrgent = false;
    uint64 order = 0;
};

// 렌더 lane 작업의 값이다. 게임 lane의 메모리를 가리키지만, 단계가 OnLane인 동안에는 이 작업만
// 전송을 만지고 큐는 작업이 끝날 때까지 전송을 지우지 않는다.
struct MipTransferJob {
    MipTransferState* transfer = nullptr;
};

} // namespace detail

} // namespace rocks::streaming

ROCKS_LANE_TRANSFERABLE(rocks::streaming::detail::MipTransferJob);

namespace rocks::streaming {

using detail::MipRead;
using detail::MipTransferJob;
using detail::MipTransferPhase;
using detail::MipTransferState;

namespace {

bool IsGrowing(const MipTransferDesc& desc) noexcept {
    return desc.targetMips > desc.residentMips;
}

// 가장 작은 mip부터 mips개만 가진 텍스처의 설정이다.
graphics::TextureDesc ResidentDesc(const graphics::TextureDesc& fullDesc, uint32 mips) noexcept {
    graphics::TextureDesc desc = fullDesc;
    const uint32 skipped = fullDesc.mipLevels - mips;
    desc.width = graphics::MipExtent(fullDesc.width, skipped);
    desc.height = graphics::MipExtent(fullDesc.height, skipped);
    if (fullDesc.dimension == graphics::TextureDimension::Texture3D) {
        desc.depth = graphics::MipExtent(fullDesc.depth, skipped);
    }

    desc.mipLevels = mips;
    desc.deferredContents = true;
    desc.isStreamed = true;
    return desc;
}

// BC 텍스처의 가장 큰 mip은 폭과 높이가 블록 크기의 배수여야 한다(D3D의 규칙). ASTC와 ETC2에는 이
// 규칙이 없다. ASTC 6×6은 2의 거듭제곱인 텍스처에서 배수가 되는 일이 없다.
bool IsBlockAligned(const graphics::TextureDesc& desc) noexcept {
    const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(desc.format);
    return !info.topLevelBlockAligned ||
           (desc.width % info.blockWidth == 0 && desc.height % info.blockHeight == 0);
}

bool IsTransferValid(const MipTransferDesc& desc) noexcept {
    const uint32 mipLevels = desc.fullDesc.mipLevels;
    const bool countsValid = desc.residentMips > 0 && desc.targetMips > 0 &&
                             desc.residentMips != desc.targetMips &&
                             desc.residentMips <= mipLevels && desc.targetMips <= mipLevels &&
                             mipLevels <= detail::MaxTransferMips;
    if (!countsValid || desc.texture.IsNull() || (IsGrowing(desc) && desc.source == nullptr)) {
        return false;
    }

    // 형식과 용도는 mip 복사의 규칙과 같다. 공유 mip을 복사하지 못하면 전송할 수 없다.
    const bool usageValid = desc.fullDesc.usage == graphics::TextureUsage::Sampled;
    return usageValid && graphics::ValidateTextureDesc(desc.fullDesc).IsOk() &&
           graphics::CheckTextureMipCopy(desc.fullDesc, 0, desc.fullDesc, 0, 1).IsOk() &&
           IsBlockAligned(ResidentDesc(desc.fullDesc, desc.targetMips));
}

// 새 텍스처를 채운다: 새 mip은 staging에서, 공유 mip은 옛 텍스처에서.
Result<void> FillTexture(graphics::Device& device, const MipTransferState& transfer,
                         graphics::TextureHandle created,
                         graphics::TextureHandle current) noexcept {
    const MipTransferDesc& desc = transfer.desc;
    for (uint32 mip = 0; mip < transfer.readCount; ++mip) {
        const uint8* data = transfer.reads[mip].read.destination.Data();
        const uint64 offset = static_cast<uint64>(data - transfer.staging.data);
        auto uploaded =
            device.UploadTextureFromStaging(created, mip, transfer.staging.handle, offset);
        if (!uploaded) {
            return uploaded;
        }
    }

    if (IsGrowing(desc)) {
        return device.CopyTextureMips(created, transfer.readCount, current, 0, desc.residentMips);
    }

    return device.CopyTextureMips(created, 0, current, desc.residentMips - desc.targetMips,
                                  desc.targetMips);
}

// 렌더 handle을 찾지 못한 까닭을 전송의 결과로 바꾼다. 회수는 표의 상태에 따라 여러 값으로 오므로
// 하나로 모은다. NotFound를 그대로 두면 "소스에 그 mip이 없음"과 섞인다.
ErrorCode HandleError(ErrorCode error) noexcept {
    const bool retired = error == ErrorCode::NotFound || error == ErrorCode::ShuttingDown;
    return retired ? ErrorCode::StaleHandle : error;
}

// 올리는 새 mip의 바이트다.
uint64 UploadBytes(const MipTransferState& transfer) noexcept {
    uint64 bytes = 0;
    for (uint32 index = 0; index < transfer.readCount; ++index) {
        bytes += transfer.reads[index].read.destination.Size();
    }

    return bytes;
}

// 새 장치 텍스처를 만들어 채우고 handle이 가리키게 한다. 실패하면 만든 것을 놓고 handle은 옛
// 텍스처를 그대로 가리킨다. Busy는 기록이 옛 텍스처를 쓰고 있다는 뜻이다. 장치가 새 텍스처를 만들
// 메모리가 없었으면 transfer에 적는다.
Result<void> ReplaceTexture(render::RenderLaneContext& context,
                            MipTransferState& transfer) noexcept {
    const MipTransferDesc& desc = transfer.desc;
    render::RenderHandleTable& handles = context.Handles();
    auto current = handles.Texture(desc.texture);
    if (!current) {
        return Result<void>::Failure(HandleError(current.Error()));
    }

    // 바꾸지 못할 것을 알면 장치 텍스처를 만들지 않는다.
    if (handles.LeaseCount(desc.texture) != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    graphics::Device& device = context.Device();
    auto created = device.CreateTexture(ResidentDesc(desc.fullDesc, desc.targetMips), {});
    if (!created) {
        if (created.Error() == ErrorCode::OutOfMemory) {
            transfer.isDeviceFull = true;
            transfer.liveBytes = device.QueryMemoryUsage().streamedTextureBytes;
        }

        return Result<void>::Failure(created.Error());
    }

    auto filled = FillTexture(device, transfer, created.Value(), current.Value());
    if (!filled) {
        device.Retire(created.Value());
        return filled;
    }

    auto previous = handles.ExchangeTexture(desc.texture, created.Value());
    if (!previous) {
        device.Retire(created.Value());
        return Result<void>::Failure(HandleError(previous.Error()));
    }

    device.Retire(previous.Value());
    return Result<void>::Success();
}

} // namespace

MipTransferQueue::MipTransferQueue(Allocator& allocator, render::RenderLane& lane,
                                   graphics::Device& device) noexcept
    : allocator_(allocator), lane_(lane), device_(device), transfers_(allocator),
      ready_(allocator) {
}

MipTransferQueue::~MipTransferQueue() noexcept {
    if (!transfers_.IsEmpty()) {
        platform::Fatal("MipTransferQueue destroyed with transfers in progress; cancel them and "
                        "collect the results first");
    }
}

bool MipTransferQueue::CanReside(const graphics::TextureDesc& fullDesc, uint32 mips) noexcept {
    return mips > 0 && mips <= fullDesc.mipLevels && IsBlockAligned(ResidentDesc(fullDesc, mips));
}

Result<MipTransferHandle> MipTransferQueue::Begin(const MipTransferDesc& desc) noexcept {
    using Outcome = Result<MipTransferHandle>;
    if (!IsTransferValid(desc)) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<MipTransferState>::TryMake(allocator_);
    if (!made) {
        return Outcome::Failure(made.Error());
    }

    MipTransferState& transfer = *made.Value();
    transfer.queue = this;
    transfer.desc = desc;

    // 새 mip들을 한 staging에 잇는다. 읽는 동안에는 offset만 정하고 주소는 뒤에 채운다.
    uint64 offsets[detail::MaxTransferMips] = {};
    uint64 sizes[detail::MaxTransferMips] = {};
    uint64 stagingBytes = 0;
    const uint32 firstMip = desc.fullDesc.mipLevels - desc.targetMips;
    transfer.readCount = IsGrowing(desc) ? desc.targetMips - desc.residentMips : 0;
    for (uint32 index = 0; index < transfer.readCount; ++index) {
        sizes[index] = graphics::TextureMipBytes(desc.fullDesc, firstMip + index);
        if (sizes[index] == 0 || !TryAlignUp(stagingBytes, StagingMipAlignment, offsets[index]) ||
            !TryAdd(offsets[index], sizes[index], stagingBytes)) {
            return Outcome::Failure(ErrorCode::InvalidArgument);
        }
    }

    // mip 여럿이 staging 예산보다 크면 부른 쪽이 나눠 올린다. 하나가 더 크면 나눌 수 없으므로
    // pool이 혼자일 때 받아 준다.
    if (transfer.readCount > 1 && stagingBytes > device_.StagingStatistics().budgetBytes) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    // 실패할 수 있는 자리 잡기를 staging보다 먼저 한다. 그 뒤로는 되돌릴 것이 없다.
    if (auto reserved = ready_.TryEnsureCapacity(transfers_.Size() + 1); !reserved) {
        return Outcome::Failure(reserved.Error());
    }

    auto added = transfers_.TryAdd(Move(made.Value()));
    if (!added) {
        return Outcome::Failure(added.Error());
    }

    if (stagingBytes != 0) {
        auto staging = device_.AcquireStaging(stagingBytes);
        if (!staging) {
            // 끝난 업로드의 staging을 거둘 다른 lane 작업이 없을 수 있다.
            wantsSubmit_ = wantsSubmit_ || staging.Error() == ErrorCode::CapacityExceeded;
            (void)transfers_.TryRemove(added.Value());
            return Outcome::Failure(staging.Error());
        }

        transfer.staging = staging.Value();
        transfer.stagingBytes = stagingBytes;
    }

    for (uint32 index = 0; index < transfer.readCount; ++index) {
        MipRead& mip = transfer.reads[index];
        mip.transfer = &transfer;
        mip.read.part = firstMip + index;
        mip.read.destination =
            Span<uint8>(transfer.staging.data + offsets[index], static_cast<usize>(sizes[index]));
        mip.read.complete = &OnReadComplete;
        mip.read.owner = &mip;
    }

    {
        platform::LockGuard lock(mutex_);
        transfer.isUrgent = desc.priority == render::RenderStreamPriority::Normal;
        transfer.order = nextOrder_++;
        transfer.promisedBytes = desc.textureBytes;
        promisedBytes_ += desc.textureBytes;
    }

    IssueReads(transfer);
    return Outcome::Success(MipTransferHandle{added.Value()});
}

void MipTransferQueue::IssueReads(MipTransferState& transfer) noexcept {
    // 하나를 더 센다. 읽기가 Read 안에서 바로 끝나도, 모두 내기 전에 단계가 넘어가지 않는다.
    {
        platform::LockGuard lock(mutex_);
        transfer.pendingReads = transfer.readCount + 1;
    }

    ErrorCode startError = ErrorCode::None;
    uint32 unissued = 0;
    for (uint32 index = 0; index < transfer.readCount; ++index) {
        MipRead& mip = transfer.reads[index];
        if (startError == ErrorCode::None) {
            mip.issued = true;
            auto started = transfer.desc.source->Read(mip.read, transfer.desc.priority);
            if (started) {
                continue;
            }

            startError = started.Error();
            mip.issued = false;
        }

        ++unissued;
    }

    {
        platform::LockGuard lock(mutex_);
        if (transfer.error == ErrorCode::None) {
            transfer.error = startError;
        }

        transfer.pendingReads -= unissued + 1;
        if (transfer.pendingReads == 0) {
            transfer.phase = MipTransferPhase::Ready;
        }
    }

    if (startError != ErrorCode::None) {
        CancelReads(transfer);
    }
}

void MipTransferQueue::OnReadComplete(render::RenderStreamRead& read, ErrorCode error) noexcept {
    MipRead& mip = *static_cast<MipRead*>(read.owner);
    MipTransferState& transfer = *mip.transfer;
    MipTransferQueue& queue = *transfer.queue;

    // 잠금을 놓은 뒤에는 게임 lane이 전송을 끝내고 지울 수 있으므로 아무것도 만지지 않는다. 깨우는
    // 일도 잠금 안에서 한다.
    platform::LockGuard lock(queue.mutex_);
    mip.done = true;
    if (transfer.error == ErrorCode::None) {
        transfer.error = error;
    }

    --transfer.pendingReads;
    if (transfer.pendingReads == 0) {
        transfer.phase = MipTransferPhase::Ready;
        queue.readsChanged_.NotifyAll();
    }
}

void MipTransferQueue::CancelReads(MipTransferState& transfer) noexcept {
    if (transfer.readsCancelled) {
        return;
    }

    transfer.readsCancelled = true;
    for (uint32 index = 0; index < transfer.readCount; ++index) {
        MipRead& mip = transfer.reads[index];
        bool pending = false;
        {
            platform::LockGuard lock(mutex_);
            pending = mip.issued && !mip.done;
        }

        // 소스는 이 안에서 완료를 부를 수 있다. 그 사이 끝난 읽기의 취소는 소스가 무시한다.
        if (pending) {
            transfer.desc.source->Cancel(mip.read);
        }
    }
}

void MipTransferQueue::RequestCancel(MipTransferState& transfer) noexcept {
    bool reading = false;
    {
        platform::LockGuard lock(mutex_);
        if (transfer.cancelled || transfer.phase == MipTransferPhase::Done) {
            return;
        }

        transfer.cancelled = true;
        reading = transfer.phase == MipTransferPhase::Reading;
    }

    if (reading) {
        CancelReads(transfer);
    }
}

void MipTransferQueue::Cancel(MipTransferHandle transfer) noexcept {
    if (UniquePtr<MipTransferState>* found = transfers_.Find(transfer.slot)) {
        RequestCancel(**found);
    }
}

void MipTransferQueue::CancelAll() noexcept {
    for (usize index = 0; index < transfers_.SlotCount(); ++index) {
        if (UniquePtr<MipTransferState>* found = transfers_.FindAt(index)) {
            RequestCancel(**found);
        }
    }
}

bool MipTransferQueue::Advance(MipTransferState& transfer) noexcept {
    MipTransferPhase phase = MipTransferPhase::Reading;
    ErrorCode error = ErrorCode::None;
    {
        platform::LockGuard lock(mutex_);
        phase = transfer.phase;
        error = transfer.cancelled ? ErrorCode::Cancelled : transfer.error;
    }

    if (phase == MipTransferPhase::Reading) {
        // 읽기 하나가 실패했다. 나머지는 쓸 데가 없다.
        if (error != ErrorCode::None) {
            CancelReads(transfer);
        }

        return false;
    }

    if (phase != MipTransferPhase::Ready) {
        return false;
    }

    if (error != ErrorCode::None) {
        Finish(transfer, error, error == ErrorCode::OutOfMemory);
        return false;
    }

    // 단계를 먼저 바꾼다. Inline 모드의 lane은 PostResource 안에서 작업을 끝낸다.
    {
        platform::LockGuard lock(mutex_);
        transfer.phase = MipTransferPhase::OnLane;
    }

    auto posted = lane_.PostResource(MipTransferJob{&transfer}, &RunOnLane);
    if (!posted) {
        Finish(transfer, posted.Error(), posted.Error() == ErrorCode::OutOfMemory);
    }

    return posted.IsOk();
}

void MipTransferQueue::RunOnLane(render::RenderLaneContext& context, MipTransferJob& job) noexcept {
    MipTransferState& transfer = *job.transfer;
    MipTransferQueue& queue = *transfer.queue;
    bool cancelled = false;
    {
        platform::LockGuard lock(queue.mutex_);
        cancelled = transfer.cancelled;
    }

    if (cancelled) {
        queue.Finish(transfer, ErrorCode::Cancelled, false);
        return;
    }

    auto replaced = ReplaceTexture(context, transfer);
    if (!replaced && replaced.Error() == ErrorCode::Busy) {
        // 다음 Update가 다시 낸다. 여기서 바로 다시 내면 lease가 풀릴 때까지 lane이 헛돈다. 상한이
        // 작을 때 뒤의 것을 계속 막지 않도록 맨 뒤로 보낸다.
        platform::LockGuard lock(queue.mutex_);
        transfer.isUrgent = false;
        transfer.order = queue.nextOrder_++;
        transfer.phase = MipTransferPhase::Ready;
        return;
    }

    const ErrorCode error = replaced ? ErrorCode::None : replaced.Error();
    queue.Finish(transfer, error, error == ErrorCode::OutOfMemory && !transfer.isDeviceFull);
}

void MipTransferQueue::Finish(MipTransferState& transfer, ErrorCode error, bool canRetry) noexcept {
    // 올린 staging은 pool이 업로드 fence 뒤에 다시 쓴다.
    if (transfer.staging.data != nullptr) {
        device_.ReleaseStaging(transfer.staging.handle);
        transfer.staging = {};
    }

    platform::LockGuard lock(mutex_);
    if (error == ErrorCode::None) {
        ++totals_.completed;
        totals_.grown += transfer.desc.targetMips > transfer.desc.residentMips ? 1u : 0u;
        totals_.uploadedBytes += UploadBytes(transfer);
    } else if (error == ErrorCode::Cancelled) {
        ++totals_.cancelled;
    } else {
        ++totals_.failed;
    }

    // 새 텍스처는 장치가 이미 세고 있다. 뺀 뒤에 세면 그 사이 두 값 모두에서 빠진다.
    promisedBytes_ -= transfer.promisedBytes;
    transfer.promisedBytes = 0;
    transfer.stagingBytes = 0;
    transfer.error = error;
    transfer.canRetry = canRetry;
    transfer.phase = MipTransferPhase::Done;
}

uint64 MipTransferQueue::PromisedBytes() const noexcept {
    platform::LockGuard lock(mutex_);
    return promisedBytes_;
}

bool MipTransferQueue::IsUploadReady(const MipTransferState& transfer) const noexcept {
    platform::LockGuard lock(mutex_);
    return IsGrowing(transfer.desc) && transfer.phase == MipTransferPhase::Ready &&
           transfer.error == ErrorCode::None && !transfer.cancelled;
}

void MipTransferQueue::PostUploads() noexcept {
    // 순서 값은 단계가 Ready인 동안 게임 lane만 만진다.
    algo::Sort(
        ready_.View(), [](const MipTransferState* left, const MipTransferState* right) noexcept {
            return left->isUrgent != right->isUrgent ? left->isUrgent : left->order < right->order;
        });

    uint32 uploads = 0;
    uint64 uploadBytes = 0;
    for (MipTransferState* const transfer : ready_) {
        const uint64 bytes = UploadBytes(*transfer);
        const bool fits =
            (limits_.maxUploads == 0 || uploads < limits_.maxUploads) &&
            (limits_.maxUploadBytes == 0 || (uploadBytes <= limits_.maxUploadBytes &&
                                             bytes <= limits_.maxUploadBytes - uploadBytes));
        // 상한보다 큰 전송도 언젠가 넘어가야 하므로 하나는 넘긴다.
        if (uploads != 0 && !fits) {
            break;
        }

        wantsSubmit_ = Advance(*transfer) || wantsSubmit_;
        ++uploads;
        uploadBytes += bytes;
    }

    ready_.Clear();
}

Result<void> MipTransferQueue::Update(Array<MipTransferResult>& results) noexcept {
    // 내림과, 실패하거나 취소한 전송은 상한과 상관없이 바로 처리한다. 메모리와 staging을 돌려준다.
    for (usize index = 0; index < transfers_.SlotCount(); ++index) {
        UniquePtr<MipTransferState>* found = transfers_.FindAt(index);
        if (found == nullptr) {
            continue;
        }

        if (IsUploadReady(**found)) {
            (void)ready_.TryPushBack(found->Get());
        } else {
            wantsSubmit_ = Advance(**found) || wantsSubmit_;
        }
    }

    PostUploads();

    // 넘긴 전송이 기록한 복사를 제출한다. 작업을 내지 못했으면(메모리 부족) 다음 Update가 다시
    // 낸다. 그리는 프레임이 없으면 대신 제출해 줄 것이 없다.
    if (wantsSubmit_) {
        wantsSubmit_ = !lane_.SubmitUploads();
    }

    for (usize index = 0; index < transfers_.SlotCount(); ++index) {
        UniquePtr<MipTransferState>* found = transfers_.FindAt(index);
        if (found == nullptr) {
            continue;
        }

        MipTransferState& transfer = **found;
        ErrorCode error = ErrorCode::None;
        bool canRetry = false;
        {
            platform::LockGuard lock(mutex_);
            if (transfer.phase != MipTransferPhase::Done) {
                continue;
            }

            error = transfer.error;
            canRetry = transfer.canRetry;
        }

        MipTransferResult result;
        result.transfer = MipTransferHandle{transfers_.HandleAt(index)};
        result.texture = transfer.desc.texture;
        result.residentMips =
            error == ErrorCode::None ? transfer.desc.targetMips : transfer.desc.residentMips;
        result.targetMips = transfer.desc.targetMips;
        result.error = error;
        result.canRetry = canRetry;
        result.isDeviceFull = transfer.isDeviceFull;
        result.liveBytes = transfer.liveBytes;
        // 자리를 잡은 뒤에 지운다. 할당이 실패하면 결과는 다음 호출까지 남는다.
        auto pushed = results.TryPushBack(result);
        if (!pushed) {
            return Result<void>::Failure(pushed.Error());
        }

        render::RenderStreamSource* source = transfer.desc.source;
        (void)transfers_.TryRemove(result.transfer.slot);
        if (source != nullptr) {
            source->OnRendererReleased();
        }
    }

    return Result<void>::Success();
}

void MipTransferQueue::WaitForReads() noexcept {
    platform::LockGuard lock(mutex_);
    for (usize index = 0; index < transfers_.SlotCount(); ++index) {
        UniquePtr<MipTransferState>* found = transfers_.FindAt(index);
        while (found != nullptr && (*found)->phase == MipTransferPhase::Reading) {
            readsChanged_.Wait(mutex_);
        }
    }
}

MipTransferStats MipTransferQueue::Stats() const noexcept {
    platform::LockGuard lock(mutex_);
    MipTransferStats stats = totals_;
    stats.active = transfers_.Size();
    stats.promisedBytes = promisedBytes_;
    for (usize index = 0; index < transfers_.SlotCount(); ++index) {
        const UniquePtr<MipTransferState>* found = transfers_.FindAt(index);
        if (found != nullptr) {
            stats.reading += (*found)->phase == MipTransferPhase::Reading ? 1u : 0u;
            stats.stagingBytes += (*found)->stagingBytes;
        }
    }

    return stats;
}

} // namespace rocks::streaming
