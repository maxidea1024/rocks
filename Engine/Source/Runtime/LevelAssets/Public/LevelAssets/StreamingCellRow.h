#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>
#include <LevelAssets/StreamingCellRange.h>
#include <Meta/Annotations.h>
#include <WorldBody/WorldBodyTypes.h>

namespace rocks {

// 셀 표에서 셀 하나의 숫자 칸이다(Docs/Design/WorldStreaming 3.12.3절). StreamingCellTable::cells의
// 원소이고 묶어 저장하므로 숫자만 둔다. 뜻은 StreamingCellRecord의 같은 이름 필드와 같다.
ROCKS_STRUCT()
struct StreamingCellRow {
    ROCKS_GENERATED_BODY()

    // bulk가 없다는 번호다.
    static constexpr uint32 NoBulk = NumericLimits<uint32>::Max();

    ROCKS_PROPERTY() uint16 grid = 0;
    ROCKS_PROPERTY() bool spatial = true;
    ROCKS_PROPERTY() uint8 hierarchyLevel = 0;
    ROCKS_PROPERTY() int64 x = 0;
    ROCKS_PROPERTY() int64 y = 0;
    ROCKS_PROPERTY() int64 z = 0;
    ROCKS_PROPERTY() Vec3d cellMin {};
    ROCKS_PROPERTY() Vec3d cellMax {};
    ROCKS_PROPERTY() Vec3d contentMin {};
    ROCKS_PROPERTY() Vec3d contentMax {};
    ROCKS_PROPERTY() int32 priority = 0;
    ROCKS_PROPERTY() bool blockOnSlowStreaming = false;
    ROCKS_PROPERTY() bool clientOnlyVisible = false;
    ROCKS_PROPERTY() bool hlod = false;
    ROCKS_PROPERTY() bool baseNavigation = true;
    ROCKS_PROPERTY() uint32 objectCount = 0;
    ROCKS_PROPERTY() uint32 actorCount = 0;

    // StreamingCellTable::bulks의 자리다. 없으면 NoBulk다.
    ROCKS_PROPERTY() uint32 body = NoBulk;
    ROCKS_PROPERTY() uint32 navigationData = NoBulk;
    ROCKS_PROPERTY() uint32 lightingPart = NoBulk;
    ROCKS_PROPERTY() uint32 lightingVolume = NoBulk;
    ROCKS_PROPERTY() WorldBodyCodec bodyCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY() WorldBodyCodec navigationCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY() WorldBodyCodec lightingCodec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 bodyRawBytes = 0;
    ROCKS_PROPERTY() uint64 navigationRawBytes = 0;
    ROCKS_PROPERTY() uint64 lightingRawBytes = 0;

    // StreamingCellTable의 이은 배열에서 이 셀의 몫이다. 차례로 layers, typeIndices,
    // subobjectIndices, assetIndices, softIndices, textureIndices, dataRows, hlodActors다.
    ROCKS_PROPERTY() StreamingCellRange layers {};
    ROCKS_PROPERTY() StreamingCellRange types {};
    ROCKS_PROPERTY() StreamingCellRange subobjects {};
    ROCKS_PROPERTY() StreamingCellRange assets {};
    ROCKS_PROPERTY() StreamingCellRange softReferences {};
    ROCKS_PROPERTY() StreamingCellRange textures {};
    ROCKS_PROPERTY() StreamingCellRange dataRows {};
    ROCKS_PROPERTY() StreamingCellRange hlodSources {};
};

} // namespace rocks
