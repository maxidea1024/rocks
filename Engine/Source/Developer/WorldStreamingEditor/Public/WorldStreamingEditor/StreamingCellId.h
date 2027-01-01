#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreamingEditor/StreamingCellPlacement.h>
#include <WorldStreamingEditor/StreamingCellPlan.h>

// 스트리밍 셀의 id다(Docs/Design/Hlod 5.2절). 셀 번호는 다른 셀이 생기거나 없어져도 밀리므로,
// 굽기와 쿠킹처럼 서로 다른 때에 같은 셀을 알아봐야 하는 일은 이 id를 쓴다. 런타임은 모른다.
namespace rocks {

// HLOD 격자가 아닌 보통 격자의 단계 값이다.
inline constexpr uint8 SourceCellHlodStage = 255;

// id를 정하는 값이다. 하나라도 다르면 다른 셀이다.
struct StreamingCellIdentity {
    // 격자 이름이다(NamePool에서 얻은 표기). 대소문자는 가리지 않는다. 비면 주 격자의 기본
    // 이름이다(DefaultStreamingGridName).
    StringView grid;
    int32 cellSize = 0;
    Vec3d origin{};
    bool is2D = true;
    // 거짓이면 공간 밖 셀이고 placement는 나누기가 준 값(NonSpatialHierarchyLevel, 0)이다.
    bool spatial = true;
    // HLOD 단계다(0부터). 보통 셀은 SourceCellHlodStage다.
    uint8 hlodStage = SourceCellHlodStage;
    StreamingCellPlacement placement;
    // 셀의 월드 층 에셋이다. 차례는 뜻이 없고 겹치지 않는다.
    Span<const AssetId> layers;
};

// 셀의 id다. 같은 값이면 어느 컴퓨터, 어느 실행에서나 같다. 오류: 할당 실패.
//
// 사용 예(나눈 셀 하나):
//   StreamingCellIdentity identity;
//   identity.grid = gridName;
//   identity.cellSize = grid.cellSize;
//   identity.origin = grid.origin;
//   identity.is2D = grid.is2D;
//   identity.spatial = cell.spatial;
//   identity.placement = cell.placement;
//   identity.layers = layerAssets;
//   auto id = StreamingCellId(allocator, identity);
ROCKS_WORLDSTREAMINGEDITOR_API Result<Guid>
StreamingCellId(Allocator& allocator, const StreamingCellIdentity& identity) noexcept;

// settings로 나눈 셀 cell의 id다. names는 격자 이름의 pool이고, hlodStage는 보통 셀이면
// SourceCellHlodStage다. 오류: 할당 실패, 격자 이름 읽기 실패.
ROCKS_WORLDSTREAMINGEDITOR_API Result<Guid>
StreamingCellPlanId(Allocator& allocator, NamePool& names, const WorldStreamingSettings& settings,
                    const StreamingCellPlan& cell, uint8 hlodStage) noexcept;

} // namespace rocks
