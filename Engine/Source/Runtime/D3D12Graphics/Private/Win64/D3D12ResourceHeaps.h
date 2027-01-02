#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Result.h>
#include <Graphics/GpuPagePool.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <d3d12.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::graphics::d3d12 {

using platform::windows::ComRef;

// 오래 사는 자원을 나누어 놓는 heap의 종류다(RenderBase 6.7절). 크기는 UE의 기본값이다.
enum class ResourceHeapKind : uint8 {
    // 읽기 전용 텍스처 가운데 가장 큰 mip이 64 KiB 안인 것이다(4 KiB 정렬, heap 4 MiB).
    SmallTextures,
    // 그 밖의 읽기 전용 텍스처다(64 KiB 정렬, heap 64 MiB).
    Textures,
    // 버퍼다(64 KiB 정렬, heap 32 MiB, 자원은 16 MiB까지).
    Buffers,
    // 가속 구조 저장소다(위와 같은 크기). 그래픽 메모리가 모자랄 때 늦게 밀려나게 따로 둔다.
    AccelerationStructures,
    Count
};

class ResourceHeaps;

// heap 안의 구간 하나다. 사라질 때 구간을 돌려준다. 자원 기록이 자원과 함께 갖고, 회수 대기로 넘길
// 때 함께 옮긴다. 자원을 함께 붙드는 것(버퍼 view)은 Share로 하나 더 갖는다. 마지막 것이 사라져야
// 구간이 돌아간다. 장치의 잠금 안에서만 만들고 없앤다.
class HeapBlock {
public:
    HeapBlock() noexcept = default;
    HeapBlock(ResourceHeaps& owner, SlotHandle slot) noexcept : owner_(&owner), slot_(slot) {
    }
    ~HeapBlock() noexcept {
        Release();
    }

    HeapBlock(HeapBlock&& other) noexcept : owner_(other.owner_), slot_(other.slot_) {
        other.owner_ = nullptr;
        other.slot_ = {};
    }
    HeapBlock& operator=(HeapBlock&& other) noexcept;
    HeapBlock(const HeapBlock&) = delete;
    HeapBlock& operator=(const HeapBlock&) = delete;

    HeapBlock Share() const noexcept;

    bool IsNull() const noexcept {
        return owner_ == nullptr;
    }

private:
    void Release() noexcept;

    ResourceHeaps* owner_ = nullptr;
    SlotHandle slot_;
};

// 잡은 구간이다. heap의 offset에 CreatePlacedResource로 놓는다.
struct HeapPlacement {
    ID3D12Heap* heap = nullptr;
    uint64 offset = 0;
    HeapBlock block;
};

// 작은 버퍼(SmallBufferBytes 아래)들이 한때 가장 많이 차지했을 때의 값이다. 버퍼 하나가 64 KiB
// 단위로 차지하므로 heldBytes와 requestedBytes의 차이가 정렬로 버리는 몫이다.
struct SmallBufferPeak {
    uint64 count = 0;
    uint64 requestedBytes = 0;
    uint64 heldBytes = 0;
};

// 읽기 전용 텍스처와 버퍼를 큰 heap 안에 놓는다(RenderBase 6.7절, UE FD3D12PoolAllocator). 자원마다
// CreateCommittedResource를 부르면 드라이버가 메모리를 그때마다 잡아 하나에 수백 us가 든다.
// 지형이나 레벨을 켜서 자원 수백 개를 만드는 프레임이 그만큼 멈춘다.
//
// - 내용이 정해지지 않은 메모리를 준다. 모두 채우는 자원만 놓는다.
// - 구간은 GPU가 자원을 다 쓴 뒤에 돌아온다(회수 목록이 fence를 기다린다).
// - 비고 나서 IdleSubmissions번의 제출 동안 쓰지 않은 heap은 놓는다.
// - 장치의 잠금 안에서만 부른다.
class ResourceHeaps {
public:
    explicit ResourceHeaps(Allocator& allocator) noexcept;
    ResourceHeaps(const ResourceHeaps&) = delete;
    ResourceHeaps& operator=(const ResourceHeaps&) = delete;

    void Initialize(ID3D12Device* device, bool notZeroed) noexcept {
        device_ = device;
        notZeroed_ = notZeroed;
    }

    // 이 크기를 heap 안에 놓는지다. 거짓이면 committed 자원으로 만든다.
    bool Accepts(ResourceHeapKind kind, uint64 bytes) const noexcept;

    // bytes를 놓을 구간을 잡는다. heap을 새로 만들지 못하면 failure에 이유를 둔다. requested는
    // 정렬하기 전의 크기다(진단에만 쓴다).
    Result<HeapPlacement> Place(ResourceHeapKind kind, uint64 bytes, uint64 requested,
                                HRESULT& failure) noexcept;

    // 오래 빈 heap을 놓는다. submission은 지금까지의 제출 수다.
    void Trim(uint64 submission) noexcept;

    // 빈 heap을 모두 놓는다(그래픽 메모리가 모자랄 때). 놓은 것이 있으면 참이다.
    bool TrimAll() noexcept;

    // heap을 모두 놓는다. 모든 구간이 먼저 돌아와 있어야 한다.
    void Clear() noexcept;

    // heap이 차지하지만 자원이 쓰지 않는 바이트다. 이것만은 잠금 없이 불러도 된다.
    uint64 UnusedBytes() const noexcept;

    // 지금까지의 일을 로그에 적는다(장치를 없앨 때). 놓은 자원이 없으면 적지 않는다.
    void Report() const noexcept;

private:
    friend class HeapBlock;

    // 기록 하나가 제출 50번쯤인 프레임으로 20프레임이다(UE의 FrameLag 20).
    static constexpr uint64 IdleSubmissions = 1024;
    static constexpr uint64 SmallBufferBytes = 1ull << 20;
    static constexpr usize KindCount = static_cast<usize>(ResourceHeapKind::Count);

    struct Kind {
        explicit Kind(Allocator& allocator, const GpuPagePool::Desc& desc) noexcept
            : pages(allocator, desc), heaps(allocator) {
        }

        GpuPagePool pages;
        // 페이지 번호의 heap이다.
        Array<ComRef<ID3D12Heap>> heaps;
    };

    struct Block {
        ResourceHeapKind kind = ResourceHeapKind::Textures;
        GpuPagePoolAllocation range;
        uint64 requested = 0;
        uint32 references = 1;
    };

    HRESULT AddHeap(ResourceHeapKind kind) noexcept;
    bool TrimIdle(uint64 lag) noexcept;
    // 페이지나 구간이 바뀌었다. UnusedBytes의 값을 다시 적는다.
    void PublishUnused() noexcept;
    static bool IsSmallBuffer(const Block& block) noexcept {
        return block.kind == ResourceHeapKind::Buffers && block.requested < SmallBufferBytes;
    }
    void AddReference(SlotHandle slot) noexcept;
    void ReleaseReference(SlotHandle slot) noexcept;

    ID3D12Device* device_ = nullptr;
    bool notZeroed_ = false;
    uint64 submission_ = 0;
    uint32 heapsCreated_ = 0;
    uint64 heapNanoseconds_ = 0;
    uint64 longestHeapNanoseconds_ = 0;
    uint64 placements_ = 0;
    SmallBufferPeak smallBuffers_;
    SmallBufferPeak mostSmallBuffers_;
    // 원자 접근만 한다.
    uint64 unused_ = 0;
    SlotArray<Block> blocks_;
    Kind kinds_[KindCount];
};

// 텍스처를 놓을 heap의 종류다. 렌더 타깃, 깊이, 셰이더가 쓰는 텍스처는 heap에 놓지 않으므로
// 거짓이다 (UE의 RT·UAV 풀도 기본 크기가 0이다). 4 KiB로 정렬할 수 있으면 resource.Alignment를
// 바꾼다.
bool ChooseTextureHeap(D3D12_RESOURCE_DESC& resource, const PixelFormatInfo& format,
                       ResourceHeapKind& kind) noexcept;

// heap이 그래픽 메모리에서 늦게 밀려나게 한다(RenderBase 개정 120). 실패하면 기본 우선순위로 둔다.
void PreferResidency(ID3D12Device* device, ID3D12Pageable* heap, uint64 bytes) noexcept;

} // namespace rocks::graphics::d3d12
