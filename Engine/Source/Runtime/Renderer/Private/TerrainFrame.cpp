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

// LOD 블록 blockCount개의 float4 원소 수다.
uint64 TerrainLodElementCount(const RenderTerrainTable& table, usize blockCount) noexcept {
    const uint64 floats = static_cast<uint64>(table.LodCellCount()) * blockCount;
    return (floats + TerrainLodCellsPerElement - 1) / TerrainLodCellsPerElement;
}

} // namespace

uint64 TerrainFrameElementCount(const RenderTerrainTable& table, usize blockCount) noexcept {
    uint64 recordCount = 0;
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        recordCount += table.IsRowAlive(row) && table.GpuRow(row) != NoTerrainGpuRow &&
                               table.LodCell(row) != NoTerrainLodCell
                           ? 1u
                           : 0u;
    }

    // 그릴 행이 없으면 LOD 영역도 없다.
    return recordCount == 0
               ? 0
               : TerrainLodElementCount(table, blockCount) + recordCount * TerrainRecordFloat4Count;
}

Result<void> BuildTerrainFrame(const RenderTerrainTable& table,
                               Span<const Span<const float>> lodBlocks, uint32 maxElements,
                               TerrainFrame& out) noexcept {
    out.Clear();
    const uint32 cells = table.LodCellCount();
    out.lodCellCount = cells;
    const uint64 elements = TerrainFrameElementCount(table, lodBlocks.Size());
    if (elements == 0) {
        return ResetTerrainRecords(table.RowCount(), out.recordOfRow);
    }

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

    out.lodElementCount = static_cast<uint32>(TerrainLodElementCount(table, lodBlocks.Size()));
    for (uint32 element = 0; element < out.lodElementCount; ++element) {
        out.data[element] = {TerrainMissingLod, TerrainMissingLod, TerrainMissingLod,
                             TerrainMissingLod};
    }

    for (usize number = 0; number < lodBlocks.Size(); ++number) {
        const Span<const float> block = lodBlocks[number];
        const usize copied = block.Size() < cells ? block.Size() : cells;
        for (usize cell = 0; cell < copied; ++cell) {
            const usize index = number * cells + cell;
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
