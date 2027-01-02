#include "D3D12ResourceHeaps.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/GraphicsLog.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <Platform/Clock.h>

namespace rocks::graphics::d3d12 {

namespace {

constexpr uint64 MiB = 1ull << 20;

constexpr GpuPagePool::Desc SmallTexturePages = {4 * MiB, D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT,
                                                 4 * MiB};
constexpr GpuPagePool::Desc TexturePages = {64 * MiB, D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
                                            64 * MiB};
constexpr GpuPagePool::Desc BufferPages = {32 * MiB, D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
                                           16 * MiB};

const GpuPagePool::Desc& PagesOf(ResourceHeapKind kind) noexcept {
    switch (kind) {
    case ResourceHeapKind::SmallTextures:
        return SmallTexturePages;
    case ResourceHeapKind::Textures:
        return TexturePages;
    default:
        return BufferPages;
    }
}

constexpr double NanosecondsPerMillisecond = 1.0e6;

const char* NameOf(ResourceHeapKind kind) noexcept {
    switch (kind) {
    case ResourceHeapKind::SmallTextures:
        return "small textures";
    case ResourceHeapKind::Textures:
        return "textures";
    case ResourceHeapKind::Buffers:
        return "buffers";
    default:
        return "acceleration structures";
    }
}

// 4 KiB 타일 하나의 texel 크기다(UE D3D12Util.h Get4KTileShape와 같은 표준 타일 모양).
struct TileShape {
    uint32 width = 0;
    uint32 height = 0;
    uint32 depth = 1;
};

TileShape FlatTile(const PixelFormatInfo& format) noexcept {
    const uint32 bytes = format.blockBytes;
    if (format.kind == PixelFormatKind::Compressed) {
        return {16u * format.blockWidth * (bytes == 8 ? 2u : 1u), 16u * format.blockHeight, 1};
    }

    return bytes <= 1   ? TileShape{64, 64, 1}
           : bytes <= 2 ? TileShape{64, 32, 1}
           : bytes <= 4 ? TileShape{32, 32, 1}
           : bytes <= 8 ? TileShape{32, 16, 1}
                        : TileShape{16, 16, 1};
}

TileShape VolumeTile(const PixelFormatInfo& format) noexcept {
    const uint32 bytes = format.blockBytes;
    if (format.kind == PixelFormatKind::Compressed) {
        return {8u * format.blockWidth, 8u * format.blockHeight, bytes == 8 ? 8u : 4u};
    }

    return bytes <= 1   ? TileShape{16, 16, 16}
           : bytes <= 2 ? TileShape{16, 16, 8}
           : bytes <= 4 ? TileShape{16, 8, 8}
           : bytes <= 8 ? TileShape{8, 8, 8}
                        : TileShape{8, 8, 4};
}

// 가장 큰 mip이 64 KiB(4 KiB 타일 16개) 안이면 4 KiB로 정렬할 수 있다(D3D12 규칙). 장치에 물어
// 거절되면 debug layer가 오류를 내므로 먼저 계산한다.
bool FitsSmallAlignment(const D3D12_RESOURCE_DESC& resource,
                        const PixelFormatInfo& format) noexcept {
    const TileShape tile = resource.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D
                               ? VolumeTile(format)
                               : FlatTile(format);
    const auto tiles = [](uint64 size, uint32 unit) noexcept { return (size + unit - 1) / unit; };
    return tiles(resource.Width, tile.width) * tiles(resource.Height, tile.height) *
               tiles(resource.DepthOrArraySize, tile.depth) <=
           16;
}

} // namespace

HeapBlock& HeapBlock::operator=(HeapBlock&& other) noexcept {
    if (this != &other) {
        Release();
        owner_ = other.owner_;
        slot_ = other.slot_;
        other.owner_ = nullptr;
        other.slot_ = {};
    }

    return *this;
}

HeapBlock HeapBlock::Share() const noexcept {
    if (owner_ == nullptr) {
        return {};
    }

    owner_->AddReference(slot_);
    return HeapBlock(*owner_, slot_);
}

void HeapBlock::Release() noexcept {
    if (owner_ != nullptr) {
        owner_->ReleaseReference(slot_);
        owner_ = nullptr;
        slot_ = {};
    }
}

ResourceHeaps::ResourceHeaps(Allocator& allocator) noexcept
    : blocks_(allocator),
      kinds_{Kind(allocator, PagesOf(ResourceHeapKind::SmallTextures)),
             Kind(allocator, PagesOf(ResourceHeapKind::Textures)),
             Kind(allocator, PagesOf(ResourceHeapKind::Buffers)),
             Kind(allocator, PagesOf(ResourceHeapKind::AccelerationStructures))} {
}

bool ResourceHeaps::Accepts(ResourceHeapKind kind, uint64 bytes) const noexcept {
    return kinds_[static_cast<usize>(kind)].pages.Accepts(bytes);
}

HRESULT ResourceHeaps::AddHeap(ResourceHeapKind kind) noexcept {
    Kind& entry = kinds_[static_cast<usize>(kind)];
    const uint64 bytes = PagesOf(kind).pageBytes;
    D3D12_HEAP_DESC desc = {};
    desc.SizeInBytes = bytes;
    desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    const bool textures =
        kind == ResourceHeapKind::SmallTextures || kind == ResourceHeapKind::Textures;
    desc.Flags = textures ? D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES
                          : D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
    if (notZeroed_) {
        desc.Flags |= D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
    }

    ComRef<ID3D12Heap> heap;
    const uint64 start = platform::MonotonicNanoseconds();
    const HRESULT created = device_->CreateHeap(&desc, IID_PPV_ARGS(heap.Out()));
    const uint64 elapsed = platform::MonotonicNanoseconds() - start;
    if (FAILED(created)) {
        return created;
    }

    auto page = entry.pages.AddPage();
    if (!page) {
        return E_OUTOFMEMORY;
    }

    if (page.Value() >= entry.heaps.Size() && !entry.heaps.TryResize(page.Value() + 1)) {
        entry.pages.RemovePage(page.Value());
        return E_OUTOFMEMORY;
    }

    if (kind == ResourceHeapKind::AccelerationStructures) {
        PreferResidency(device_, heap.Get(), bytes);
    }

    entry.heaps[page.Value()] = Move(heap);
    ++heapsCreated_;
    heapNanoseconds_ += elapsed;
    longestHeapNanoseconds_ = elapsed > longestHeapNanoseconds_ ? elapsed : longestHeapNanoseconds_;
    // 한 프레임에 여럿이 생기면 끊겨 보인다. 몇 개인지는 이 줄의 시각으로 센다.
    Log::Debug(LogGraphicsD3D12, "D3D12 created a {Size} MiB heap for {Kind} in {Time:.2f} ms",
               bytes / MiB, StringView(NameOf(kind)),
               static_cast<double>(elapsed) / NanosecondsPerMillisecond);
    return S_OK;
}

Result<HeapPlacement> ResourceHeaps::Place(ResourceHeapKind kind, uint64 bytes, uint64 requested,
                                           HRESULT& failure) noexcept {
    Kind& entry = kinds_[static_cast<usize>(kind)];
    failure = S_OK;
    auto range = entry.pages.Allocate(bytes);
    if (!range && range.Error() == ErrorCode::CapacityExceeded) {
        failure = AddHeap(kind);
        if (FAILED(failure)) {
            return Result<HeapPlacement>::Failure(ErrorCode::DependencyFailed);
        }

        PublishUnused();
        range = entry.pages.Allocate(bytes);
    }

    if (!range) {
        return Result<HeapPlacement>::Failure(range.Error());
    }

    Block block;
    block.kind = kind;
    block.range = range.Value();
    block.requested = requested;
    auto added = blocks_.TryAdd(block);
    if (!added) {
        entry.pages.Free(range.Value(), submission_);
        return Result<HeapPlacement>::Failure(added.Error());
    }

    ++placements_;
    if (IsSmallBuffer(block)) {
        ++smallBuffers_.count;
        smallBuffers_.requestedBytes += requested;
        smallBuffers_.heldBytes += block.range.block.reservedSize;
        if (smallBuffers_.heldBytes > mostSmallBuffers_.heldBytes) {
            mostSmallBuffers_ = smallBuffers_;
        }
    }

    PublishUnused();
    HeapPlacement placement;
    placement.heap = entry.heaps[range.Value().page].Get();
    placement.offset = range.Value().block.offset;
    placement.block = HeapBlock(*this, added.Value());
    return Result<HeapPlacement>::Success(Move(placement));
}

void ResourceHeaps::Trim(uint64 submission) noexcept {
    submission_ = submission;
    (void)TrimIdle(IdleSubmissions);
}

bool ResourceHeaps::TrimAll() noexcept {
    return TrimIdle(0);
}

bool ResourceHeaps::TrimIdle(uint64 lag) noexcept {
    bool any = false;
    for (Kind& entry : kinds_) {
        uint32 page = 0;
        while (entry.pages.TakeIdlePage(submission_, lag, page)) {
            entry.heaps[page].Reset();
            any = true;
        }
    }

    if (any) {
        PublishUnused();
    }

    return any;
}

void ResourceHeaps::Clear() noexcept {
    if (!blocks_.IsEmpty()) {
        platform::Fatal("D3D12 resource heaps released while resources are placed in them");
    }

    (void)TrimAll();
}

uint64 ResourceHeaps::UnusedBytes() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&unused_);
}

void ResourceHeaps::PublishUnused() noexcept {
    uint64 bytes = 0;
    for (const Kind& entry : kinds_) {
        bytes += entry.pages.HeldBytes() - entry.pages.UsedBytes();
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&unused_, bytes);
}

void ResourceHeaps::Report() const noexcept {
    if (placements_ == 0) {
        return;
    }

    Log::Info(LogGraphicsD3D12,
              "D3D12 placed {Resources} textures and buffers in shared heaps; {Heaps} heaps were "
              "created in {Total:.1f} ms, the longest in {Longest:.1f} ms",
              placements_, heapsCreated_,
              static_cast<double>(heapNanoseconds_) / NanosecondsPerMillisecond,
              static_cast<double>(longestHeapNanoseconds_) / NanosecondsPerMillisecond);
    Log::Info(LogGraphicsD3D12,
              "D3D12 buffers under {Limit} KiB held {Held} bytes at most, in {Count} buffers that "
              "asked for {Requested} bytes",
              SmallBufferBytes >> 10, mostSmallBuffers_.heldBytes, mostSmallBuffers_.count,
              mostSmallBuffers_.requestedBytes);
}

void ResourceHeaps::AddReference(SlotHandle slot) noexcept {
    ++blocks_[slot].references;
}

void ResourceHeaps::ReleaseReference(SlotHandle slot) noexcept {
    Block& block = blocks_[slot];
    if (--block.references != 0) {
        return;
    }

    if (IsSmallBuffer(block)) {
        --smallBuffers_.count;
        smallBuffers_.requestedBytes -= block.requested;
        smallBuffers_.heldBytes -= block.range.block.reservedSize;
    }

    kinds_[static_cast<usize>(block.kind)].pages.Free(block.range, submission_);
    PublishUnused();
    auto removed = blocks_.TryRemove(slot);
    (void)removed;
}

bool ChooseTextureHeap(D3D12_RESOURCE_DESC& resource, const PixelFormatInfo& format,
                       ResourceHeapKind& kind) noexcept {
    if (resource.Flags != D3D12_RESOURCE_FLAG_NONE || resource.SampleDesc.Count != 1) {
        return false;
    }

    // 12바이트 형식(RGB32)은 표준 타일이 없어 4 KiB로 정렬하지 않는다.
    const bool simple =
        (format.kind == PixelFormatKind::Color || format.kind == PixelFormatKind::Compressed) &&
        (format.blockBytes & (format.blockBytes - 1)) == 0;
    const bool small = simple && FitsSmallAlignment(resource, format);
    kind = small ? ResourceHeapKind::SmallTextures : ResourceHeapKind::Textures;
    resource.Alignment = small ? D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT : 0;
    return true;
}

// heap이 그래픽 메모리에서 늦게 밀려나게 한다. 하위 16비트는 같은 등급 안의 순서이고 큰 heap이
// 앞선다(크기 / 10 MiB — Windows의 기본 순서와 같다). 실패하면 기본 우선순위로 둔다.
void PreferResidency(ID3D12Device* device, ID3D12Pageable* heap, uint64 bytes) noexcept {
    ComRef<ID3D12Device1> device1;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(device1.Out())))) {
        return;
    }

    constexpr uint64 SizeStep = 10ull << 20;
    constexpr uint64 MaxSizeRank = 0xffffu;
    const uint64 steps = bytes / SizeStep;
    const uint32 rank = static_cast<uint32>(steps < MaxSizeRank ? steps : MaxSizeRank);
    const auto priority = static_cast<D3D12_RESIDENCY_PRIORITY>(
        static_cast<uint32>(D3D12_RESIDENCY_PRIORITY_HIGH) | rank);
    (void)device1->SetResidencyPriority(1, &heap, &priority);
}

} // namespace rocks::graphics::d3d12
