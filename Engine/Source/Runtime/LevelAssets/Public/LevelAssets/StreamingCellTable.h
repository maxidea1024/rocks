#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <LevelAssets/HlodCellSource.h>
#include <LevelAssets/StreamingCellDataRow.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssets/StreamingCellRow.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <WorldBody/WorldBodyTypes.h>

namespace rocks {

// 쿠킹한 스트리밍 레벨의 셀 표다(Docs/Design/WorldStreaming 3.12절). 셀 수만큼 저장 필드가 늘지
// 않도록 숫자는 묶음 배열로, 목록은 모든 셀의 것을 이은 배열로 둔다. 레벨 쿠킹만 만들고, 읽는 쪽은
// ReadStreamingCell로 셀 하나를 꺼낸다.
//
// 배열은 셀 순으로 이어지고 셀의 몫은 StreamingCellRow의 구간이다. 같은 타입 행과 같은 참조는
// 하나만 두고 번호로 가리킨다.
ROCKS_STRUCT()
struct StreamingCellTable {
    ROCKS_GENERATED_BODY()

    explicit StreamingCellTable(Allocator& allocator) noexcept
        : cells(allocator), names(allocator), layers(allocator), types(allocator),
          typeIndices(allocator), subobjects(allocator), subobjectIndices(allocator),
          assets(allocator), assetIndices(allocator), softIndices(allocator),
          textureIndices(allocator), bulks(allocator), dataRows(allocator), dataEntities(allocator),
          dataSubPaths(allocator), dataHashes(allocator), dataTypes(allocator),
          hlodActors(allocator), hlodSourceCells(allocator) {
    }

    bool IsEmpty() const noexcept {
        return cells.IsEmpty();
    }

    // 셀 수다.
    usize Size() const noexcept {
        return cells.Size();
    }

    ROCKS_PROPERTY(Packed, MaxElements = 1048576) Array<StreamingCellRow> cells;
    // 셀 이름이다(셀과 같은 수).
    ROCKS_PROPERTY(MaxElements = 1048576) Array<String> names;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<uint16> layers;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<WorldBodyType> types;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<uint32> typeIndices;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<WorldBodySubobject> subobjects;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<uint32> subobjectIndices;
    // 세 번호 배열(assetIndices, softIndices, textureIndices)이 함께 가리키는 참조다.
    ROCKS_PROPERTY(MaxElements = 16777216) Array<SoftObjectRef<>> assets;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<uint32> assetIndices;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<uint32> softIndices;
    ROCKS_PROPERTY(MaxElements = 16777216) Array<uint32> textureIndices;
    // 비지 않은 bulk 참조다. 셀마다 본문, 데이터 행, navigation, 조명, 벽돌 순이다. 패키지 저장이
    // bulk 번호를 다시 매기므로 번호를 다른 배열로 옮겨 적지 않는다.
    ROCKS_PROPERTY(MaxElements = 16777216) Array<BulkDataRef> bulks;
    ROCKS_PROPERTY(Packed, MaxElements = 1048576) Array<StreamingCellDataRow> dataRows;
    // dataRows와 같은 수의 나머지 칸이다(LevelComponentData의 entity, subPath, hash).
    ROCKS_PROPERTY(MaxElements = 1048576) Array<Guid> dataEntities;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<String> dataSubPaths;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<ContentHash> dataHashes;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<Guid> dataTypes;
    // HLOD 셀이 대신하는 셀이다(StreamingCellRecord::hlodSources의 actor와 sourceCell, 같은 수).
    ROCKS_PROPERTY(MaxElements = 1048576) Array<Guid> hlodActors;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint32> hlodSourceCells;
};

// table의 짝과 번호를 본다: 배열 길이의 짝, 셀 순으로 빈틈없이 이은 구간, 모든 번호의 범위, 비지
// 않은 bulks와 그 항목이 한 번씩 순서대로 쓰이는지다. 어긋나면 첫 어긋남을 Error 로그(level, 셀)로
// 알리고 CorruptData다. 레벨을 읽은 쪽이 셀을 꺼내기 전에 한 번 부른다.
//
// 사용 예:
//   if (auto checked = CheckStreamingCellTable(level.streamingCells, levelId); !checked) {
//       return checked;
//   }
ROCKS_LEVELASSETS_API Result<void> CheckStreamingCellTable(const StreamingCellTable& table,
                                                           AssetId level) noexcept;

// index 셀의 hlodSources를 out에 덮어쓴다. 셀을 통째로 꺼내지 않는 쪽(셀 목록을 만드는 곳)이
// 부른다. 오류: index가 셀 수를 넘으면 InvalidArgument, 셀의 구간이 배열을 넘으면 CorruptData, 할당
// 실패.
//
// 사용 예:
//   if (auto read = ReadStreamingCellSources(table, index, info.hlodSources); !read) { ... }
ROCKS_LEVELASSETS_API Result<void> ReadStreamingCellSources(const StreamingCellTable& table,
                                                            usize index,
                                                            Array<HlodCellSource>& out) noexcept;

// index 셀을 꺼내 out에 덮어쓴다. 오류: index가 셀 수를 넘으면 InvalidArgument, 셀의 구간이나
// 번호가 배열을 넘으면 CorruptData, 할당 실패. 실패하면 out의 값은 정해지지 않는다.
//
// 사용 예:
//   StreamingCellRecord cell(allocator);
//   if (auto read = ReadStreamingCell(level.streamingCells, index, cell); !read) { ... }
ROCKS_LEVELASSETS_API Result<void> ReadStreamingCell(const StreamingCellTable& table, usize index,
                                                     StreamingCellRecord& out) noexcept;

} // namespace rocks
