#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/GpuPageAllocator.h>

namespace rocks::graphics {

// GpuPagePool이 잡은 구간이다. page는 구간이 든 페이지의 번호다.
struct GpuPagePoolAllocation {
    uint32 page = 0;
    GpuPageAllocation block;
};

// 크기가 같은 GPU 메모리 페이지 여럿에서 구간을 나누어 주는 장부다(Docs/Design/RenderBase 6.7절, UE
// FRHIPoolAllocator). 자원마다 장치 메모리를 따로 잡으면 하나에 수백 us가 들어, 텍스처를 많이
// 만드는 프레임이 멈춘다. 페이지를 한 번 잡아 두고 그 안에 놓으면 그 시간이 거의 없다.
//
// API 객체를 모른다. 페이지 번호마다 장치 메모리를 갖는 일은 backend가 한다.
//
// 사용 예(backend):
//   GpuPagePool pool(allocator, {.pageBytes = 64 << 20, .alignment = 64 << 10});
//   auto range = pool.Allocate(bytes);
//   if (!range && range.Error() == ErrorCode::CapacityExceeded) {
//       auto page = pool.AddPage();                 // 새 페이지 번호
//       heaps[page.Value()] = CreateHeap(64 << 20); // 실패하면 pool.RemovePage(page.Value())
//       range = pool.Allocate(bytes);
//   }
//   ...
//   pool.Free(range.Value(), now);                  // GPU가 다 쓴 뒤
//   while (pool.TakeIdlePage(now, lag, page)) { heaps[page].Reset(); }
//
// 계약:
// - 많이 찬 페이지부터 보고, 페이지 안에서는 들어가는 가장 작은 빈 구간을 쓴다(UE와 같다). 덜 찬
//   페이지가 비어 놓일 수 있게 하려는 것이다.
// - 놓은 페이지의 번호는 다음 AddPage가 다시 쓴다.
// - 스레드 안전하지 않다. backend가 자기 잠금 안에서 쓴다.
class ROCKS_GRAPHICS_API GpuPagePool {
public:
    struct Desc {
        // 페이지 하나의 크기다. 이보다 큰 자원은 받지 않는다.
        uint64 pageBytes = 0;
        // 모든 구간의 시작과 크기를 맞추는 단위다(2의 거듭제곱).
        uint64 alignment = 0;
        // 받는 가장 큰 자원이다. 0이면 pageBytes다.
        uint64 largestBytes = 0;
    };

    GpuPagePool(Allocator& allocator, const Desc& desc) noexcept;

    // 이 크기를 받는지다. 거짓이면 자원을 따로 만든다.
    bool Accepts(uint64 bytes) const noexcept {
        return bytes != 0 && bytes <= largestBytes_;
    }

    // 있는 페이지에서 구간을 잡는다. 실패: 받지 않는 크기 InvalidArgument, 들어갈 페이지가 없으면
    // CapacityExceeded(AddPage 뒤 다시 부른다), 장부를 늘리지 못하면 그 오류다.
    Result<GpuPagePoolAllocation> Allocate(uint64 bytes) noexcept;

    // 빈 페이지 하나를 장부에 더하고 번호를 준다.
    Result<uint32> AddPage() noexcept;

    // 빈 페이지를 장부에서 뺀다. 쓰는 구간이 남았으면 Fatal이다.
    void RemovePage(uint32 page) noexcept;

    // Allocate가 준 구간을 돌려준다. now는 쉰 시간을 재는 값이다(늘어나기만 하는 제출 번호).
    void Free(const GpuPagePoolAllocation& allocation, uint64 now) noexcept;

    // now까지 lag 넘게 비어 있던 페이지 하나를 장부에서 빼고 번호를 준다. 없으면 거짓이다.
    bool TakeIdlePage(uint64 now, uint64 lag, uint32& page) noexcept;

    // 페이지가 모두 차지하는 바이트와, 그 가운데 자원이 쓰는 바이트다.
    uint64 HeldBytes() const noexcept {
        return pageCount_ * pageBytes_;
    }

    uint64 UsedBytes() const noexcept {
        return used_;
    }

    uint32 PageCount() const noexcept {
        return pageCount_;
    }

private:
    struct Page {
        explicit Page(Allocator& allocator) noexcept : ranges(allocator) {
        }

        GpuPageAllocator ranges;
        // 마지막으로 구간을 돌려받은 때다.
        uint64 lastFreed = 0;
    };

    Allocator& allocator_;
    // 놓은 페이지의 자리는 비어 있다.
    Array<UniquePtr<Page>> pages_;
    uint64 pageBytes_ = 0;
    uint64 alignment_ = 0;
    uint64 largestBytes_ = 0;
    uint64 used_ = 0;
    uint32 pageCount_ = 0;
};

} // namespace rocks::graphics
