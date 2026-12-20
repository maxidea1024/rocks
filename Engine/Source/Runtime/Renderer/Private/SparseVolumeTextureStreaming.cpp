#include <Renderer/SparseVolumeTextureStreaming.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Renderer/RendererLog.h>

// sparse volume texture 스트리밍이다(Docs/Design/Renderer 48.9절 — UE
// SparseVolumeTextureStreamingManager.cpp·SparseVolumeTextureStreamingInstance.cpp).
namespace rocks::render {

namespace {

constexpr uint32 NoPending = NumericLimits<uint32>::Max();
constexpr uint32 NotInHeap = NumericLimits<uint32>::Max();
constexpr uint32 MaxReadAttempts = 3;
constexpr uint8 BlockingPriority = 0xFFu;
constexpr float SmallNumber = 1.0e-8f;
constexpr uint32 PackedCoordMask = (1u << 24u) - 1u;

// UE FMath::Clamp다(minimum > maximum이면 value < minimum ? minimum : maximum).
float UeClamp(float value, float minimum, float maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

float FractionalPart(float value) noexcept {
    return value - math::Floor(value);
}

int64 CeilToInt64(double value) noexcept {
    return int64(math::Ceil(value));
}

uint32 LowestSetBit(uint16 mask) noexcept {
    uint32 bit = 0;
    while (bit < 16 && (mask & (1u << bit)) == 0) {
        ++bit;
    }

    return bit;
}

// 읽기 완료 자리다. 소스가 아무 스레드에서 오류를 두고 event를 켠 뒤 completed를 마지막으로
// 발행한다 (Signal은 잠금을 푼 뒤에도 event를 건드리므로 completed를 본 뒤에야 칸을 다시 쓴다).
struct StreamReadSignal {
    platform::ManualResetEvent done;
    uint32 completed = 0;
    ErrorCode error = ErrorCode::None;
};

void CompleteStreamRead(RenderSparseVolumeTextureStreamRead& read, ErrorCode error) noexcept {
    StreamReadSignal& signal = *static_cast<StreamReadSignal*>(read.owner);
    signal.error = error;
    signal.done.Signal();
    platform::AtomicStore<platform::MemoryOrder::Release>(&signal.completed, 1u);
}

bool IsStreamReadComplete(const StreamReadSignal& signal) noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&signal.completed) != 0;
}

// complete를 기다린다. event 뒤 completed 발행까지는 소스 스레드의 몇 명령이다.
void WaitStreamRead(StreamReadSignal& signal) noexcept {
    (void)signal.done.Wait();
    platform::SpinBackoff backoff;
    while (!IsStreamReadComplete(signal)) {
        backoff.Pause();
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------
// tile 할당자(UE FTileAllocator)
// ---------------------------------------------------------------------------------------------

SparseVolumeTileAllocator::SparseVolumeTileAllocator(Allocator& allocator) noexcept
    : allocations_(allocator), keys_(allocator), heap_(allocator), positions_(allocator) {
}

Result<void> SparseVolumeTileAllocator::Init(const IntVec3& tiles) noexcept {
    if (tiles.x < 1 || tiles.y < 1 || tiles.z < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize capacity = usize(tiles.x) * usize(tiles.y) * usize(tiles.z);
    allocations_.Clear();
    keys_.Clear();
    heap_.Clear();
    positions_.Clear();
    if (auto sized = allocations_.TryResize(capacity); !sized) {
        return sized;
    }

    if (auto sized = keys_.TryResize(capacity); !sized) {
        return sized;
    }

    if (auto sized = positions_.TryResize(capacity); !sized) {
        return sized;
    }

    if (auto reserved = heap_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    tiles_ = tiles;
    for (usize slot = 0; slot < capacity; ++slot) {
        allocations_[slot] = Allocation{};
        keys_[slot] = 0;
        positions_[slot] = NotInHeap;
    }

    // slot 0은 null tile이다(늘 잠김).
    allocations_[0] = Allocation{0, 0, true, true};
    allocated_ = 1;
    for (usize slot = 1; slot < capacity; ++slot) {
        HeapPush(uint32(slot), 0);
    }

    return Result<void>::Success();
}

uint32 SparseVolumeTileAllocator::Allocate(uint32 update, uint32 freeThreshold, uint32 frame,
                                           uint32 tile, uint32 priority, bool locked,
                                           Allocation& previous) noexcept {
    previous = Allocation{};
    if (heap_.IsEmpty()) {
        return NoSlot;
    }

    const uint32 slot = heap_[0];
    // 이번 갱신에 요청된 slot은 다시 쓰지 않는다.
    const uint64 lastRequested = keys_[slot] >> 32u;
    if (lastRequested + freeThreshold >= update) {
        return NoSlot;
    }

    Allocation& allocation = allocations_[slot];
    if (allocation.allocated) {
        previous = allocation;
        --allocated_;
    }

    allocation = Allocation{frame, tile, locked, true};
    if (locked) {
        HeapRemove(slot);
    } else {
        HeapUpdate(slot, (uint64(update) << 32u) + priority);
    }

    ++allocated_;
    return graphics::PackSparseVolumeTileCoord(SparseVolumeTileSlotCoord(slot, tiles_));
}

void SparseVolumeTileAllocator::UpdateUsage(uint32 update, uint32 coord, uint32 priority) noexcept {
    const uint32 slot = LinearOf(coord & PackedCoordMask);
    if (slot < positions_.Size() && positions_[slot] != NotInHeap) {
        HeapUpdate(slot, (uint64(update) << 32u) + priority);
    }
}

void SparseVolumeTileAllocator::Free(uint32 coord) noexcept {
    const uint32 slot = LinearOf(coord & PackedCoordMask);
    // null tile(slot 0)과 범위 밖은 놓지 않는다.
    if (slot == 0 || slot >= allocations_.Size() || !allocations_[slot].allocated) {
        return;
    }

    allocations_[slot] = Allocation{};
    if (positions_[slot] != NotInHeap) {
        HeapUpdate(slot, 0);
    } else {
        HeapPush(slot, 0);
    }

    --allocated_;
}

const SparseVolumeTileAllocator::Allocation&
SparseVolumeTileAllocator::At(uint32 coord) const noexcept {
    static const Allocation None{};
    const uint32 slot = LinearOf(coord & PackedCoordMask);
    return slot < allocations_.Size() ? allocations_[slot] : None;
}

uint32 SparseVolumeTileAllocator::LinearOf(uint32 coord) const noexcept {
    const IntVec3 tile = graphics::UnpackSparseVolumeTileCoord(coord);
    if (tile.x >= tiles_.x || tile.y >= tiles_.y || tile.z >= tiles_.z) {
        return NotInHeap;
    }

    return uint32(tile.z) * uint32(tiles_.y) * uint32(tiles_.x) +
           uint32(tile.y) * uint32(tiles_.x) + uint32(tile.x);
}

bool SparseVolumeTileAllocator::Less(uint32 a, uint32 b) const noexcept {
    return keys_[a] != keys_[b] ? keys_[a] < keys_[b] : a < b;
}

void SparseVolumeTileAllocator::Swap(uint32 a, uint32 b) noexcept {
    const uint32 slotA = heap_[a];
    const uint32 slotB = heap_[b];
    heap_[a] = slotB;
    heap_[b] = slotA;
    positions_[slotB] = a;
    positions_[slotA] = b;
}

void SparseVolumeTileAllocator::SiftUp(uint32 position) noexcept {
    while (position > 0) {
        const uint32 parent = (position - 1) / 2;
        if (!Less(heap_[position], heap_[parent])) {
            break;
        }

        Swap(position, parent);
        position = parent;
    }
}

void SparseVolumeTileAllocator::SiftDown(uint32 position) noexcept {
    const uint32 count = uint32(heap_.Size());
    for (;;) {
        const uint32 left = position * 2 + 1;
        if (left >= count) {
            break;
        }

        const uint32 right = left + 1;
        uint32 smallest = left;
        if (right < count && Less(heap_[right], heap_[left])) {
            smallest = right;
        }

        if (!Less(heap_[smallest], heap_[position])) {
            break;
        }

        Swap(position, smallest);
        position = smallest;
    }
}

void SparseVolumeTileAllocator::HeapPush(uint32 slot, uint64 key) noexcept {
    keys_[slot] = key;
    positions_[slot] = uint32(heap_.Size());
    // Init이 capacity만큼 확보했다.
    (void)heap_.TryPushBack(slot);
    SiftUp(positions_[slot]);
}

void SparseVolumeTileAllocator::HeapRemove(uint32 slot) noexcept {
    const uint32 position = positions_[slot];
    if (position == NotInHeap) {
        return;
    }

    const uint32 last = uint32(heap_.Size()) - 1;
    if (position != last) {
        Swap(position, last);
    }

    (void)heap_.TryResize(last);
    positions_[slot] = NotInHeap;
    if (position < last) {
        SiftDown(position);
        SiftUp(position);
    }
}

void SparseVolumeTileAllocator::HeapUpdate(uint32 slot, uint64 key) noexcept {
    keys_[slot] = key;
    SiftUp(positions_[slot]);
    SiftDown(positions_[slot]);
}

// ---------------------------------------------------------------------------------------------
// instance(UE FStreamingInstance)
// ---------------------------------------------------------------------------------------------

SparseVolumeTextureStreamingInstance::SparseVolumeTextureStreamingInstance(
    uint32 key, int32 frameCount, Span<const uint32> mipStreamingSizes,
    const SparseVolumeTextureStreamingSettings& settings,
    const SparseVolumeTextureStreamingInstanceRequest& request) noexcept
    : mipStreamingSizes_(mipStreamingSizes), settings_(&settings), key_(key),
      frameCount_(frameCount), lowestRequestedMip_(NumericLimits<float>::Max()),
      lowestRequestedBlockingMip_(NumericLimits<float>::Max()) {
    const bool blocking = (request.flags & RenderSparseVolumeTextureRequestBlocking) != 0;
    previousAverageTime_ = request.time;
    averageTime_ = request.time;
    deltaTime_ = 0.0;
    update_ = request.update;
    previousAverageFrame_ = request.frame;
    averageFrame_ = request.frame;
    requestsThisUpdate_ = 1;
    lowestRequestedMip_ = blocking ? NumericLimits<float>::Max() : request.mip;
    lowestRequestedBlockingMip_ = blocking ? request.mip : NumericLimits<float>::Max();
    estimatedFrameRate_ = (request.flags & RenderSparseVolumeTextureRequestHasFrameRate) != 0
                              ? request.frameRate
                              : 0.0f;
    // 앞 자료가 없으니 정방향으로 본다(UE와 같다).
    playForwards_ = true;
    playBackwards_ = false;
    blocking_ = blocking;
}

void SparseVolumeTextureStreamingInstance::AddRequest(
    const SparseVolumeTextureStreamingInstanceRequest& request) noexcept {
    if (request.update > update_) {
        previousAverageTime_ = averageTime_;
        update_ = request.update;
        previousAverageFrame_ = averageFrame_;
        requestsThisUpdate_ = 0;
        lowestRequestedMip_ = NumericLimits<float>::Max();
        lowestRequestedBlockingMip_ = NumericLimits<float>::Max();
        playForwards_ = false;
        playBackwards_ = false;
        blocking_ = false;
    }

    const bool blocking = (request.flags & RenderSparseVolumeTextureRequestBlocking) != 0;
    averageFrame_ = requestsThisUpdate_ == 0
                        ? request.frame
                        : WrappedWeightedAverage(request.frame, 1.0f, averageFrame_,
                                                 float(requestsThisUpdate_), frameCount_);
    averageTime_ =
        (averageTime_ * double(requestsThisUpdate_) + request.time) / (requestsThisUpdate_ + 1.0);
    deltaTime_ = math::Max(0.0, averageTime_ - previousAverageTime_);
    estimatedFrameRate_ = 0.0f;
    if ((request.flags & RenderSparseVolumeTextureRequestHasFrameRate) != 0 &&
        !settings_->forceEstimateFrameRate) {
        estimatedFrameRate_ = request.frameRate;
    } else if (deltaTime_ > 0.0) {
        estimatedFrameRate_ = float(
            math::Abs(ShortestWrappedDistance(averageFrame_, previousAverageFrame_, frameCount_)) /
            deltaTime_);
    }

    if (blocking) {
        lowestRequestedBlockingMip_ = math::Min(lowestRequestedBlockingMip_, request.mip);
    } else {
        lowestRequestedMip_ = math::Min(lowestRequestedMip_, request.mip);
    }

    const float distance =
        ShortestWrappedDistance(request.frame, previousAverageFrame_, frameCount_);
    playForwards_ = playForwards_ || distance > 0.0f;
    playBackwards_ = playBackwards_ || distance < 0.0f;
    blocking_ = blocking_ || blocking;
    ++requestsThisUpdate_;
}

void SparseVolumeTextureStreamingInstance::ComputeLowestMipLevelInBandwidthBudget(
    int64 budget) noexcept {
    if (budget < 0) {
        lowestMipInBudget_ = 0.0f;
        return;
    }

    const int32 mipCount = int32(mipStreamingSizes_.Size());
    lowestMipInBudget_ = float(mipCount - 1);
    // 위 mip부터 내려가며 예산 안에서 계속 받을 수 있는 실수 mip을 찾는다.
    int64 previousBandwidth = 0;
    for (int32 mip = mipCount - 1; mip >= 0; --mip) {
        const double size = double(mipStreamingSizes_[usize(mip)]);
        const int64 bandwidth =
            CeilToInt64(double(float(size) * math::Max(1.0f, estimatedFrameRate_)));
        if (bandwidth > budget) {
            const int64 fromPrevious = bandwidth - previousBandwidth;
            const int64 toLimit = budget - previousBandwidth;
            const float fraction = float(double(toLimit) / double(fromPrevious));
            lowestMipInBudget_ = float(mip + 1) - fraction;
            break;
        }

        lowestMipInBudget_ = float(mip);
        previousBandwidth = bandwidth;
    }
}

int64 SparseVolumeTextureStreamingInstance::RequestedBandwidth(bool zeroIfBlocking) const noexcept {
    if (zeroIfBlocking && blocking_) {
        return 0;
    }

    const int64 size = StreamingSize(lowestRequestedMip_);
    return Discretize(CeilToInt64(double(float(size) * math::Max(1.0f, estimatedFrameRate_))));
}

bool SparseVolumeTextureStreamingInstance::IsFrameInWindow(float frame) const noexcept {
    if (frame < 0.0f || frame >= float(frameCount_)) {
        return false;
    }

    const float distance = ShortestWrappedDistance(averageFrame_, frame, frameCount_);
    const float window = math::Max(SmallNumber, settings_->instanceWindowSize);
    return math::Abs(distance) <= window;
}

float SparseVolumeTextureStreamingInstance::PrefetchMipLevel(float requestedMip,
                                                             float percentage) const noexcept {
    const int64 requestedSize = StreamingSize(requestedMip);
    // UE는 int64 × float를 float로 곱한다(대역 식도 같다 — 1000 × 0.4f는 400, double이면 401).
    const int64 prefetchSize =
        Discretize(CeilToInt64(double(float(requestedSize) * UeClamp(percentage, 0.0f, 1.0f))));
    // 위 mip부터 내려가며 크기가 prefetchSize에 닿는 실수 mip을 찾는다.
    int64 previousSize = 0;
    for (int32 mip = int32(mipStreamingSizes_.Size()) - 1; mip >= 0; --mip) {
        const int64 size = int64(mipStreamingSizes_[usize(mip)]);
        if (size > prefetchSize) {
            const int64 fromPrevious = size - previousSize;
            const int64 toLimit = prefetchSize - previousSize;
            const float fraction = float(double(toLimit) / double(fromPrevious));
            return float(mip + 1) - fraction;
        }

        previousSize = size;
    }

    return 0.0f;
}

float SparseVolumeTextureStreamingInstance::ShortestWrappedDistance(float to, float from,
                                                                    int32 frameCount) noexcept {
    const float frames = float(frameCount);
    const float distance = to - from;
    // 감긴 거리는 반대 방향이다(부호를 지키려고 절댓값으로 셈한 뒤 붙인다).
    const float wrapped = math::Max(0.0f, frames - math::Abs(distance)) * math::Sign(-distance);
    return math::Abs(distance) < math::Abs(wrapped) ? distance : wrapped;
}

float SparseVolumeTextureStreamingInstance::WrappedWeightedAverage(float a, float weightA, float b,
                                                                   float weightB,
                                                                   int32 frameCount) noexcept {
    const float frames = float(frameCount);
    const float shortest = ShortestWrappedDistance(a, b, frameCount);
    const bool isWrapped = math::Abs(shortest) < math::Abs(a - b);
    float unwrappedA = a;
    float unwrappedB = b;
    if (isWrapped && shortest > 0.0f) {
        unwrappedA += frames;
    } else if (isWrapped && shortest < 0.0f) {
        unwrappedB += frames;
    }

    float result =
        (unwrappedA * weightA + unwrappedB * weightB) / math::Max(weightA + weightB, SmallNumber);
    if (result >= frames) {
        result -= frames;
    }

    return result;
}

int64 SparseVolumeTextureStreamingInstance::Discretize(int64 value) const noexcept {
    const int64 step = math::Max(int64(settings_->requestSizeGranularity), int64(1));
    return (value + step - 1) / step * step;
}

int64 SparseVolumeTextureStreamingInstance::StreamingSize(float mip) const noexcept {
    const int32 last = int32(mipStreamingSizes_.Size()) - 1;
    // [0, last]로 자른 mip은 UE의 index clamp와 같은 값을 준다(유한하지 않은 큰 값도 막는다).
    const float clamped = UeClamp(mip, 0.0f, float(last));
    const int32 lower = math::FloorToInt32(clamped);
    const int32 upper = math::Min(math::CeilToInt32(clamped), last);
    const double a = double(mipStreamingSizes_[usize(lower)]);
    const double b = double(mipStreamingSizes_[usize(upper)]);
    return int64(a + (b - a) * double(FractionalPart(clamped)));
}

// ---------------------------------------------------------------------------------------------
// GPU 기록 거리
// ---------------------------------------------------------------------------------------------

SparseVolumeTextureGpuUpdate::SparseVolumeTextureGpuUpdate(Allocator& allocator) noexcept
    : batch(allocator), pageTableWords(allocator), dispatches(allocator) {
}

void SparseVolumeTextureGpuUpdate::Reset(uint32 svtIndex, graphics::PixelFormat formatA,
                                         graphics::PixelFormat formatB) noexcept {
    index = svtIndex;
    batch.Reset(formatA, formatB);
    pageTableWords.Clear();
    dispatches.Clear();
}

Result<void> SparseVolumeTextureGpuUpdate::AddPageTableUpdates(
    uint32 frame, Span<const SparseVolumePageTableUpdate> updates) noexcept {
    for (const SparseVolumePageTableUpdate& update : updates) {
        if (dispatches.IsEmpty() || dispatches.Last().frame != frame ||
            dispatches.Last().mip != update.mip) {
            SparseVolumePageTableDispatch dispatch;
            dispatch.frame = frame;
            dispatch.mip = update.mip;
            dispatch.first = uint32(pageTableWords.Size() / 2);
            if (auto pushed = dispatches.TryPushBack(dispatch); !pushed) {
                return pushed;
            }
        }

        ++dispatches.Last().count;
        if (auto pushed = pageTableWords.TryPushBack(update.coord); !pushed) {
            return pushed;
        }

        if (auto pushed = pageTableWords.TryPushBack(update.entry); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// ---------------------------------------------------------------------------------------------
// 관리자
// ---------------------------------------------------------------------------------------------

struct SparseVolumeTextureStreaming::FrameState {
    explicit FrameState(Allocator& allocator) noexcept
        : tileSlots(allocator), streaming(allocator), resident(allocator), failed(allocator),
          residentPages(allocator), tilePending(allocator) {
    }

    // tile마다 slot 좌표(0 = 없음)·streaming(읽기를 냈거나 상주)·resident·실패·요청 칸이다.
    Array<uint32> tileSlots;
    Array<uint8> streaming;
    Array<uint8> resident;
    Array<uint8> failed;
    Array<uint8> residentPages;
    Array<uint32> tilePending;
    bool invalidated = false;
    bool failureReported = false;
};

struct SparseVolumeTextureStreaming::Entry {
    explicit Entry(Allocator& allocator) noexcept
        : tileAllocator(allocator), frames(allocator), mipStreamingSizes(allocator),
          instances(allocator) {
    }

    const RenderSparseVolumeTexture* row = nullptr;
    RenderSparseVolumeTextureStreamSource* source = nullptr;
    bool active = false;
    uint32 activation = 0;
    SparseVolumeTileAllocator tileAllocator;
    Array<FrameState> frames;
    Array<uint32> mipStreamingSizes;
    Array<UniquePtr<SparseVolumeTextureStreamingInstance>> instances;
    bool readFailureReported = false;
};

struct SparseVolumeTextureStreaming::Slot {
    explicit Slot(Allocator& allocator) noexcept : buffer(allocator) {
    }

    RenderSparseVolumeTextureStreamRead read;
    Array<uint8> buffer;
    StreamReadSignal signal;
    RenderSparseVolumeTextureStreamSource* source = nullptr;
    uint32 index = 0;
    uint32 activation = 0;
    uint32 frame = 0;
    uint32 tileOffset = 0;
    uint32 tileCount = 0;
    uint64 readOffset = 0;
    uint32 attempts = 0;
    bool blocking = false;
    // 설치할 것인가(취소·실패면 거짓 — 고리를 지날 때 건너뛴다)다.
    bool valid = false;
    // 소스의 complete를 아직 보지 못했다.
    bool inFlight = false;
};

namespace {

Result<void> StartStreamRead(RenderSparseVolumeTextureStreamSource& source,
                             RenderSparseVolumeTextureStreamRead& read, StreamReadSignal& signal,
                             bool critical, bool& inFlight) noexcept {
    signal.done.Reset();
    signal.error = ErrorCode::None;
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&signal.completed, 0u);
    read.complete = &CompleteStreamRead;
    read.owner = &signal;
    inFlight = true;
    auto started = source.Read(read, critical);
    if (!started) {
        inFlight = false;
    }

    return started;
}

} // namespace

SparseVolumeTextureStreaming::SparseVolumeTextureStreaming(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), slots_(allocator), draining_(allocator),
      requests_(allocator), activeInstances_(allocator), ranges_(allocator) {
}

SparseVolumeTextureStreaming::~SparseVolumeTextureStreaming() noexcept {
    for (UniquePtr<Slot>& slot : slots_) {
        if (slot != nullptr && slot->inFlight) {
            CancelSlot(*slot);
        }
    }

    // complete를 기다린다(완료 event — 소스가 반드시 한 번 부른다).
    for (UniquePtr<Slot>& slot : slots_) {
        if (slot != nullptr && slot->inFlight) {
            WaitStreamRead(slot->signal);
            slot->inFlight = false;
        }
    }

    for (RenderSparseVolumeTextureStreamSource* source : draining_) {
        source->OnRendererReleased();
    }

    for (UniquePtr<Entry>& entry : entries_) {
        if (entry != nullptr && entry->source != nullptr) {
            entry->source->OnRendererReleased();
        }
    }
}

void SparseVolumeTextureStreaming::SetSettings(
    const SparseVolumeTextureStreamingSettings& settings) noexcept {
    if (settings.emptyPhysicalTileTextures && !settings_.emptyPhysicalTileTextures) {
        emptyRequested_ = true;
    }

    settings_ = settings;
}

SparseVolumeTextureStreaming::Entry*
SparseVolumeTextureStreaming::FindEntry(uint32 index) const noexcept {
    return index < entries_.Size() ? entries_[index].Get() : nullptr;
}

Result<void> SparseVolumeTextureStreaming::Track(const RenderSparseVolumeTexture& row) noexcept {
    const uint32 index = row.id.slot.index;
    if (index < entries_.Size() && entries_[index] != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (index >= entries_.Size()) {
        if (auto sized = entries_.TryResize(usize(index) + 1); !sized) {
            return sized;
        }
    }

    auto made = UniquePtr<Entry>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    entry.row = &row;
    entry.source = row.streamSource;
    // mip마다 그 mip까지 받는 데 드는 프레임 최대 바이트다(UE AddInternal :678–691).
    uint32 mipCount = 1;
    for (const RenderSparseVolumeTextureFrame& frame : row.frames) {
        mipCount = math::Max(mipCount, frame.MipCount());
    }

    if (auto sized = entry.mipStreamingSizes.TryResize(mipCount); !sized) {
        return sized;
    }

    for (uint32& size : entry.mipStreamingSizes) {
        size = 0;
    }

    for (const RenderSparseVolumeTextureFrame& frame : row.frames) {
        const uint32 rootSize = frame.tileDataOffsets[frame.firstStreamingTile];
        uint32 maxTilePlusOne = 0;
        for (int32 mip = int32(frame.MipCount()) - 2; mip >= 0; --mip) {
            const uint32 first = frame.mipPageOffsets[usize(mip)];
            const uint32 last = first + frame.mipPageCounts[usize(mip)];
            for (uint32 page = first; page < last; ++page) {
                maxTilePlusOne = math::Max(maxTilePlusOne, frame.tileIndices[page] + 1);
            }

            const uint32 end = frame.tileDataOffsets[maxTilePlusOne];
            const uint32 size = end > rootSize ? end - rootSize : 0;
            entry.mipStreamingSizes[usize(mip)] =
                math::Max(entry.mipStreamingSizes[usize(mip)], size);
        }
    }

    entries_[index] = Move(made.Value());
    return Result<void>::Success();
}

void SparseVolumeTextureStreaming::Untrack(uint32 index) noexcept {
    Entry* entry = FindEntry(index);
    if (entry == nullptr) {
        return;
    }

    CancelEntrySlots(index);
    ResetResidency(*entry);
    if (entry->source != nullptr) {
        // 진행 읽기가 complete되면 ReleaseDrainedSources가 놓는다. 넣지 못하면 지금 기다린다.
        if (auto pushed = draining_.TryPushBack(entry->source); !pushed) {
            for (UniquePtr<Slot>& slot : slots_) {
                if (slot != nullptr && slot->inFlight && slot->source == entry->source) {
                    WaitStreamRead(slot->signal);
                    slot->inFlight = false;
                }
            }

            entry->source->OnRendererReleased();
        }
    }

    entries_[index] = UniquePtr<Entry>();
}

Result<void> SparseVolumeTextureStreaming::Activate(uint32 index, const IntVec3& tiles,
                                                    SparseVolumeTextureGpuUpdate& out) noexcept {
    Entry* entry = FindEntry(index);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->active) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const RenderSparseVolumeTexture& row = *entry->row;
    const auto fail = [entry](ErrorCode error) noexcept {
        entry->frames.Clear();
        return Result<void>::Failure(error);
    };
    if (auto initialized = entry->tileAllocator.Init(tiles); !initialized) {
        return fail(initialized.Error());
    }

    entry->frames.Clear();
    if (auto reserved = entry->frames.TryReserve(row.frames.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const RenderSparseVolumeTextureFrame& frame : row.frames) {
        FrameState state(*allocator_);
        const usize tileCount = frame.TileCount();
        const usize pageCount = frame.pageCoords.Size();
        if (!state.tileSlots.TryResize(tileCount) || !state.streaming.TryResize(tileCount) ||
            !state.resident.TryResize(tileCount) || !state.failed.TryResize(tileCount) ||
            !state.tilePending.TryResize(tileCount) || !state.residentPages.TryResize(pageCount)) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (usize tile = 0; tile < tileCount; ++tile) {
            state.tileSlots[tile] = 0;
            state.streaming[tile] = 0;
            state.resident[tile] = 0;
            state.failed[tile] = 0;
            state.tilePending[tile] = NoPending;
        }

        for (uint8& page : state.residentPages) {
            page = 0;
        }

        (void)entry->frames.TryPushBack(Move(state));
    }

    out.Reset(index, row.formatA, row.formatB);
    if (auto added = out.batch.AddNullTile(0); !added) {
        return fail(added.Error());
    }

    // 잠근 할당: 프레임 순 root tile, AllMips면 그 뒤 프레임 순·tile 순(SVT2 배치와 같다).
    const bool allMips = row.residency == RenderSparseVolumeTextureResidency::AllMips;
    const auto lock = [&](uint32 frameIndex, uint32 tile) noexcept -> Result<void> {
        const RenderSparseVolumeTextureFrame& frame = row.frames[frameIndex];
        FrameState& state = entry->frames[frameIndex];
        SparseVolumeTileAllocator::Allocation previous;
        const uint32 coord =
            entry->tileAllocator.Allocate(update_, 0, frameIndex, tile, 0, true, previous);
        if (coord == SparseVolumeTileAllocator::NoSlot) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        state.tileSlots[tile] = coord;
        state.streaming[tile] = 1;
        state.resident[tile] = 1;
        return out.batch.AddTile(coord, row.FrameView(frameIndex), frame.rootData.View(),
                                 frame.streamable.View(), tile);
    };
    for (uint32 frame = 0; frame < row.frames.Size(); ++frame) {
        if (row.frames[frame].HasRoot()) {
            if (auto locked = lock(frame, 0); !locked) {
                return fail(locked.Error());
            }
        }
    }

    if (allMips) {
        for (uint32 frame = 0; frame < row.frames.Size(); ++frame) {
            const RenderSparseVolumeTextureFrame& data = row.frames[frame];
            for (uint32 tile = data.firstStreamingTile; tile < data.TileCount(); ++tile) {
                if (auto locked = lock(frame, tile); !locked) {
                    return fail(locked.Error());
                }
            }
        }
    }

    Array<SparseVolumePageTableUpdate> updates(*allocator_);
    for (uint32 frame = 0; frame < row.frames.Size(); ++frame) {
        FrameState& state = entry->frames[frame];
        if (auto built = BuildSparseVolumePageTableUpdates(
                row.FrameView(frame), state.resident.View(), state.tileSlots.View(),
                state.residentPages, updates);
            !built) {
            return fail(built.Error());
        }

        if (auto added = out.AddPageTableUpdates(frame, updates.View()); !added) {
            return fail(added.Error());
        }
    }

    if (auto finished = out.batch.Finish(); !finished) {
        return fail(finished.Error());
    }

    entry->active = true;
    entry->activation = nextActivation_++;
    return Result<void>::Success();
}

void SparseVolumeTextureStreaming::Deactivate(uint32 index, uint64 revision) noexcept {
    Entry* entry = FindEntry(index);
    if (entry == nullptr || entry->row->revision != revision) {
        return;
    }

    CancelEntrySlots(index);
    ResetResidency(*entry);
}

bool SparseVolumeTextureStreaming::IsActive(uint32 index) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr && entry->active;
}

void SparseVolumeTextureStreaming::CancelSlot(Slot& slot) noexcept {
    slot.valid = false;
    if (slot.inFlight && slot.source != nullptr) {
        slot.source->Cancel(slot.read);
    }
}

void SparseVolumeTextureStreaming::CancelEntrySlots(uint32 index) noexcept {
    for (UniquePtr<Slot>& slot : slots_) {
        if (slot != nullptr && slot->valid && slot->index == index) {
            CancelSlot(*slot);
        }
    }
}

void SparseVolumeTextureStreaming::ResetResidency(Entry& entry) noexcept {
    // 합친 요청과 활성 instance 목록에서 이 SVT를 뺀다(instance를 지우기 전에).
    for (usize request = requests_.Size(); request-- > 0;) {
        if (requests_[request].index == entry.row->id.slot.index) {
            (void)requests_.TryRemoveAt(request);
        }
    }

    for (usize active = activeInstances_.Size(); active-- > 0;) {
        for (const UniquePtr<SparseVolumeTextureStreamingInstance>& instance : entry.instances) {
            if (activeInstances_[active] == instance.Get()) {
                (void)activeInstances_.TryRemoveAt(active);
                break;
            }
        }
    }

    entry.instances.Clear();
    entry.frames.Clear();
    entry.active = false;
}

void SparseVolumeTextureStreaming::Request(
    const RenderSparseVolumeTextureRequest& request) noexcept {
    if (request.id.IsNull()) {
        return;
    }

    Entry* entry = FindEntry(request.id.slot.index);
    if (entry == nullptr || !(entry->row->id == request.id) ||
        entry->row->residency == RenderSparseVolumeTextureResidency::AllMips) {
        return;
    }

    if (!math::IsFinite(request.frame) || !math::IsFinite(request.mip) ||
        !math::IsFinite(request.frameRate) || !math::IsFinite(request.time)) {
        if (!invalidRequestReported_) {
            invalidRequestReported_ = true;
            Log::Warning(LogRenderer,
                         "Sparse volume texture streaming request for texture "
                         "{Index}:{Generation} has a non-finite value; it is ignored (reported "
                         "once)",
                         request.id.slot.index, request.id.slot.generation);
        }

        return;
    }

    const RenderSparseVolumeTexture& row = *entry->row;
    const int32 frameCount = int32(row.frames.Size());
    if (request.frame < 0.0f || request.frame >= float(frameCount)) {
        return;
    }

    const int32 frameIndex = math::FloorToInt32(request.frame);
    const bool blocking = (request.flags & RenderSparseVolumeTextureRequestBlocking) != 0;
    SparseVolumeTextureStreamingInstanceRequest instanceRequest;
    instanceRequest.update = update_;
    instanceRequest.time = request.time;
    instanceRequest.frameRate = request.frameRate;
    instanceRequest.frame = request.frame;
    instanceRequest.mip = UeClamp(request.mip, 0.0f, float(entry->mipStreamingSizes.Size() - 1));
    instanceRequest.flags = request.flags;

    // 같은 열쇠·창 안의 instance를 찾고 없으면 만든다(UE GetAndUpdateStreamingInstance).
    SparseVolumeTextureStreamingInstance* instance = nullptr;
    for (UniquePtr<SparseVolumeTextureStreamingInstance>& candidate : entry->instances) {
        if (candidate->IsFrameInWindow(request.frame) && candidate->Key() == request.instanceKey) {
            instance = candidate.Get();
            instance->AddRequest(instanceRequest);
            break;
        }
    }

    if (instance == nullptr) {
        auto made = UniquePtr<SparseVolumeTextureStreamingInstance>::TryMake(
            *allocator_, request.instanceKey, frameCount, entry->mipStreamingSizes.View(),
            settings_, instanceRequest);
        if (!made || !entry->instances.TryPushBack(Move(made.Value()))) {
            Log::Error(LogRenderer,
                       "Sparse volume texture streaming request for texture {Index}:{Generation} "
                       "was dropped: out of memory",
                       request.id.slot.index, request.id.slot.generation);
            return;
        }

        instance = entry->instances.Last().Get();
    }

    // 미리 받기(UE Request :303–337): blocking이면 없다.
    const int32 prefetchFrames = math::Clamp(row.prefetchFrameCount, 0, frameCount);
    const int32 magnitude = !blocking ? prefetchFrames : 0;
    const int32 lowerOffset = instance->IsPlayingBackwards() ? -magnitude : 0;
    const int32 upperOffset = instance->IsPlayingForwards() ? magnitude : 0;
    const float stepSize = UeClamp(row.prefetchPercentageStepSize / 100.0f, 0.0f, 1.0f);
    const float bias = UeClamp(row.prefetchPercentageBias / 100.0f, -1.0f, 1.0f);
    for (int32 offset = lowerOffset; offset <= upperOffset; ++offset) {
        const uint32 frame = uint32((frameIndex + offset + frameCount) % frameCount);
        const int32 distance = offset < 0 ? -offset : offset;
        const float percentage =
            UeClamp((1.0f - float(distance) * stepSize) + (offset != 0 ? bias : 0.0f), 0.0f, 1.0f);
        const float mip = instance->PrefetchMipLevel(instanceRequest.mip, percentage);
        const int32 mipIndex = math::FloorToInt32(mip);
        const float lowestFraction = 1.0f - FractionalPart(mip);
        const uint8 priority =
            blocking ? BlockingPriority : uint8(math::Max(0, magnitude - distance));
        const uint16 mask = mipIndex < 16 ? uint16(0xFFFFu << uint32(mipIndex)) : uint16(0);

        // (SVT, 프레임)마다 합친다(UE AddRequest).
        MergedRequest* merged = nullptr;
        for (MergedRequest& existing : requests_) {
            if (existing.index == request.id.slot.index && existing.frame == frame) {
                merged = &existing;
                break;
            }
        }

        if (merged != nullptr) {
            const uint32 existingLowest = LowestSetBit(merged->mipMask);
            const uint32 incomingLowest = LowestSetBit(mask);
            merged->mipMask = uint16(merged->mipMask | mask);
            if (incomingLowest == existingLowest) {
                merged->lowestMipFraction = math::Max(merged->lowestMipFraction, lowestFraction);
            } else if (incomingLowest < existingLowest) {
                merged->lowestMipFraction = lowestFraction;
            }

            for (int32 level = mipIndex; level < 16; ++level) {
                merged->priorities[level] = math::Max(merged->priorities[level], priority);
            }

            continue;
        }

        MergedRequest added;
        added.index = request.id.slot.index;
        added.frame = frame;
        added.instance = instance;
        added.mipMask = mask;
        added.lowestMipFraction = lowestFraction;
        for (int32 level = mipIndex; level < 16; ++level) {
            added.priorities[level] = priority;
        }

        if (auto pushed = requests_.TryPushBack(added); !pushed) {
            Log::Error(LogRenderer,
                       "Sparse volume texture streaming request for texture {Index}:{Generation} "
                       "was dropped: out of memory",
                       request.id.slot.index, request.id.slot.generation);
            return;
        }
    }

    bool listed = false;
    for (SparseVolumeTextureStreamingInstance* active : activeInstances_) {
        listed = listed || active == instance;
    }

    if (!listed) {
        (void)activeInstances_.TryPushBack(instance);
    }
}

void SparseVolumeTextureStreaming::EmptyPhysicalTileTextures() noexcept {
    emptyRequested_ = true;
}

Result<void> SparseVolumeTextureStreaming::EnsureRing() noexcept {
    const uint32 desired = math::Max(settings_.maxPendingRequests, 1u);
    if (slots_.Size() == desired || pendingCount_ != 0) {
        return Result<void>::Success();
    }

    // 고리가 비었으면 진행 읽기도 없다(진행 읽기는 늘 고리 안에 있다).
    slots_.Clear();
    if (auto sized = slots_.TryResize(desired); !sized) {
        return sized;
    }

    nextSlot_ = 0;
    return Result<void>::Success();
}

void SparseVolumeTextureStreaming::ObserveCompletions() noexcept {
    for (UniquePtr<Slot>& slot : slots_) {
        if (slot == nullptr || !slot->inFlight) {
            continue;
        }

        if (IsStreamReadComplete(slot->signal)) {
            slot->inFlight = false;
        }
    }
}

void SparseVolumeTextureStreaming::ReleaseDrainedSources() noexcept {
    for (usize index = draining_.Size(); index-- > 0;) {
        RenderSparseVolumeTextureStreamSource* source = draining_[index];
        bool busy = false;
        for (const UniquePtr<Slot>& slot : slots_) {
            busy = busy || (slot != nullptr && slot->inFlight && slot->source == source);
        }

        if (!busy) {
            source->OnRendererReleased();
            (void)draining_.TryRemoveAt(index);
        }
    }
}

void SparseVolumeTextureStreaming::CleanupInstances() noexcept {
    const uint32 threshold = uint32(math::Max(1, settings_.instanceCleanupThreshold));
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry == nullptr) {
            continue;
        }

        for (usize instance = entry->instances.Size(); instance-- > 0;) {
            if (update_ - entry->instances[instance]->Update() > threshold) {
                (void)entry->instances.TryRemoveAt(instance);
            }
        }
    }
}

void SparseVolumeTextureStreaming::EmptyTiles() noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry == nullptr || !entry->active ||
            entry->row->residency == RenderSparseVolumeTextureResidency::AllMips) {
            continue;
        }

        for (uint32 frame = 0; frame < entry->frames.Size(); ++frame) {
            FrameState& state = entry->frames[frame];
            const uint32 first = entry->row->frames[frame].HasRoot() ? 1u : 0u;
            for (uint32 tile = first; tile < state.streaming.Size(); ++tile) {
                if (state.streaming[tile] != 0) {
                    entry->tileAllocator.Free(state.tileSlots[tile]);
                    state.tileSlots[tile] = 0;
                    state.streaming[tile] = 0;
                    state.resident[tile] = 0;
                }

                state.tilePending[tile] = NoPending;
            }

            state.invalidated = true;
        }
    }

    for (UniquePtr<Slot>& slot : slots_) {
        if (slot != nullptr && slot->valid) {
            CancelSlot(*slot);
        }
    }
}

void SparseVolumeTextureStreaming::ComputeBandwidthLimit() noexcept {
    int64 total = 0;
    for (SparseVolumeTextureStreamingInstance* instance : activeInstances_) {
        total += instance->RequestedBandwidth(true);
        instance->ComputeLowestMipLevelInBandwidthBudget(-1);
    }

    const int64 available = int64(math::Max(settings_.bandwidthLimitMiB, 1)) * 1024LL * 1024LL;
    if (settings_.bandwidthLimitMiB > 0 && total > available) {
        const double factor = double(available) / double(total);
        for (SparseVolumeTextureStreamingInstance* instance : activeInstances_) {
            const int64 requested = instance->RequestedBandwidth(true);
            instance->ComputeLowestMipLevelInBandwidthBudget(
                CeilToInt64(double(requested) * factor));
        }
    }

    activeInstances_.Clear();
}

Result<void> SparseVolumeTextureStreaming::FilterRequests() noexcept {
    ranges_.Clear();
    // UE TMap 순회 순서는 정해지지 않는다: (SVT, 프레임) 순으로 훑는다(48.9절 7).
    requests_.Sort([](const MergedRequest& a, const MergedRequest& b) noexcept {
        return a.index != b.index ? a.index < b.index : a.frame < b.frame;
    });
    const uint32 targetRequestSize =
        settings_.requestSizeKiB <= 0
            ? NumericLimits<uint32>::Max()
            : uint32(math::Clamp(settings_.requestSizeKiB, 1,
                                 int32(NumericLimits<uint32>::Max() / 1024u))) *
                  1024u;
    Array<uint8> requested(*allocator_);
    Array<uint8> inPriority(*allocator_);
    for (const MergedRequest& request : requests_) {
        Entry* entry = FindEntry(request.index);
        if (entry == nullptr || !entry->active || entry->source == nullptr ||
            request.frame >= entry->frames.Size() || request.mipMask == 0) {
            continue;
        }

        const RenderSparseVolumeTextureFrame& frame = entry->row->frames[request.frame];
        FrameState& state = entry->frames[request.frame];
        const int32 mipCount = int32(frame.MipCount());
        const int32 firstStreamingMip = mipCount - 2;
        const int32 lowestRequestedMip = int32(LowestSetBit(request.mipMask));
        const float lowestRequestedMipF =
            float(lowestRequestedMip) + (1.0f - UeClamp(request.lowestMipFraction, 0.0f, 1.0f));
        const float budgetMip = request.instance != nullptr
                                    ? request.instance->LowestMipLevelInBandwidthBudget()
                                    : 0.0f;
        const float lowestAllowedMipF =
            UeClamp(budgetMip, lowestRequestedMipF, float(mipCount) - 1.0f);
        const int32 lowestAllowedMip = math::FloorToInt32(lowestAllowedMipF);
        const usize tileCount = state.streaming.Size();
        requested.Clear();
        inPriority.Clear();
        if (!requested.TryAppend(state.streaming.View()) || !inPriority.TryResize(tileCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint8& bit : inPriority) {
            bit = 0;
        }

        // inPriority의 연속 bit마다 범위를 만든다(UE MakeTileRanges).
        const auto makeRanges = [&](uint8 priority) noexcept -> Result<void> {
            bool reset = true;
            uint32 tileOffset = 0;
            uint32 count = 0;
            for (uint32 tile = 0; tile < tileCount; ++tile) {
                if (inPriority[tile] == 0) {
                    continue;
                }

                if (reset) {
                    tileOffset = tile;
                    count = 0;
                    reset = false;
                }

                ++count;
                const bool lastTile = tile + 1 >= tileCount;
                const bool nextSet = !lastTile && inPriority[tile + 1] != 0;
                bool reachedTarget = false;
                if (nextSet) {
                    const uint32 size =
                        frame.tileDataOffsets[tile + 2] - frame.tileDataOffsets[tileOffset];
                    reachedTarget = size >= targetRequestSize;
                }

                if (lastTile || !nextSet || reachedTarget) {
                    TileRange range;
                    range.index = request.index;
                    range.frame = request.frame;
                    range.tileOffset = tileOffset;
                    range.tileCount = count;
                    range.priority = priority;
                    if (auto pushed = ranges_.TryPushBack(range); !pushed) {
                        return pushed;
                    }

                    reset = true;
                }
            }

            return Result<void>::Success();
        };

        uint32 previousPriority = NumericLimits<uint32>::Max();
        for (int32 mip = firstStreamingMip; mip >= lowestRequestedMip; --mip) {
            if ((request.mipMask & (1u << uint32(mip))) == 0) {
                continue;
            }

            const uint8 priority = request.priorities[mip];
            const bool blocking = priority == BlockingPriority;
            if (mip < lowestAllowedMip && !blocking) {
                continue;
            }

            if (priority != previousPriority) {
                if (auto made = makeRanges(uint8(previousPriority)); !made) {
                    return made;
                }

                for (uint8& bit : inPriority) {
                    bit = 0;
                }
            }

            previousPriority = priority;
            const auto fractionalCount = [](uint32 count, float fractionalMip) noexcept {
                const float fraction = 1.0f - FractionalPart(fractionalMip);
                return math::Min(uint32(math::CeilToInt32(float(count) * fraction)), count);
            };
            const uint32 pageFirst = frame.mipPageOffsets[usize(mip)];
            uint32 pageCount = frame.mipPageCounts[usize(mip)];
            if (mip == lowestRequestedMip) {
                pageCount = fractionalCount(frame.mipPageCounts[usize(mip)], lowestRequestedMipF);
            }

            // 허용 mip의 소수 제한은 blocking이 아닐 때만이다.
            if (mip == lowestAllowedMip && !blocking) {
                const float fractionalMip = mip == lowestRequestedMip
                                                ? math::Max(lowestRequestedMipF, lowestAllowedMipF)
                                                : lowestAllowedMipF;
                pageCount = fractionalCount(frame.mipPageCounts[usize(mip)], fractionalMip);
            }

            for (uint32 page = pageFirst; page < pageFirst + pageCount; ++page) {
                const uint32 tile = frame.tileIndices[page];
                // 손상으로 실패한 tile은 다시 요청하지 않는다(48.9절 7 5).
                if (requested[tile] == 0 && state.failed[tile] == 0) {
                    requested[tile] = 1;
                    inPriority[tile] = 1;
                }

                if (state.streaming[tile] != 0) {
                    entry->tileAllocator.UpdateUsage(update_, state.tileSlots[tile],
                                                     uint32(tileCount) - tile);
                }
            }
        }

        if (auto made = makeRanges(uint8(previousPriority)); !made) {
            return made;
        }
    }

    requests_.Clear();
    ranges_.Sort([](const TileRange& a, const TileRange& b) noexcept {
        if (a.priority != b.priority) {
            return a.priority > b.priority;
        }

        if (a.tileOffset != b.tileOffset) {
            return a.tileOffset < b.tileOffset;
        }

        return a.index != b.index ? a.index < b.index : a.frame < b.frame;
    });
    const uint32 available = uint32(slots_.Size()) - pendingCount_;
    if (ranges_.Size() > available) {
        (void)ranges_.TryResize(available);
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeTextureStreaming::IssueRequests() noexcept {
    Array<Slot*> blockingSlots(*allocator_);
    for (TileRange& range : ranges_) {
        Entry* entry = FindEntry(range.index);
        if (entry == nullptr || !entry->active) {
            continue;
        }

        const RenderSparseVolumeTextureFrame& frame = entry->row->frames[range.frame];
        FrameState& state = entry->frames[range.frame];
        const uint32 tileCount = uint32(state.tileSlots.Size());
        uint32 allocatedCount = 0;
        for (uint32 offset = 0; offset < range.tileCount; ++offset) {
            const uint32 tile = range.tileOffset + offset;
            SparseVolumeTileAllocator::Allocation previous;
            const uint32 coord = entry->tileAllocator.Allocate(update_, 0, range.frame, tile,
                                                               tileCount - tile, false, previous);
            if (coord == SparseVolumeTileAllocator::NoSlot) {
                break;
            }

            ++allocatedCount;
            state.tileSlots[tile] = coord;
            if (!previous.allocated) {
                continue;
            }

            // 앞 tile을 쫓아낸다: 상주를 끄고, 그 읽기 범위에 streaming tile이 남지 않으면 읽기를
            // 취소한다.
            FrameState& other = entry->frames[previous.frame];
            other.streaming[previous.tile] = 0;
            other.resident[previous.tile] = 0;
            other.tileSlots[previous.tile] = 0;
            const uint32 pending = other.tilePending[previous.tile];
            if (pending != NoPending) {
                Slot& slot = *slots_[pending];
                bool anyStreaming = false;
                for (uint32 t = slot.tileOffset; t < slot.tileOffset + slot.tileCount; ++t) {
                    anyStreaming = anyStreaming || other.streaming[t] != 0;
                }

                if (slot.valid && !anyStreaming) {
                    CancelSlot(slot);
                }

                other.tilePending[previous.tile] = NoPending;
            }

            other.invalidated = true;
        }

        range.tileCount = allocatedCount;
        if (allocatedCount == 0) {
            continue;
        }

        const auto freeTiles = [&]() noexcept {
            for (uint32 tile = range.tileOffset; tile < range.tileOffset + range.tileCount;
                 ++tile) {
                entry->tileAllocator.Free(state.tileSlots[tile]);
                state.tileSlots[tile] = 0;
            }
        };
        if (pendingCount_ >= slots_.Size()) {
            freeTiles();
            break;
        }

        const uint32 slotIndex = nextSlot_;
        nextSlot_ = (nextSlot_ + 1) % uint32(slots_.Size());
        ++pendingCount_;
        if (slots_[slotIndex] == nullptr) {
            auto made = UniquePtr<Slot>::TryMake(*allocator_, *allocator_);
            if (!made) {
                // 빈 칸으로 고리를 지나가게 둔다.
                --pendingCount_;
                nextSlot_ = slotIndex;
                freeTiles();
                return Result<void>::Failure(made.Error());
            }

            slots_[slotIndex] = Move(made.Value());
        }

        Slot& slot = *slots_[slotIndex];
        const uint32 rootSize = frame.tileDataOffsets[frame.firstStreamingTile];
        const uint32 first = frame.tileDataOffsets[range.tileOffset];
        const uint32 size = frame.tileDataOffsets[range.tileOffset + range.tileCount] - first;
        slot.source = entry->source;
        slot.index = range.index;
        slot.activation = entry->activation;
        slot.frame = range.frame;
        slot.tileOffset = range.tileOffset;
        slot.tileCount = range.tileCount;
        slot.readOffset = uint64(first - rootSize);
        slot.attempts = 1;
        slot.blocking = settings_.forceBlockingRequests || range.priority == BlockingPriority;
        slot.valid = true;
        if (auto sized = slot.buffer.TryResize(size); !sized) {
            slot.valid = false;
            freeTiles();
            return sized;
        }

        slot.read.frame = range.frame;
        slot.read.offset = slot.readOffset;
        slot.read.destination = slot.buffer.View();
        slot.read.sourceState = nullptr;
        if (auto started = StartStreamRead(*entry->source, slot.read, slot.signal, slot.blocking,
                                           slot.inFlight);
            !started) {
            if (!entry->readFailureReported) {
                entry->readFailureReported = true;
                Log::Warning(LogRenderer,
                             "Sparse volume texture {Index}:{Generation} streaming read could not "
                             "start: {Error} (reported once per texture)",
                             entry->row->id.slot.index, entry->row->id.slot.generation,
                             ErrorCodeName(started.Error()));
            }

            slot.valid = false;
            freeTiles();
            continue;
        }

        for (uint32 tile = range.tileOffset; tile < range.tileOffset + range.tileCount; ++tile) {
            state.tilePending[tile] = slotIndex;
            state.streaming[tile] = 1;
        }

        if (slot.blocking) {
            (void)blockingSlots.TryPushBack(&slot);
        }
    }

    // blocking 읽기는 이 갱신 안에서 끝을 기다린다(완료 event).
    for (Slot* slot : blockingSlots) {
        if (slot->inFlight) {
            WaitStreamRead(slot->signal);
        }
    }

    return Result<void>::Success();
}

SparseVolumeTextureStreaming::Entry*
SparseVolumeTextureStreaming::ReleaseRange(Slot& slot, bool failed) noexcept {
    slot.valid = false;
    Entry* entry = FindEntry(slot.index);
    if (entry == nullptr || !entry->active || entry->activation != slot.activation) {
        return nullptr;
    }

    // 아직 이 읽기를 기다리는 tile만 놓는다(쫓겨난 tile은 이미 놓였다).
    FrameState& state = entry->frames[slot.frame];
    for (uint32 tile = slot.tileOffset; tile < slot.tileOffset + slot.tileCount; ++tile) {
        const uint32 pending = state.tilePending[tile];
        if (pending == NoPending || slots_[pending].Get() != &slot) {
            continue;
        }

        state.tilePending[tile] = NoPending;
        if (state.streaming[tile] != 0) {
            entry->tileAllocator.Free(state.tileSlots[tile]);
            state.tileSlots[tile] = 0;
            state.streaming[tile] = 0;
            state.failed[tile] = failed ? 1 : 0;
        }
    }

    return entry;
}

void SparseVolumeTextureStreaming::FailRange(Slot& slot) noexcept {
    Entry* entry = ReleaseRange(slot, true);
    if (entry == nullptr) {
        return;
    }

    FrameState& state = entry->frames[slot.frame];
    if (!state.failureReported) {
        state.failureReported = true;
        Log::Warning(LogRenderer,
                     "Sparse volume texture {Index}:{Generation} frame {Frame} tiles {First}.."
                     "{Last} could not be streamed: {Error}; they stay at the parent mip "
                     "(reported once per frame)",
                     entry->row->id.slot.index, entry->row->id.slot.generation, slot.frame,
                     slot.tileOffset, slot.tileOffset + slot.tileCount - 1,
                     ErrorCodeName(slot.signal.error));
    }
}

uint32 SparseVolumeTextureStreaming::DetermineReadyRequests() noexcept {
    const uint32 size = uint32(slots_.Size());
    if (size == 0) {
        return 0;
    }

    const uint32 start = (nextSlot_ + size - pendingCount_) % size;
    uint32 ready = 0;
    for (uint32 offset = 0; offset < pendingCount_; ++offset) {
        Slot& slot = *slots_[(start + offset) % size];
        if (slot.inFlight) {
            break;
        }

        if (!slot.valid) {
            ++ready;
            continue;
        }

        Entry* entry = FindEntry(slot.index);
        if (entry == nullptr || !entry->active || entry->activation != slot.activation) {
            slot.valid = false;
            ++ready;
            continue;
        }

        const ErrorCode error = slot.signal.error;
        if (error == ErrorCode::None) {
            ++ready;
            continue;
        }

        // 손상은 다시 읽어도 같다. 그 밖 IO 오류는 같은 칸으로 다시 읽는다(UE와 같다 — 횟수 상한은
        // Rocks, 48.9절 7 5).
        if (error == ErrorCode::CorruptData || slot.attempts >= MaxReadAttempts) {
            FailRange(slot);
            ++ready;
            continue;
        }

        ++slot.attempts;
        Log::Warning(LogRenderer,
                     "Sparse volume texture {Index}:{Generation} frame {Frame} streaming read "
                     "failed ({Error}); retrying",
                     entry->row->id.slot.index, entry->row->id.slot.generation, slot.frame,
                     ErrorCodeName(error));
        if (auto restarted =
                StartStreamRead(*slot.source, slot.read, slot.signal, slot.blocking, slot.inFlight);
            !restarted) {
            slot.signal.error = restarted.Error();
            FailRange(slot);
            ++ready;
            continue;
        }

        break;
    }

    return ready;
}

Result<SparseVolumeTextureGpuUpdate*> SparseVolumeTextureStreaming::UpdateFor(
    uint32 index, Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept {
    for (UniquePtr<SparseVolumeTextureGpuUpdate>& update : out) {
        if (update->index == index) {
            return Result<SparseVolumeTextureGpuUpdate*>::Success(update.Get());
        }
    }

    auto made = UniquePtr<SparseVolumeTextureGpuUpdate>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<SparseVolumeTextureGpuUpdate*>::Failure(made.Error());
    }

    const Entry& entry = *FindEntry(index);
    made.Value()->Reset(index, entry.row->formatA, entry.row->formatB);
    if (auto pushed = out.TryPushBack(Move(made.Value())); !pushed) {
        return Result<SparseVolumeTextureGpuUpdate*>::Failure(pushed.Error());
    }

    return Result<SparseVolumeTextureGpuUpdate*>::Success(out.Last().Get());
}

Result<void> SparseVolumeTextureStreaming::InstallReadyRequests(
    uint32 readyCount, Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept {
    const uint32 size = uint32(slots_.Size());
    if (size == 0 || readyCount == 0) {
        return Result<void>::Success();
    }

    const uint32 start = (nextSlot_ + size - pendingCount_) % size;
    Result<void> result = Result<void>::Success();
    for (uint32 offset = 0; offset < readyCount; ++offset) {
        const uint32 slotIndex = (start + offset) % size;
        Slot& slot = *slots_[slotIndex];
        Entry* entry = slot.valid ? FindEntry(slot.index) : nullptr;
        if (entry != nullptr && result) {
            FrameState& state = entry->frames[slot.frame];
            const graphics::SparseVolumeTextureFrameView view = entry->row->FrameView(slot.frame);
            auto update = UpdateFor(slot.index, out);
            if (!update) {
                result = Result<void>::Failure(update.Error());
            }

            for (uint32 tile = slot.tileOffset; result && tile < slot.tileOffset + slot.tileCount;
                 ++tile) {
                // 이 읽기를 기다리는 tile만 설치한다(설치 전에 쫓겨난 tile은 놓였다).
                if (state.tilePending[tile] != slotIndex || state.streaming[tile] == 0) {
                    continue;
                }

                auto added = update.Value()->batch.AddTileAt(state.tileSlots[tile], view, tile,
                                                             slot.buffer.View(), slot.readOffset);
                if (!added && added.Error() != ErrorCode::CorruptData) {
                    result = Move(added);
                    break;
                }

                state.tilePending[tile] = NoPending;
                if (!added) {
                    // 읽은 바이트가 tile 크기와 맞지 않는다: 그 tile을 실패로 둔다.
                    entry->tileAllocator.Free(state.tileSlots[tile]);
                    state.tileSlots[tile] = 0;
                    state.streaming[tile] = 0;
                    state.failed[tile] = 1;
                    continue;
                }

                state.resident[tile] = 1;
                state.invalidated = true;
            }
        }

        // 할당 실패로 설치하지 못한 tile은 놓는다(다음 요청이 다시 낸다).
        if (entry != nullptr && !result) {
            (void)ReleaseRange(slot, false);
        }

        slot.valid = false;
        slot.buffer.Clear();
    }

    pendingCount_ -= readyCount;
    return result;
}

Result<void> SparseVolumeTextureStreaming::PatchPageTables(
    Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept {
    Array<SparseVolumePageTableUpdate> updates(*allocator_);
    for (uint32 index = 0; index < entries_.Size(); ++index) {
        Entry* entry = entries_[index].Get();
        if (entry == nullptr || !entry->active) {
            continue;
        }

        for (uint32 frame = 0; frame < entry->frames.Size(); ++frame) {
            FrameState& state = entry->frames[frame];
            if (!state.invalidated) {
                continue;
            }

            if (auto built = BuildSparseVolumePageTableUpdates(
                    entry->row->FrameView(frame), state.resident.View(), state.tileSlots.View(),
                    state.residentPages, updates);
                !built) {
                return built;
            }

            state.invalidated = false;
            if (updates.IsEmpty()) {
                continue;
            }

            auto update = UpdateFor(index, out);
            if (!update) {
                return Result<void>::Failure(update.Error());
            }

            if (auto added = update.Value()->AddPageTableUpdates(frame, updates.View()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void>
SparseVolumeTextureStreaming::Update(Array<UniquePtr<SparseVolumeTextureGpuUpdate>>& out) noexcept {
    out.Clear();
    if (auto ring = EnsureRing(); !ring) {
        return ring;
    }

    ObserveCompletions();
    ReleaseDrainedSources();
    CleanupInstances();
    if (emptyRequested_) {
        emptyRequested_ = false;
        EmptyTiles();
    }

    ComputeBandwidthLimit();
    Result<void> result = FilterRequests();
    if (result) {
        result = IssueRequests();
    }

    ObserveCompletions();
    const uint32 ready = DetermineReadyRequests();
    if (auto installed = InstallReadyRequests(ready, out); !installed && result) {
        result = Move(installed);
    }

    if (auto patched = PatchPageTables(out); !patched && result) {
        result = Move(patched);
    }

    for (UniquePtr<SparseVolumeTextureGpuUpdate>& update : out) {
        if (auto finished = update->batch.Finish(); !finished && result) {
            result = Move(finished);
        }
    }

    ++update_;
    return result;
}

uint32 SparseVolumeTextureStreaming::TileSlot(uint32 index, uint32 frame,
                                              uint32 tile) const noexcept {
    const Entry* entry = FindEntry(index);
    if (entry == nullptr || frame >= entry->frames.Size() ||
        tile >= entry->frames[frame].tileSlots.Size()) {
        return 0;
    }

    return entry->frames[frame].tileSlots[tile];
}

bool SparseVolumeTextureStreaming::IsTileStreaming(uint32 index, uint32 frame,
                                                   uint32 tile) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr && frame < entry->frames.Size() &&
           tile < entry->frames[frame].streaming.Size() &&
           entry->frames[frame].streaming[tile] != 0;
}

bool SparseVolumeTextureStreaming::IsTileResident(uint32 index, uint32 frame,
                                                  uint32 tile) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr && frame < entry->frames.Size() &&
           tile < entry->frames[frame].resident.Size() && entry->frames[frame].resident[tile] != 0;
}

bool SparseVolumeTextureStreaming::IsTileFailed(uint32 index, uint32 frame,
                                                uint32 tile) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr && frame < entry->frames.Size() &&
           tile < entry->frames[frame].failed.Size() && entry->frames[frame].failed[tile] != 0;
}

uint32 SparseVolumeTextureStreaming::InstanceCount(uint32 index) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr ? uint32(entry->instances.Size()) : 0;
}

const SparseVolumeTextureStreamingInstance*
SparseVolumeTextureStreaming::InstanceAt(uint32 index, uint32 instance) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr && instance < entry->instances.Size() ? entry->instances[instance].Get()
                                                                  : nullptr;
}

Span<const uint32> SparseVolumeTextureStreaming::MipStreamingSizes(uint32 index) const noexcept {
    const Entry* entry = FindEntry(index);
    return entry != nullptr ? entry->mipStreamingSizes.View() : Span<const uint32>();
}

} // namespace rocks::render
