#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteWriter.h>
#include <WorldStreamingEditor/HlodSourceCells.h>

namespace rocks {

namespace hlod_source_cells {

// 더하기가 -0을 0으로 바꾼다.
void WriteCorner(ByteWriter& writer, const Vec3d& corner) noexcept {
    writer.WriteF64LE(corner.x + 0.0);
    writer.WriteF64LE(corner.y + 0.0);
    writer.WriteF64LE(corner.z + 0.0);
}

} // namespace hlod_source_cells

Result<ContentHash> HashHlodSourceRows(Allocator& allocator,
                                       Span<const StreamingActorDescriptor> descriptors,
                                       const StreamingCellPlan& cell) noexcept {
    using Out = Result<ContentHash>;
    Array<uint32> rows(allocator);
    if (auto copied = rows.TryAppend(cell.rows.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    algo::Sort(rows.View(), [&](uint32 left, uint32 right) noexcept {
        return GuidLess(descriptors[left].entity, descriptors[right].entity);
    });

    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    for (const uint32 row : rows) {
        const StreamingActorDescriptor& descriptor = descriptors[row];
        writer.WriteBytes(GuidBytes(descriptor.entity).View());
        hlod_source_cells::WriteCorner(writer, descriptor.boundsMin);
        hlod_source_cells::WriteCorner(writer, descriptor.boundsMax);
    }

    if (auto status = writer.Status(); !status) {
        return Out::Failure(status.Error());
    }

    return Out::Success(ContentHasher::Hash(bytes.View()));
}

} // namespace rocks
