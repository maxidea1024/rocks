#include <Renderer/VirtualShadowPageRun.h>

#include <Core/Math/MathUtility.h>
#include <Shared/VirtualShadowLayout.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

void VirtualShadowRunCounter::BeginFrame(uint32 viewCount, uint32 maxPageAge) noexcept {
    previousFrameFirst_ = frameFirst_;
    frameFirst_ = last_ + 1;
    keptRuns_ = static_cast<uint32>(
        math::Min(uint64{math::Max(viewCount, 1u)} * maxPageAge, uint64{last_ + 1}));
}

VirtualShadowRunNumbers VirtualShadowRunCounter::Next() noexcept {
    ++last_;
    return {last_, frameFirst_, previousFrameFirst_,
            frameFirst_ - math::Min(keptRuns_, frameFirst_)};
}

uint32 VirtualShadowPoolRowPages(uint32 pageCount) noexcept {
    uint32 row = 1;
    while (row < virtual_shadow_layout::VirtualShadowPoolMaxRowPages &&
           uint64{row} * row < pageCount) {
        row *= 2;
    }

    return row;
}

VirtualShadowPageWindow VirtualShadowLodWindowOf(uint32 poolPages, uint64 serial) noexcept {
    using namespace virtual_shadow_layout;
    const auto partsOf = [poolPages](uint32 size) noexcept {
        return (poolPages + size - 1) / size;
    };
    const uint32 count = math::Max(partsOf(VirtualShadowLodTurns), VirtualShadowLodMinPages);
    const uint32 turns = math::Max(partsOf(count), 1u);
    return {static_cast<uint32>(serial % turns) * count, count};
}

} // namespace rocks::render
