#include <Renderer/VirtualShadowTables.h>

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

using namespace virtual_shadow_layout;

namespace {

constexpr uint32 LastMip = VirtualShadowMipCount - 1;

// 한 변이 MapPages >> mip인 정사각형에서 1 × 1까지 반씩 줄인 피라미드의 칸 수다.
constexpr uint32 PyramidCells(uint32 mip) noexcept {
    const uint32 side = VirtualShadowMapPages >> mip;
    return (4 * side * side - 1) / 3;
}

uint64 RequestBytes(const VirtualShadowTableRequest& request) noexcept {
    return request.mapCount * VirtualShadowLocalCells(request.firstMip).Bytes();
}

} // namespace

uint64 VirtualShadowMapCells::Bytes() const noexcept {
    return sizeof(uint32) * (uint64{table} + flags + uint64{mask} * VirtualShadowMaskWords);
}

VirtualShadowMapCells VirtualShadowClipmapCells() noexcept {
    VirtualShadowMapCells cells;
    cells.table = VirtualShadowMapPages * VirtualShadowMapPages;
    cells.flags = PyramidCells(0);
    cells.mask = PyramidCells(0);
    return cells;
}

VirtualShadowMapCells VirtualShadowLocalCells(uint32 firstMip) noexcept {
    VirtualShadowMapCells cells;
    // 묶음 하나가 두 맵에 걸치지 않게 64칸의 배수로 맞춘다.
    constexpr uint32 Block = virtual_shadow_layout::VirtualShadowBlockCells;
    cells.table = (PyramidCells(math::Min(firstMip, LastMip)) + Block - 1) / Block * Block;
    for (uint32 mip = math::Min(firstMip, LastMip); mip <= LastMip; ++mip) {
        cells.flags += PyramidCells(mip);
    }

    return cells;
}

uint32 VirtualShadowMipOffset(uint32 firstMip, uint32 mip) noexcept {
    return PyramidCells(firstMip) - PyramidCells(mip);
}

Result<uint32> FitVirtualShadowTables(Span<VirtualShadowTableRequest> requests, uint64 fixedBytes,
                                      uint64 budgetBytes, Allocator& allocator) noexcept {
    uint64 bytes = fixedBytes;
    for (const VirtualShadowTableRequest& request : requests) {
        bytes += RequestBytes(request);
    }

    if (bytes <= budgetBytes) {
        return Result<uint32>::Success(0);
    }

    // 먼 광원부터의 차례다. 거리가 같으면 뒤의 광원을 먼저 낮춘다.
    struct Entry {
        uint32 index = 0;
        uint32 firstMip = 0;
    };
    Array<Entry> order(allocator);
    if (auto reserved = order.TryReserve(requests.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    for (usize index = 0; index < requests.Size(); ++index) {
        // 자리를 미리 잡았으므로 실패하지 않는다.
        (void)order.TryPushBack({static_cast<uint32>(index), requests[index].firstMip});
    }

    order.Sort([&requests](const Entry& left, const Entry& right) noexcept {
        const double a = requests[left.index].distance;
        const double b = requests[right.index].distance;
        return a != b ? a > b : left.index > right.index;
    });
    bool changed = true;
    while (bytes > budgetBytes && changed) {
        changed = false;
        for (const Entry& entry : order) {
            VirtualShadowTableRequest& request = requests[entry.index];
            if (request.firstMip >= LastMip) {
                continue;
            }

            bytes -= RequestBytes(request);
            ++request.firstMip;
            bytes += RequestBytes(request);
            changed = true;
            if (bytes <= budgetBytes) {
                break;
            }
        }
    }

    uint32 lowered = 0;
    for (const Entry& entry : order) {
        lowered += requests[entry.index].firstMip != entry.firstMip ? 1 : 0;
    }

    return Result<uint32>::Success(lowered);
}

} // namespace rocks::render
