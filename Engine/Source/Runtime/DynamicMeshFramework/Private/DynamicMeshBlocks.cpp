// 편집 메시의 저장 값이다(Docs/Design/DynamicMesh 6.2절).
#include "DynamicMeshBlocks.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMeshBytes.h>

namespace rocks::detail {

Result<void> WriteMeshBlocks(const DynamicMesh& mesh, Array<DynamicMeshBlock>& blocks) noexcept {
    Allocator& allocator = blocks.GetAllocator();
    Array<uint8> bytes(allocator);
    if (auto written = WriteDynamicMesh(mesh, bytes); !written) {
        return written;
    }

    const usize size = bytes.Size();
    const usize count = (size + DynamicMeshBlock::MaxBytes - 1) / DynamicMeshBlock::MaxBytes;
    Array<DynamicMeshBlock> written(allocator);
    if (auto reserved = written.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize first = 0; first < size; first += DynamicMeshBlock::MaxBytes) {
        DynamicMeshBlock block(allocator);
        if (count == 1) {
            block.bytes = Move(bytes);
        } else if (auto copied = block.bytes.TryAppend(bytes.View().Slice(
                       first, math::Min(size - first, DynamicMeshBlock::MaxBytes)));
                   !copied) {
            return copied;
        }

        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)written.TryPushBack(Move(block));
    }

    blocks = Move(written);
    return Result<void>::Success();
}

Result<void> ReadMeshBlocks(Span<const DynamicMeshBlock> blocks, DynamicMesh& mesh) noexcept {
    if (blocks.IsEmpty()) {
        mesh = DynamicMesh(mesh.GetAllocator());
        return Result<void>::Success();
    }
    if (blocks.Size() == 1) {
        return ReadDynamicMesh(blocks[0].bytes.View(), mesh);
    }

    usize size = 0;
    for (const DynamicMeshBlock& block : blocks) {
        size += block.bytes.Size();
    }

    Array<uint8> bytes(mesh.GetAllocator());
    if (auto reserved = bytes.TryReserve(size); !reserved) {
        return reserved;
    }

    for (const DynamicMeshBlock& block : blocks) {
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)bytes.TryAppend(block.bytes.View());
    }

    return ReadDynamicMesh(bytes.View(), mesh);
}

} // namespace rocks::detail
