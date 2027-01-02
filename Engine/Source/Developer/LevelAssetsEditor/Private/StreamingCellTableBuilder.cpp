#include "StreamingCellTableBuilder.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Meta/TypeSchema.h>

namespace rocks::level_detail {

namespace {

// 배열에 이미 있는 행의 자리를 찾는다. 같은 key의 행이 여럿일 수 있어 자리를 사슬로 잇는다.
class FirstSeenRows {
public:
    explicit FirstSeenRows(Allocator& allocator) noexcept : heads_(allocator), next_(allocator) {
    }

    // key의 행 가운데 equal(자리)이 참인 자리다. 없으면 End다.
    template <class Equal>
    uint32 Find(const Guid& key, Equal&& equal) const noexcept {
        const uint32* head = heads_.Find(key);
        uint32 row = head != nullptr ? *head : End;
        while (row != End && !equal(row)) {
            row = next_[row];
        }

        return row;
    }

    // 배열 끝에 더한 행을 key에 잇는다. 행은 배열 순서대로 모두 더한다.
    Result<void> Add(const Guid& key) noexcept {
        const uint32 row = static_cast<uint32>(next_.Size());
        const uint32* head = heads_.Find(key);
        if (auto pushed = next_.TryPushBack(head != nullptr ? *head : End); !pushed) {
            return pushed;
        }

        auto assigned = heads_.InsertOrAssign(key, row);
        return assigned ? Result<void>::Success() : Result<void>::Failure(assigned.Error());
    }

    static constexpr uint32 End = NumericLimits<uint32>::Max();

private:
    HashMap<Guid, uint32> heads_;
    Array<uint32> next_;
};

class StreamingCellTableBuilder {
public:
    StreamingCellTableBuilder(Allocator& allocator, StreamingCellTable& table) noexcept
        : table_(table), types_(allocator), subobjects_(allocator), assets_(allocator),
          dataTypes_(allocator) {
    }

    Result<void> Add(StreamingCellRecord& cell) noexcept {
        StreamingCellRow row;
        CopyNumbers(cell, row);
        // bulk는 셀마다 본문, 데이터 행, navigation, 조명, 벽돌 순이다.
        if (auto added = AddBulk(cell.body, row.body); !added) {
            return added;
        }

        if (auto added = AddDataRows(cell.componentData, row.dataRows); !added) {
            return added;
        }

        if (auto added = AddBulk(cell.navigationData, row.navigationData); !added) {
            return added;
        }

        if (auto added = AddBulk(cell.lightingPart, row.lightingPart); !added) {
            return added;
        }

        if (auto added = AddBulk(cell.lightingVolume, row.lightingVolume); !added) {
            return added;
        }

        if (auto opened = OpenRange(table_.layers.Size(), cell.layers.Size(), row.layers);
            !opened) {
            return opened;
        }

        if (auto copied = table_.layers.TryAppend(cell.layers.View()); !copied) {
            return copied;
        }

        if (auto added = AddTypes(cell.bodyTypes, row.types); !added) {
            return added;
        }

        if (auto added = AddSubobjects(cell.bodySubobjects, row.subobjects); !added) {
            return added;
        }

        if (auto added = AddReferences(cell.assets, table_.assetIndices, row.assets); !added) {
            return added;
        }

        if (auto added = AddReferences(cell.softReferences, table_.softIndices, row.softReferences);
            !added) {
            return added;
        }

        if (auto added = AddReferences(cell.lightingTextures, table_.textureIndices, row.textures);
            !added) {
            return added;
        }

        if (auto added = AddSources(cell.hlodSources, row.hlodSources); !added) {
            return added;
        }

        if (auto named = table_.names.TryPushBack(Move(cell.name)); !named) {
            return named;
        }

        return table_.cells.TryPushBack(row);
    }

private:
    static void CopyNumbers(const StreamingCellRecord& cell, StreamingCellRow& row) noexcept {
        row.grid = cell.grid;
        row.spatial = cell.spatial;
        row.hierarchyLevel = cell.hierarchyLevel;
        row.x = cell.x;
        row.y = cell.y;
        row.z = cell.z;
        row.cellMin = cell.cellMin;
        row.cellMax = cell.cellMax;
        row.contentMin = cell.contentMin;
        row.contentMax = cell.contentMax;
        row.priority = cell.priority;
        row.blockOnSlowStreaming = cell.blockOnSlowStreaming;
        row.clientOnlyVisible = cell.clientOnlyVisible;
        row.hlod = cell.hlod;
        row.baseNavigation = cell.baseNavigation;
        row.objectCount = cell.objectCount;
        row.actorCount = cell.actorCount;
        row.bodyCodec = cell.bodyCodec;
        row.bodyRawBytes = cell.bodyRawBytes;
        row.navigationCodec = cell.navigationCodec;
        row.navigationRawBytes = cell.navigationRawBytes;
        row.lightingCodec = cell.lightingCodec;
        row.lightingRawBytes = cell.lightingRawBytes;
    }

    // first 뒤에 count개를 더할 구간이다.
    static Result<void> OpenRange(usize first, usize count, StreamingCellRange& range) noexcept {
        if (first > MaxArrayElements || count > MaxArrayElements - first) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        range.first = static_cast<uint32>(first);
        range.count = static_cast<uint32>(count);
        return Result<void>::Success();
    }

    Result<void> AddBulk(const BulkDataRef& bulk, uint32& index) noexcept {
        if (bulk.IsEmpty()) {
            index = StreamingCellRow::NoBulk;
            return Result<void>::Success();
        }

        index = static_cast<uint32>(table_.bulks.Size());
        return table_.bulks.TryPushBack(bulk);
    }

    Result<void> AddTypes(const Array<WorldBodyType>& rows, StreamingCellRange& range) noexcept {
        if (auto opened = OpenRange(table_.typeIndices.Size(), rows.Size(), range); !opened) {
            return opened;
        }

        for (const WorldBodyType& type : rows) {
            uint32 index = types_.Find(type.type, [&](uint32 row) noexcept {
                const WorldBodyType& known = table_.types[row];
                return known.schemaVersion == type.schemaVersion &&
                       known.classDefaults == type.classDefaults;
            });
            if (index == FirstSeenRows::End) {
                index = static_cast<uint32>(table_.types.Size());
                if (auto pushed = table_.types.TryPushBack(type); !pushed) {
                    return pushed;
                }

                if (auto added = types_.Add(type.type); !added) {
                    return added;
                }
            }

            if (auto pushed = table_.typeIndices.TryPushBack(index); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddSubobjects(const Array<WorldBodySubobject>& rows,
                               StreamingCellRange& range) noexcept {
        if (auto opened = OpenRange(table_.subobjectIndices.Size(), rows.Size(), range); !opened) {
            return opened;
        }

        for (const WorldBodySubobject& subobject : rows) {
            uint32 index = subobjects_.Find(subobject.subobject, [&](uint32 row) noexcept {
                const WorldBodySubobject& known = table_.subobjects[row];
                return known.owner == subobject.owner && known.defaults == subobject.defaults;
            });
            if (index == FirstSeenRows::End) {
                index = static_cast<uint32>(table_.subobjects.Size());
                if (auto pushed = table_.subobjects.TryPushBack(subobject); !pushed) {
                    return pushed;
                }

                if (auto added = subobjects_.Add(subobject.subobject); !added) {
                    return added;
                }
            }

            if (auto pushed = table_.subobjectIndices.TryPushBack(index); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddReferences(Array<SoftObjectRef<>>& references, Array<uint32>& indices,
                               StreamingCellRange& range) noexcept {
        if (auto opened = OpenRange(indices.Size(), references.Size(), range); !opened) {
            return opened;
        }

        for (SoftObjectRef<>& reference : references) {
            const Guid key = reference.asset.value;
            uint32 index = assets_.Find(
                key, [&](uint32 row) noexcept { return table_.assets[row] == reference; });
            if (index == FirstSeenRows::End) {
                index = static_cast<uint32>(table_.assets.Size());
                if (auto pushed = table_.assets.TryPushBack(Move(reference)); !pushed) {
                    return pushed;
                }

                if (auto added = assets_.Add(key); !added) {
                    return added;
                }
            }

            if (auto pushed = indices.TryPushBack(index); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddDataRows(Array<LevelComponentData>& rows, StreamingCellRange& range) noexcept {
        if (auto opened = OpenRange(table_.dataRows.Size(), rows.Size(), range); !opened) {
            return opened;
        }

        for (LevelComponentData& data : rows) {
            if (!data.head.IsEmpty()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            StreamingCellDataRow row;
            row.codec = data.codec;
            row.rawBytes = data.rawBytes;
            if (auto added = AddBulk(data.data, row.data); !added) {
                return added;
            }

            row.type = dataTypes_.Find(data.type, [](uint32) noexcept { return true; });
            if (row.type == FirstSeenRows::End) {
                row.type = static_cast<uint32>(table_.dataTypes.Size());
                if (auto pushed = table_.dataTypes.TryPushBack(data.type); !pushed) {
                    return pushed;
                }

                if (auto added = dataTypes_.Add(data.type); !added) {
                    return added;
                }
            }

            if (!table_.dataRows.TryPushBack(row) ||
                !table_.dataEntities.TryPushBack(data.entity) ||
                !table_.dataSubPaths.TryPushBack(Move(data.subPath)) ||
                !table_.dataHashes.TryPushBack(data.hash)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddSources(const Array<HlodCellSource>& sources,
                            StreamingCellRange& range) noexcept {
        if (auto opened = OpenRange(table_.hlodActors.Size(), sources.Size(), range); !opened) {
            return opened;
        }

        for (const HlodCellSource& source : sources) {
            if (!table_.hlodActors.TryPushBack(source.actor) ||
                !table_.hlodSourceCells.TryPushBack(source.sourceCell)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    StreamingCellTable& table_;
    FirstSeenRows types_;
    FirstSeenRows subobjects_;
    FirstSeenRows assets_;
    FirstSeenRows dataTypes_;
};

} // namespace

Result<void> BuildStreamingCellTable(Array<StreamingCellRecord>& cells,
                                     StreamingCellTable& out) noexcept {
    out = StreamingCellTable(out.cells.GetAllocator());
    if (!out.cells.TryReserve(cells.Size()) || !out.names.TryReserve(cells.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    StreamingCellTableBuilder builder(out.cells.GetAllocator(), out);
    for (StreamingCellRecord& cell : cells) {
        if (auto added = builder.Add(cell); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
