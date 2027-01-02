#pragma once

#include <Core/Containers/Span.h>
#include <PolyteBuild/PolyteClusterSet.h>

#include "PolyteBoneSet.h"
#include "PolytePositionGrid.h"

// cluster 하나를 page에 적는 방법이다(Docs/Design/Polyte 3.2절).
namespace rocks::polyte_build {

// 색인 창에 맞게 줄세운 cluster다. 정점이 256개를 넘으면 한 cluster가 여러 조각이 된다.
struct ClusterPiece {
    // PolyteClusterSet::clusters 안 번호다.
    uint32 source = 0;
    // 같은 cluster의 다음 조각이다(없으면 PolyteNoGroup).
    uint32 next = PolyteNoGroup;
    uint32 vertexCount = 0;
    uint32 triangleCount = 0;
    // voxel cluster다. 정점은 cluster의 차례 그대로이고 아래 배열은 쓰지 않는다.
    bool voxels = false;
    uint8 vertices[PolyteClusterMaxVertices] = {};
    uint8 sources[PolyteClusterMaxTriangles] = {};
    uint8 corners[PolyteClusterMaxTriangles][3] = {};

    // 적는 차례 index의 정점이 cluster에서 몇 번째인지다.
    uint32 VertexAt(uint32 index) const noexcept {
        return voxels ? index : vertices[index];
    }
};

struct CodeFormat {
    PositionGrid grid;
    uint32 normalBits = 0;
    uint32 tangentBits = 0;
    // 본이 움직이지 않는 메시와 조립 메시의 부품은 0이다. 부품은 정점이 아니라 붙임이 본을 따른다.
    uint32 boneWeightBits = 0;
};

// 조각을 적는 데 드는 bit 수와 크기다. source는 PolyteClusterSet::clusters 안 번호다.
struct ClusterCode {
    uint32 source = 0;
    GridCell positionMin;
    uint32 positionBits[3] = {};
    uint32 colorMin[4] = {};
    uint32 colorBits[4] = {};
    uint32 uvMin[PolyteMaxTexCoords][2] = {};
    uint32 uvBits[PolyteMaxTexCoords][2] = {};
    uint32 attributeBits = 0;
    uint32 sectionRanges = 0;
    // 섹션 구간을 머리에 적지 못해 표를 쓴다.
    bool sectionTable = false;
    // 삼각형 묶음을 머리에 적지 못해 쓰는 표의 크기(word)다. 0이면 머리에 적는다.
    uint32 batchWords = 0;
    // 정점(voxel cluster는 brick)마다의 영향 수(0이면 스킨 자료가 없다)와 본 번호·가중치의 bit
    // 수다.
    uint32 influences = 0;
    uint32 boneIndexBits = 0;
    uint32 boneWeightBits = 0;
    BoneSet bones;
    // UV 범위와 섹션 표와 묶음 표, 삼각형, 위치(voxel cluster는 brick), 속성, 스킨 자료의
    // 크기(word)다.
    uint32 infoWords = 0;
    uint32 triangleWords = 0;
    uint32 positionWords = 0;
    uint32 attributeWords = 0;
    uint32 skinWords = 0;
    // 격자에 놓은 뒤의 상자다.
    Vec3 boxMin{};
    Vec3 boxMax{};

    // 머리까지 더한 크기다.
    uint32 Words() const noexcept;
};

// 본 목록이 차지하는 word 수와, 0으로 채운 words에 그것을 적는 일이다. cluster와 계층 노드가 같은
// 모양으로 적는다.
uint32 BoneWords(const BoneSet& bones) noexcept;
void WriteBones(const BoneSet& bones, Span<uint32> words) noexcept;

void MeasureCluster(const PolyteClusterSet& set, const ClusterPiece& piece,
                    const CodeFormat& format, ClusterCode& out) noexcept;

// 조각의 자료를 적을 page 안 자리(word)다.
struct ClusterPlaces {
    uint32 info = 0;
    uint32 triangles = 0;
    uint32 positions = 0;
    uint32 attributes = 0;
    uint32 skin = 0;
};

// 0으로 채운 page에 index번째 cluster로 적는다.
void WriteCluster(const PolyteClusterSet& set, const ClusterPiece& piece, const CodeFormat& format,
                  const ClusterCode& code, const ClusterPlaces& places, uint32 index,
                  Span<uint32> page) noexcept;

// 오차를 half로 올린다. 뿌리 묶음의 오차는 무한대, 그 밖은 half의 가장 큰 값 이하다. 계층의 잎 칸과
// cluster 머리가 같은 값을 쓰므로 부모와 자식의 판정이 어긋나지 않는다.
uint32 RoundedError(float error) noexcept;

// 상자를 가운데와 반 크기로 바꾼다. 상자의 모든 점을 덮도록 반 크기를 올린다.
void BoxToCenter(const Vec3& boxMin, const Vec3& boxMax, Vec3& center, Vec3& extent) noexcept;

} // namespace rocks::polyte_build
