#pragma once

#include "LevelRecode.h"

#include <Core/Hash/ContentHash.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssets/WorldLayerType.h>

namespace rocks::level_detail {

// 레벨의 콘텐츠 해시가 보는 쿠킹 값이다.
struct LevelContent {
    const LevelBodyEncodeResult& main;
    // 다른 레벨의 대상을 가리키는 본문 값마다의 행이다.
    Span<const LevelEntityLevel> entities;
    Span<const WorldLayerType> layerTypes;
    // 셀과 그 본문이다(같은 순서와 수).
    Span<const StreamingCellRecord> cells;
    Span<const LevelRecodePart> parts;
};

// 서버와 클라이언트가 같아야 하는 내용의 해시다(Docs/Design/GameNetworking 6.69절). 주 본문과 모든
// 셀의 본문, 그 지문 표, 셀이 언제 켜지는지를 넣는다. 화면과 지역 계산에만 쓰는 것(component
// 데이터, 조명, navigation, 셀의 상자·우선순위·이름)은 넣지 않는다. 먼 거리에서 대신 그리는
// 셀(hlod)도 넣지 않는다. 서버는 그 셀을 쿠킹하지 않는다. 압축하기 전의 byte를 보므로 쿠킹 대상이
// 달라도 같다. 오류: cells와 parts의 수가 다르면 InvalidArgument.
ROCKS_LEVELASSETSEDITOR_API Result<ContentHash>
HashLevelContent(const LevelContent& content) noexcept;

} // namespace rocks::level_detail
