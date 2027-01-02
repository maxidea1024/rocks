#include <Graphics/GpuPagePool.h>
#include <Platform/Fatal.h>

namespace rocks::graphics {

GpuPagePool::GpuPagePool(Allocator& allocator, const Desc& desc) noexcept
    : allocator_(allocator), pages_(allocator), pageBytes_(desc.pageBytes),
      alignment_(desc.alignment),
      largestBytes_(desc.largestBytes != 0 && desc.largestBytes < desc.pageBytes ? desc.largestBytes
                                                                                 : desc.pageBytes) {
}

Result<GpuPagePoolAllocation> GpuPagePool::Allocate(uint64 bytes) noexcept {
    if (!Accepts(bytes)) {
        return Result<GpuPagePoolAllocation>::Failure(ErrorCode::InvalidArgument);
    }

    // 크기도 단위에 맞춘다. 남는 조각이 단위보다 작아지지 않는다.
    const uint64 size = (bytes + alignment_ - 1) & ~(alignment_ - 1);
    // 많이 찬 페이지부터 본다. 한 번 실패한 페이지보다 더 찬 것은 다시 보지 않는다.
    bool anyTried = false;
    usize tried = 0;
    while (true) {
        Page* best = nullptr;
        usize bestIndex = 0;
        for (usize index = 0; index < pages_.Size(); ++index) {
            Page* page = pages_[index].Get();
            if (page == nullptr || pageBytes_ - page->ranges.UsedBytes() < size) {
                continue;
            }

            // (쓰는 양 내림차순, 번호 오름차순)에서 앞서 본 것의 바로 다음이다.
            const uint64 used = page->ranges.UsedBytes();
            if (anyTried) {
                const uint64 triedUsed = pages_[tried]->ranges.UsedBytes();
                if (used > triedUsed || (used == triedUsed && index <= tried)) {
                    continue;
                }
            }

            if (best == nullptr || used > best->ranges.UsedBytes()) {
                best = page;
                bestIndex = index;
            }
        }

        if (best == nullptr) {
            return Result<GpuPagePoolAllocation>::Failure(ErrorCode::CapacityExceeded);
        }

        auto block = best->ranges.AllocateBestFit(size, alignment_);
        if (block) {
            used_ += block.Value().reservedSize;
            GpuPagePoolAllocation allocation;
            allocation.page = static_cast<uint32>(bestIndex);
            allocation.block = block.Value();
            return Result<GpuPagePoolAllocation>::Success(allocation);
        }

        if (block.Error() != ErrorCode::CapacityExceeded) {
            return Result<GpuPagePoolAllocation>::Failure(block.Error());
        }

        anyTried = true;
        tried = bestIndex;
    }
}

Result<uint32> GpuPagePool::AddPage() noexcept {
    auto page = UniquePtr<Page>::TryMake(allocator_, allocator_);
    if (!page) {
        return Result<uint32>::Failure(page.Error());
    }

    auto reset = page.Value()->ranges.Reset(pageBytes_);
    if (!reset) {
        return Result<uint32>::Failure(reset.Error());
    }

    usize slot = 0;
    while (slot < pages_.Size() && pages_[slot].Get() != nullptr) {
        ++slot;
    }

    if (slot < pages_.Size()) {
        pages_[slot] = Move(page.Value());
    } else {
        auto pushed = pages_.TryPushBack(Move(page.Value()));
        if (!pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    ++pageCount_;
    return Result<uint32>::Success(static_cast<uint32>(slot));
}

void GpuPagePool::RemovePage(uint32 page) noexcept {
    if (page >= pages_.Size() || pages_[page].Get() == nullptr || !pages_[page]->ranges.IsEmpty()) {
        platform::Fatal("GPU page removed while in use or twice");
    }

    pages_[page].Reset();
    --pageCount_;
}

void GpuPagePool::Free(const GpuPagePoolAllocation& allocation, uint64 now) noexcept {
    if (allocation.page >= pages_.Size() || pages_[allocation.page].Get() == nullptr) {
        platform::Fatal("GPU page range freed in a page that is gone");
    }

    Page& page = *pages_[allocation.page];
    const uint64 before = page.ranges.UsedBytes();
    page.ranges.Free(allocation.block);
    // 장부를 늘리지 못해 남은 구간은 쓰는 중으로 센다(GpuPageAllocator::Free).
    used_ -= before - page.ranges.UsedBytes();
    page.lastFreed = now;
}

bool GpuPagePool::TakeIdlePage(uint64 now, uint64 lag, uint32& page) noexcept {
    for (usize index = 0; index < pages_.Size(); ++index) {
        const Page* entry = pages_[index].Get();
        if (entry != nullptr && entry->ranges.IsEmpty() && now - entry->lastFreed >= lag) {
            page = static_cast<uint32>(index);
            RemovePage(page);
            return true;
        }
    }

    return false;
}

} // namespace rocks::graphics
