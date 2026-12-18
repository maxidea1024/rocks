#include <Renderer/TerrainFrame.h>

#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainRecord.h>
#include <Shared/TerrainRecordLayout.h>

namespace rocks::render {

namespace {

// float4 원소 하나가 담는 LOD 칸 수다.
constexpr uint32 TerrainLodCellsPerElement = 4;

// 행마다 레코드 칸을 NoTerrainRecord로 둔다.
Result<void> ResetTerrainRecords(uint32 rows, Array<uint32>& recordOfRow) noexcept {
    if (auto sized = recordOfRow.TryResize(rows); !sized) {
        return sized;
    }

    for (uint32& record : recordOfRow) {
        record = NoTerrainRecord;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildTerrainFrame(const RenderTerrainTable& table,
                               Span<const Span<const float>> viewBlocks, uint32 maxElements,
                               TerrainFrame& out) noexcept {
    out.Clear();
    const uint32 cells = table.LodCellCount();
    out.lodCellCount = cells;
    uint32 recordCount = 0;
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        recordCount += table.IsRowAlive(row) && table.GpuRow(row) != NoTerrainGpuRow &&
                               table.LodCell(row) != NoTerrainLodCell
                           ? 1u
                           : 0u;
    }

    // 그릴 행이 없으면 LOD 영역도 없다.
    if (recordCount == 0) {
        return ResetTerrainRecords(table.RowCount(), out.recordOfRow);
    }

    const uint64 lodFloats = static_cast<uint64>(cells) * viewBlocks.Size();
    const uint64 lodElements =
        (lodFloats + TerrainLodCellsPerElement - 1) / TerrainLodCellsPerElement;
    const uint64 elements =
        lodElements + static_cast<uint64>(recordCount) * TerrainRecordFloat4Count;
    if (elements > maxElements) {
        out.overLimit = true;
        return ResetTerrainRecords(table.RowCount(), out.recordOfRow);
    }

    if (auto sized = ResetTerrainRecords(table.RowCount(), out.recordOfRow); !sized) {
        out.Clear();
        return sized;
    }

    if (auto sized = out.data.TryResize(static_cast<usize>(elements)); !sized) {
        out.Clear();
        return sized;
    }

    out.lodElementCount = static_cast<uint32>(lodElements);
    for (uint32 element = 0; element < out.lodElementCount; ++element) {
        out.data[element] = {TerrainMissingLod, TerrainMissingLod, TerrainMissingLod,
                             TerrainMissingLod};
    }

    for (usize view = 0; view < viewBlocks.Size(); ++view) {
        const Span<const float> block = viewBlocks[view];
        const usize copied = block.Size() < cells ? block.Size() : cells;
        for (usize cell = 0; cell < copied; ++cell) {
            const usize index = view * cells + cell;
            out.data[index / TerrainLodCellsPerElement][index % TerrainLodCellsPerElement] =
                block[cell];
        }
    }

    uint32 record = out.lodElementCount;
    const Span<const TerrainLodGroup> groups = table.LodGroups();
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!table.IsRowAlive(row) || table.GpuRow(row) == NoTerrainGpuRow ||
            table.LodCell(row) == NoTerrainLodCell) {
            continue;
        }

        PackTerrainRecord(table.Desc(row), groups[table.LodGroupOf(row)], table.GpuRow(row),
                          &out.data[record]);
        out.recordOfRow[row] = record;
        record += TerrainRecordFloat4Count;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
