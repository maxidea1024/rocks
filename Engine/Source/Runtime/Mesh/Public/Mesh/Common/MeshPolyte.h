#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PolyteData/PolyteTables.h>
#include <Meta/Annotations.h>

// 정적 메시와 스킨 메시의 쿠킹 Polyte 데이터다(Docs/Design/Polyte 3.1절, UE Nanite::FResources).
namespace rocks {

// 작은 삼각형 묶음(cluster)의 계층이다. 있으면 정적 메시 renderData의 LOD 0은 이것을 쓰지 않는
// 경로가 그리는 대체 메시다(Docs/Design/Polyte 3.5절). 스킨 메시의 LOD는 그대로다(8.4절). 에디터
// 패키지, Polyte를 쿠킹하지 않는 프로파일, 켜지 않은 메시는 비어 있다.
//
// 앞의 rootPageCount개 page와 tables는 메시와 함께 올라오고 나머지 page는 렌더러가 요청할 때
// 읽는다. page의 내용은 PolytePageView로, tables는 PolyteTablesView로 읽는다.
//
// 사용 예:
//   if (mesh.polyte.IsPresent()) {
//       auto tables = PolyteTablesView::Open(words, mesh.polyte.TableCounts());
//   }
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct MeshPolyte {
    ROCKS_GENERATED_BODY()

    explicit MeshPolyte(Allocator& allocator) noexcept : uvDensities(allocator), pages(allocator) {
    }

    bool IsPresent() const noexcept {
        return !pages.IsEmpty();
    }

    // voxel cluster가 하나라도 있는지다.
    bool HasVoxels() const noexcept {
        return voxelClusterCount != 0;
    }

    PolyteTableCounts TableCounts() const noexcept {
        PolyteTableCounts counts;
        counts.pages = static_cast<uint32>(pages.Size());
        counts.rootPages = rootPageCount;
        counts.parts = partCount;
        counts.groups = groupCount;
        counts.dependencies = dependencyCount;
        counts.parents = parentCount;
        counts.nodes = nodeCount;
        counts.nodeBoneWords = nodeBoneWordCount;
        counts.bones = boneCount;
        counts.subtrees = subtreeCount;
        counts.attachments = attachmentCount;
        counts.influenceRows = influenceRowCount;
        return counts;
    }

    // 부품을 여러 번 놓은 조립 메시인지다.
    bool IsAssembly() const noexcept {
        return attachmentCount != 0;
    }

    // 비운다(할당기는 그대로).
    void Reset() noexcept {
        *this = MeshPolyte(pages.GetAllocator());
    }

    // 위치 격자의 간격은 2^-positionPrecision cm다. 큰 cluster는 이보다 거친 격자를 쓸 수 있다.
    ROCKS_PROPERTY() int32 positionPrecision = 0;
    ROCKS_PROPERTY() uint32 normalBits = 0;
    // 0이면 tangent가 없다. 셰이딩이 UV 기울기로 만든다.
    ROCKS_PROPERTY() uint32 tangentBits = 0;
    ROCKS_PROPERTY() uint32 texCoordChannels = 0;
    ROCKS_PROPERTY() bool colors = false;
    // cluster가 쓰는 섹션 번호는 renderData LOD 0의 섹션 번호다. 수도 같다.
    ROCKS_PROPERTY() uint32 sectionCount = 0;
    ROCKS_PROPERTY() uint32 rootPageCount = 0;
    ROCKS_PROPERTY() uint32 partCount = 0;
    ROCKS_PROPERTY() uint32 groupCount = 0;
    ROCKS_PROPERTY() uint32 dependencyCount = 0;
    ROCKS_PROPERTY() uint32 parentCount = 0;
    ROCKS_PROPERTY() uint32 nodeCount = 0;
    // 계층 노드의 본 목록이 차지하는 word 수다.
    ROCKS_PROPERTY() uint32 nodeBoneWordCount = 0;
    // 영향이 가리키는 본의 수다(renderData LOD 0 boneMap의 크기). 정적 메시는 0이다.
    ROCKS_PROPERTY() uint32 boneCount = 0;
    // 조립 메시의 부품 수와 붙임 수, 붙임 표에서 본의 영향이 차지하는 float4
    // 수다(Docs/Design/Polyte 11장). 조립 메시가 아니면 모두 0이다.
    ROCKS_PROPERTY() uint32 subtreeCount = 0;
    ROCKS_PROPERTY() uint32 attachmentCount = 0;
    ROCKS_PROPERTY() uint32 influenceRowCount = 0;
    // 뿌리에서 붙임을 지나 가장 깊은 잎 칸까지의 노드 수다. culling의 단계 수 상한이다.
    ROCKS_PROPERTY() uint32 hierarchyDepth = 0;
    ROCKS_PROPERTY() uint32 clusterCount = 0;
    // clusterCount 가운데 voxel cluster의 수와, 그 brick과 voxel의 수다(Docs/Design/Polyte 10장).
    ROCKS_PROPERTY() uint32 voxelClusterCount = 0;
    ROCKS_PROPERTY() uint32 brickCount = 0;
    ROCKS_PROPERTY() uint32 voxelCount = 0;
    // 가장 자세한 단계의 삼각형 수다(통계). 붙임은 놓인 자리마다 세고, 32 bit를 넘으면 그
    // 최댓값이다.
    ROCKS_PROPERTY() uint32 triangleCount = 0;
    // 대체 메시(renderData LOD 0)가 원본의 표면에서 벗어난 크기(cm)다. 줄이지 않은
    // 메시와 스킨 메시는 0이다. 광선은 대체 메시에 닿으므로, 그린 표면과의 차이를 이 값으로 안다.
    ROCKS_PROPERTY() float fallbackError = 0.0f;
    // 섹션마다 UV 채널 0–3의 밀도다(UV 1이 덮는 길이, cm). 모르는 채널은 0이다. 변위가 읽는
    // 텍스처의 mip을 정한다(Docs/Design/Polyte 9.2절).
    ROCKS_PROPERTY() Array<float> uvDensities;
    ROCKS_PROPERTY() BulkDataRef tables;
    ROCKS_PROPERTY() Array<BulkDataRef> pages;
};

} // namespace rocks
