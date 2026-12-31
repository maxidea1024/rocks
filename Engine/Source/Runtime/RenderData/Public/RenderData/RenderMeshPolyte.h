#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <PolyteData/PolyteTables.h>
#include <RenderData/RenderStreamSource.h>

// 렌더 메시의 Polyte 기술이다(Docs/Design/Polyte 4.1절). 다리 층(WorldIntegration)이 쿠킹한
// 데이터로 만들고, 렌더러가 page와 표로 올린다.
//
// 사용 예:
//   render::RenderMeshPolyteDesc polyte;
//   polyte.counts = cooked.TableCounts();
//   polyte.tables = tableBytes;
//   polyte.pageBytes = pageSizes;     // page마다의 byte 수
//   polyte.rootPages = rootBytes;     // 루트 page를 차례로 이어 붙인 것
//   polyte.source = &source;          // part = page 번호(루트 page 뒤부터 읽는다)
//   mesh.polyte = &polyte;
namespace rocks::render {

// uvDensities가 섹션마다 갖는 UV 채널 수다.
inline constexpr uint32 RenderMeshPolyteUvChannels = 4;

struct RenderMeshPolyteDesc {
    // tables의 크기와 구성이다(PolyteTablesView::Open).
    PolyteTableCounts counts;
    // cluster가 쓰는 섹션 수다. 렌더 메시의 섹션 수와 같다.
    uint32 sectionCount = 0;
    // 위치 격자의 간격은 2^-positionPrecision cm다.
    int32 positionPrecision = 0;
    uint32 normalBits = 0;
    uint32 tangentBits = 0;
    uint32 texCoordChannels = 0;
    bool colors = false;
    // voxel cluster가 하나라도 있다. 하나도 없는 장면은 voxel을 그리는 pass를 두지 않는다.
    bool voxels = false;
    // 렌더 메시(대체 메시)가 원래 표면에서 벗어난 거리의 상한(cm)이다. 줄이지 않았으면 0이다. 광선
    // 추적 그림자가 뒷면을 지나칠 거리를 정한다(Docs/Design/RayScene 7.3.1절).
    float fallbackError = 0.0f;
    // 섹션마다 UV 채널 RenderMeshPolyteUvChannels개의 밀도(UV 1이 덮는 cm)다. 0이면 모른다. 비어
    // 있으면 모두 모르는 것이고, 변위가 읽는 텍스처를 가장 자세한 mip에서 읽는다(9.2절).
    Span<const float> uvDensities;
    // little-endian uint32 배열의 byte다. 배열은 모두 추가를 적용할 때 복사한다.
    Span<const uint8> tables;
    Span<const uint32> pageBytes;
    Span<const uint8> rootPages;
    // 루트가 아닌 page의 byte 소스다(part = page 번호). page가 모두 루트면 null이어도 된다.
    // 렌더러가 OnRendererReleased를 부를 때까지 산다(메시 추가가 거부돼도 부른다).
    RenderStreamSource* source = nullptr;
};

} // namespace rocks::render
