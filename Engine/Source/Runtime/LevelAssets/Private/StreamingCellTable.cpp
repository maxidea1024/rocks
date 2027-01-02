#include <LevelAssets/StreamingCellTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr LogCategory LogStreamingCellTable{"LevelAssets"};

Result<void> StreamingCellTableCorrupt(AssetId level, usize cell, StringView reason) noexcept {
    Log::Error(LogStreamingCellTable,
               "Level {Level} streaming cell table is corrupt at cell {Cell}: {Reason}",
               level.value, cell, reason);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 구간이 배열 안인지다.
bool Fits(const StreamingCellRange& range, usize size) noexcept {
    return range.first <= size && range.count <= size - range.first;
}

// 구간이 앞 셀의 끝(next)에서 이어지고 배열 안인지다. 맞으면 next를 이 구간의 끝으로 옮긴다.
bool Follows(const StreamingCellRange& range, usize size, usize& next) noexcept {
    if (range.first != next || !Fits(range, size)) {
        return false;
    }

    next += range.count;
    return true;
}

bool AllBelow(const Array<uint32>& indices, usize size) noexcept {
    for (const uint32 index : indices) {
        if (index >= size) {
            return false;
        }
    }

    return true;
}

// 번호가 없거나 다음에 쓸 bulk인지다.
bool TakesNextBulk(uint32 bulk, usize& next) noexcept {
    if (bulk == StreamingCellRow::NoBulk) {
        return true;
    }

    if (bulk != next) {
        return false;
    }

    ++next;
    return true;
}

// bulk 번호의 참조를 out에 둔다. 번호가 배열을 넘으면 거짓이다.
bool ReadBulkReference(const StreamingCellTable& table, uint32 bulk, BulkDataRef& out) noexcept {
    if (bulk == StreamingCellRow::NoBulk) {
        out = BulkDataRef{};
        return true;
    }

    if (bulk >= table.bulks.Size()) {
        return false;
    }

    out = table.bulks[bulk];
    return true;
}

// 구간의 번호가 가리키는 행을 out에 복사한다.
template <class Row>
Result<void> ReadRows(const Array<Row>& rows, const Array<uint32>& indices,
                      const StreamingCellRange& range, Array<Row>& out) noexcept {
    out.Clear();
    if (!Fits(range, indices.Size())) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.TryReserve(range.count); !reserved) {
        return reserved;
    }

    for (usize offset = 0; offset < range.count; ++offset) {
        const uint32 index = indices[range.first + offset];
        if (index >= rows.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)out.TryPushBack(rows[index]);
    }

    return Result<void>::Success();
}

// 구간의 번호가 가리키는 참조를 out에 복사한다.
Result<void> ReadReferences(const StreamingCellTable& table, const Array<uint32>& indices,
                            const StreamingCellRange& range, Array<SoftObjectRef<>>& out) noexcept {
    out.Clear();
    if (!Fits(range, indices.Size())) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.TryReserve(range.count); !reserved) {
        return reserved;
    }

    for (usize offset = 0; offset < range.count; ++offset) {
        const uint32 index = indices[range.first + offset];
        if (index >= table.assets.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto copied = table.assets[index].TryClone(out.GetAllocator());
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        (void)out.TryPushBack(Move(copied.Value()));
    }

    return Result<void>::Success();
}

Result<void> ReadDataRows(const StreamingCellTable& table, const StreamingCellRange& range,
                          Array<LevelComponentData>& out) noexcept {
    out.Clear();
    if (!Fits(range, table.dataRows.Size()) || !Fits(range, table.dataEntities.Size()) ||
        !Fits(range, table.dataSubPaths.Size()) || !Fits(range, table.dataHashes.Size())) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.TryReserve(range.count); !reserved) {
        return reserved;
    }

    for (usize index = range.first; index < usize{range.first} + range.count; ++index) {
        const StreamingCellDataRow& row = table.dataRows[index];
        LevelComponentData data(out.GetAllocator());
        if (row.type >= table.dataTypes.Size() || !ReadBulkReference(table, row.data, data.data)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto copied = data.subPath.TryAssign(table.dataSubPaths[index].View()); !copied) {
            return copied;
        }

        data.entity = table.dataEntities[index];
        data.type = table.dataTypes[row.type];
        data.codec = row.codec;
        data.rawBytes = row.rawBytes;
        data.hash = table.dataHashes[index];
        (void)out.TryPushBack(Move(data));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CheckStreamingCellTable(const StreamingCellTable& table, AssetId level) noexcept {
    const usize count = table.cells.Size();
    const usize rows = table.dataRows.Size();
    if (table.names.Size() != count) {
        return StreamingCellTableCorrupt(level, 0, "the name count differs from the cell count");
    }

    if (table.dataEntities.Size() != rows || table.dataSubPaths.Size() != rows ||
        table.dataHashes.Size() != rows) {
        return StreamingCellTableCorrupt(level, 0, "the component data columns differ in length");
    }

    if (!AllBelow(table.typeIndices, table.types.Size()) ||
        !AllBelow(table.subobjectIndices, table.subobjects.Size()) ||
        !AllBelow(table.assetIndices, table.assets.Size()) ||
        !AllBelow(table.softIndices, table.assets.Size()) ||
        !AllBelow(table.textureIndices, table.assets.Size()) ||
        !AllBelow(table.hlodSourceCells, count)) {
        return StreamingCellTableCorrupt(level, 0, "an index is out of range");
    }

    if (table.hlodActors.Size() != table.hlodSourceCells.Size()) {
        return StreamingCellTableCorrupt(level, 0, "the HLOD source columns differ in length");
    }

    for (const BulkDataRef& bulk : table.bulks) {
        if (bulk.IsEmpty()) {
            return StreamingCellTableCorrupt(level, 0, "a bulk reference is empty");
        }
    }

    usize layers = 0;
    usize types = 0;
    usize subobjects = 0;
    usize assets = 0;
    usize soft = 0;
    usize textures = 0;
    usize data = 0;
    usize sources = 0;
    usize bulk = 0;
    for (usize index = 0; index < count; ++index) {
        const StreamingCellRow& cell = table.cells[index];
        if (!Follows(cell.layers, table.layers.Size(), layers) ||
            !Follows(cell.types, table.typeIndices.Size(), types) ||
            !Follows(cell.subobjects, table.subobjectIndices.Size(), subobjects) ||
            !Follows(cell.assets, table.assetIndices.Size(), assets) ||
            !Follows(cell.softReferences, table.softIndices.Size(), soft) ||
            !Follows(cell.textures, table.textureIndices.Size(), textures) ||
            !Follows(cell.dataRows, rows, data) ||
            !Follows(cell.hlodSources, table.hlodActors.Size(), sources)) {
            return StreamingCellTableCorrupt(level, index, "a list does not follow the last cell");
        }

        bool ordered = TakesNextBulk(cell.body, bulk);
        for (usize row = cell.dataRows.first; ordered && row < data; ++row) {
            if (table.dataRows[row].type >= table.dataTypes.Size()) {
                return StreamingCellTableCorrupt(level, index, "a component data type is missing");
            }

            ordered = TakesNextBulk(table.dataRows[row].data, bulk);
        }

        if (!ordered || !TakesNextBulk(cell.navigationData, bulk) ||
            !TakesNextBulk(cell.lightingPart, bulk) || !TakesNextBulk(cell.lightingVolume, bulk) ||
            bulk > table.bulks.Size()) {
            return StreamingCellTableCorrupt(level, index, "the bulk references are out of order");
        }
    }

    if (layers != table.layers.Size() || types != table.typeIndices.Size() ||
        subobjects != table.subobjectIndices.Size() || assets != table.assetIndices.Size() ||
        soft != table.softIndices.Size() || textures != table.textureIndices.Size() ||
        data != rows || sources != table.hlodActors.Size() || bulk != table.bulks.Size()) {
        return StreamingCellTableCorrupt(level, count, "rows are left after the last cell");
    }

    return Result<void>::Success();
}

Result<void> ReadStreamingCellSources(const StreamingCellTable& table, usize index,
                                      Array<HlodCellSource>& out) noexcept {
    if (index >= table.cells.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.Clear();
    const StreamingCellRange& range = table.cells[index].hlodSources;
    if (!Fits(range, table.hlodActors.Size()) || !Fits(range, table.hlodSourceCells.Size())) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.TryReserve(range.count); !reserved) {
        return reserved;
    }

    for (usize row = range.first; row < usize{range.first} + range.count; ++row) {
        (void)out.TryPushBack(HlodCellSource{table.hlodActors[row], table.hlodSourceCells[row]});
    }

    return Result<void>::Success();
}

Result<void> ReadStreamingCell(const StreamingCellTable& table, usize index,
                               StreamingCellRecord& out) noexcept {
    if (index >= table.cells.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StreamingCellRow& cell = table.cells[index];
    if (index >= table.names.Size() || !Fits(cell.layers, table.layers.Size()) ||
        !ReadBulkReference(table, cell.body, out.body) ||
        !ReadBulkReference(table, cell.navigationData, out.navigationData) ||
        !ReadBulkReference(table, cell.lightingPart, out.lightingPart) ||
        !ReadBulkReference(table, cell.lightingVolume, out.lightingVolume)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.grid = cell.grid;
    out.spatial = cell.spatial;
    out.hierarchyLevel = cell.hierarchyLevel;
    out.x = cell.x;
    out.y = cell.y;
    out.z = cell.z;
    out.cellMin = cell.cellMin;
    out.cellMax = cell.cellMax;
    out.contentMin = cell.contentMin;
    out.contentMax = cell.contentMax;
    out.priority = cell.priority;
    out.blockOnSlowStreaming = cell.blockOnSlowStreaming;
    out.clientOnlyVisible = cell.clientOnlyVisible;
    out.hlod = cell.hlod;
    out.baseNavigation = cell.baseNavigation;
    out.objectCount = cell.objectCount;
    out.actorCount = cell.actorCount;
    out.bodyCodec = cell.bodyCodec;
    out.bodyRawBytes = cell.bodyRawBytes;
    out.navigationCodec = cell.navigationCodec;
    out.navigationRawBytes = cell.navigationRawBytes;
    out.lightingCodec = cell.lightingCodec;
    out.lightingRawBytes = cell.lightingRawBytes;
    if (auto named = out.name.TryAssign(table.names[index].View()); !named) {
        return named;
    }

    out.layers.Clear();
    if (auto copied =
            out.layers.TryAppend(table.layers.View().Slice(cell.layers.first, cell.layers.count));
        !copied) {
        return copied;
    }

    if (auto read = ReadRows(table.types, table.typeIndices, cell.types, out.bodyTypes); !read) {
        return read;
    }

    if (auto read =
            ReadRows(table.subobjects, table.subobjectIndices, cell.subobjects, out.bodySubobjects);
        !read) {
        return read;
    }

    if (auto read = ReadReferences(table, table.assetIndices, cell.assets, out.assets); !read) {
        return read;
    }

    if (auto read =
            ReadReferences(table, table.softIndices, cell.softReferences, out.softReferences);
        !read) {
        return read;
    }

    if (auto read =
            ReadReferences(table, table.textureIndices, cell.textures, out.lightingTextures);
        !read) {
        return read;
    }

    if (auto read = ReadDataRows(table, cell.dataRows, out.componentData); !read) {
        return read;
    }

    return ReadStreamingCellSources(table, index, out.hlodSources);
}

} // namespace rocks
