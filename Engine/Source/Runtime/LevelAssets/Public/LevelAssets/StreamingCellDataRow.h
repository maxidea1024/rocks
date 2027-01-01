#pragma once

#include <Base/Compiler.h>
#include <LevelAssets/StreamingCellRow.h>
#include <Meta/Annotations.h>
#include <WorldBody/WorldBodyTypes.h>

namespace rocks {

// 셀 표에서 리플렉션 밖 데이터 행 하나의 숫자 칸이다(Docs/Design/WorldStreaming 3.12.3절).
// StreamingCellTable::dataRows의 원소이고, 나머지 칸은 표의 data* 배열에서 같은 자리에 있다.
ROCKS_STRUCT()
struct StreamingCellDataRow {
    ROCKS_GENERATED_BODY()

    // StreamingCellTable::dataTypes의 자리다.
    ROCKS_PROPERTY() uint32 type = 0;
    // StreamingCellTable::bulks의 자리다. 0 byte 행은 StreamingCellRow::NoBulk다.
    ROCKS_PROPERTY() uint32 data = StreamingCellRow::NoBulk;
    ROCKS_PROPERTY() WorldBodyCodec codec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 rawBytes = 0;
};

} // namespace rocks
