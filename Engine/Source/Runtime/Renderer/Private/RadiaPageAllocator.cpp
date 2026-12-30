#include <Renderer/RadiaPageAllocator.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::render {

namespace {

constexpr uint32 BitsPerWord = 64;

} // namespace

Result<void> RadiaPageAllocator::Reset(uint32 pagesPerSide) noexcept {
    pagesPerSide_ = 0;
    freePages_ = 0;
    firstFreeWord_ = 0;
    pages_.Clear();
    freeBits_.Clear();
    for (uint32& bin : bins_) {
        bin = NoPage;
    }

    const uint32 count = pagesPerSide * pagesPerSide;
    if (auto sized = pages_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = freeBits_.TryResize((count + BitsPerWord - 1) / BitsPerWord); !sized) {
        return sized;
    }

    for (uint32 page = 0; page < count; ++page) {
        freeBits_[page / BitsPerWord] |= uint64{1} << (page % BitsPerWord);
    }

    pagesPerSide_ = pagesPerSide;
    freePages_ = count;
    return Result<void>::Success();
}

uint32 RadiaPageAllocator::BinOf(uint32 width, uint32 height) noexcept {
    const uint32 x = platform::PlatformMath::CountTrailingZeros32(width) - RadiaMinCardLevel;
    const uint32 y = platform::PlatformMath::CountTrailingZeros32(height) - RadiaMinCardLevel;
    return y * SizeCount + x;
}

bool RadiaPageAllocator::HasSpace(const RadiaCardLevel& level, bool singlePage) const noexcept {
    const uint32 needed = singlePage ? 1u : level.PageCount();
    return freePages_ >= needed || (level.SharesPage() && pagesPerSide_ != 0 &&
                                    bins_[BinOf(level.pageWidth, level.pageHeight)] != NoPage);
}

RadiaAtlasRect RadiaPageAllocator::Allocate(uint32 width, uint32 height) noexcept {
    if (width == RadiaPhysicalPageSize && height == RadiaPhysicalPageSize) {
        const uint32 page = TakePage();
        return RadiaAtlasRect{page % pagesPerSide_ * RadiaPhysicalPageSize,
                              page / pagesPerSide_ * RadiaPhysicalPageSize, width, height};
    }

    const uint32 bin = BinOf(width, height);
    if (bins_[bin] == NoPage) {
        Link(bin, TakePage());
    }

    const uint32 number = bins_[bin];
    Page& page = pages_[number];
    const uint32 columns = RadiaPhysicalPageSize / width;
    const uint32 cellCount = columns * (RadiaPhysicalPageSize / height);
    uint32 cell = 0;
    for (uint32 word = 0; word < CellWords; ++word) {
        if (page.cells[word] != NumericLimits<uint64>::Max()) {
            cell = word * BitsPerWord +
                   platform::PlatformMath::CountTrailingZeros64(~page.cells[word]);
            break;
        }
    }

    page.cells[cell / BitsPerWord] |= uint64{1} << (cell % BitsPerWord);
    if (++page.used == cellCount) {
        Unlink(bin, number);
    }

    return RadiaAtlasRect{number % pagesPerSide_ * RadiaPhysicalPageSize + cell % columns * width,
                          number / pagesPerSide_ * RadiaPhysicalPageSize + cell / columns * height,
                          width, height};
}

void RadiaPageAllocator::Free(const RadiaAtlasRect& rect) noexcept {
    const uint32 number =
        rect.y / RadiaPhysicalPageSize * pagesPerSide_ + rect.x / RadiaPhysicalPageSize;
    if (rect.width == RadiaPhysicalPageSize && rect.height == RadiaPhysicalPageSize) {
        ReleasePage(number);
        return;
    }

    const uint32 bin = BinOf(rect.width, rect.height);
    const uint32 columns = RadiaPhysicalPageSize / rect.width;
    const uint32 cell = rect.y % RadiaPhysicalPageSize / rect.height * columns +
                        rect.x % RadiaPhysicalPageSize / rect.width;
    Page& page = pages_[number];
    const bool wasFull = page.used == columns * (RadiaPhysicalPageSize / rect.height);
    page.cells[cell / BitsPerWord] &= ~(uint64{1} << (cell % BitsPerWord));
    if (--page.used == 0) {
        if (!wasFull) {
            Unlink(bin, number);
        }

        ReleasePage(number);
    } else if (wasFull) {
        Link(bin, number);
    }
}

uint32 RadiaPageAllocator::TakePage() noexcept {
    while (freeBits_[firstFreeWord_] == 0) {
        ++firstFreeWord_;
    }

    const uint32 bit = platform::PlatformMath::CountTrailingZeros64(freeBits_[firstFreeWord_]);
    freeBits_[firstFreeWord_] &= ~(uint64{1} << bit);
    --freePages_;
    return firstFreeWord_ * BitsPerWord + bit;
}

void RadiaPageAllocator::ReleasePage(uint32 page) noexcept {
    const uint32 word = page / BitsPerWord;
    freeBits_[word] |= uint64{1} << (page % BitsPerWord);
    firstFreeWord_ = math::Min(firstFreeWord_, word);
    ++freePages_;
}

void RadiaPageAllocator::Link(uint32 bin, uint32 page) noexcept {
    pages_[page].previous = NoPage;
    pages_[page].next = bins_[bin];
    if (bins_[bin] != NoPage) {
        pages_[bins_[bin]].previous = page;
    }

    bins_[bin] = page;
}

void RadiaPageAllocator::Unlink(uint32 bin, uint32 page) noexcept {
    const uint32 previous = pages_[page].previous;
    const uint32 next = pages_[page].next;
    if (previous != NoPage) {
        pages_[previous].next = next;
    } else {
        bins_[bin] = next;
    }

    if (next != NoPage) {
        pages_[next].previous = previous;
    }
}

} // namespace rocks::render
