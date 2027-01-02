#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>

// Polyte page를 CPU에서 읽는다(Docs/Design/Polyte 3.2–3.3절). 로드 검증과 시험이 쓴다. GPU는 같은
// 배치(Engine/Shaders/Shared/PolyteLayout.h)를 셰이더로 읽는다.
namespace rocks {

inline constexpr uint32 PolytePageMaxUvChannels = 8;
// cluster 하나의 섹션 구간 수 상한이다.
inline constexpr uint32 PolytePageMaxSectionRanges = 128;
// 정점 하나의 본 영향 수 상한이다.
inline constexpr uint32 PolytePageMaxInfluences = 8;

// 섹션이 같은 삼각형 구간이다. voxel cluster에서는 삼각형 대신 brick을 센다.
struct PolyteSectionRange {
    uint32 section = 0;
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
};

// 셰이더의 그룹 하나가 함께 그리는 삼각형이다. 한 섹션 구간 안에서 이어지고, 삼각형도 서로 다른
// 정점도 32개 이하다.
struct PolyteTriangleBatch {
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
};

// voxel cluster의 brick 하나다. voxel 칸 번호는 x + 4·y + 16·z다.
struct PolytePageBrick {
    // 채운 칸이다(0이 아니다).
    uint64 mask = 0;
    // 첫 칸이다. 칸 c는 메시 공간의 [c, c + 1) × voxelSize를 덮는다.
    int32 min[3] = {};
    // 축마다의 칸 수다(1–4).
    uint32 size[3] = {1, 1, 1};
    // 첫 칸의 voxel 번호다. 나머지는 채운 칸의 차례로 이어진다.
    uint32 firstVoxel = 0;
};

// cluster 머리를 푼 것이다. 자리(Place)는 page 처음부터 센 word 번호다.
struct PolytePageCluster {
    // voxel cluster면 정점 하나가 voxel 하나이고 삼각형이 없다.
    uint32 vertexCount = 0;
    uint32 triangleCount = 0;
    // 0이면 삼각형 cluster다.
    uint32 brickCount = 0;
    // voxel 한 변(cm)이다.
    float voxelSize = 0.0f;
    // voxel마다 법선이 흩어진 정도와 가리는 비율이 있는지다.
    bool voxelRoughness = false;
    bool voxelCoverage = false;
    uint32 level = 0;
    uint32 group = 0;
    // 더 자세한 cluster가 메시에 없다.
    bool finest = false;
    bool tangents = false;
    uint32 uvChannels = 0;
    uint32 sectionRangeCount = 0;

    Vec3 lodCenter{};
    float lodRadius = 0.0f;
    float lodError = 0.0f;
    float edgeLength = 0.0f;
    Vec3 boxCenter{};
    Vec3 boxExtent{};

    // 위치 격자의 간격은 2^-positionPrecision cm다.
    int32 positionPrecision = 0;
    int32 positionMin[3] = {};
    uint32 positionBits[3] = {};
    uint32 normalBits = 0;
    uint32 tangentBits = 0;
    uint32 colorMin[4] = {};
    uint32 colorBits[4] = {};
    uint32 attributeBits = 0;

    uint32 trianglePlace = 0;
    uint32 positionPlace = 0;
    uint32 attributePlace = 0;
    uint32 uvInfoPlace = 0;

    // 정점(voxel cluster는 brick)마다의 본 영향 수다. 0이면 본이 움직이지 않는 메시다.
    uint32 influences = 0;
    uint32 boneIndexBits = 0;
    // 영향이 하나뿐이면 0이고 그 가중치는 1이다.
    uint32 boneWeightBits = 0;
    // cluster가 쓰는 본의 수다. 영향이 있는데 0이면 본이 16개를 넘어 적지 않았다.
    uint32 boneCount = 0;
    uint32 skinPlace = 0;
};

struct PolytePageInfluence {
    uint32 bone = 0;
    float weight = 0.0f;
};

struct PolytePageVertex {
    Vec3 normal{};
    // cluster에 tangent가 없으면 0이다.
    Vec3 tangent{};
    float binormalSign = 1.0f;
    // 색이 없는 메시는 흰색이다.
    Vec4 color{};
    Vec2 uv[PolytePageMaxUvChannels] = {};
    // voxel의 법선이 흩어진 정도다: 0은 평면, 128은 고름, 255는 줄기다.
    uint8 voxelRoughness = 128;
    // voxel이 가리는 비율이다(255가 전부).
    uint8 voxelCoverage = 255;
};

// page 하나를 읽는다. Open이 모든 자리와 번호를 검사하므로 그 뒤의 읽기는 실패하지 않는다.
//
// 사용 예:
//   auto page = PolytePageView::Open(words, sectionCount, boneCount);
//   if (!page) { return Result<void>::Failure(page.Error()); }
//   for (uint32 index = 0; index < page.Value().ClusterCount(); ++index) {
//       const PolytePageCluster cluster = page.Value().Cluster(index);
//       const Vec3 first = page.Value().Position(cluster, 0);
//   }
//
// 수명: words를 빌린다. 스레드: 읽기만 하므로 여러 스레드에서 함께 써도 된다.
class PolytePageView {
public:
    // words를 검사하고 연다. 오류: 배치에 맞지 않으면 CorruptData다 — 크기나 자리가 page를 벗어남,
    // bit 수가 한도를 넘음, 정점 번호가 정점 수 이상, 창(앞서 쓴 가장 큰 번호에서 32칸)을 벗어난
    // 정점, sectionCount 이상인 섹션, 이어지지 않는 섹션 구간, 구간을 다 덮지 않거나 정점이 32개를
    // 넘는 삼각형 묶음, 유한하지 않은 상자나 구, boneCount 이상인 본, 합이 1이 아닌 가중치, 정점이
    // 쓰는 본이 빠진 본 목록, 빈 brick, 채운 칸과 크기가 다른 brick, 이어지지 않는 voxel 번호,
    // 양수가 아닌 voxel 크기.
    //
    // boneCount는 본이 움직이지 않는 메시면 0이다. 그때 영향이 있는 cluster는 틀린 것이다. 본이
    // 움직이는 메시면 cluster마다 영향이 있어야 한다. 조립 메시(assembly)만 예외다: 부품의
    // cluster는 붙임의 본을 따르므로 영향이 없다(11장). 어느 것이 부품의 것인지는 page만 보고 알 수
    // 없다.
    ROCKS_POLYTEDATA_API static Result<PolytePageView> Open(Span<const uint32> words,
                                                            uint32 sectionCount,
                                                            uint32 boneCount = 0,
                                                            bool assembly = false) noexcept;

    ROCKS_POLYTEDATA_API uint32 ClusterCount() const noexcept;

    // index는 ClusterCount()보다 작아야 한다.
    ROCKS_POLYTEDATA_API PolytePageCluster Cluster(uint32 index) const noexcept;

    ROCKS_POLYTEDATA_API PolyteSectionRange SectionRange(uint32 cluster,
                                                         uint32 range) const noexcept;

    // 섹션 구간의 묶음 수와 batch번째 묶음이다(batch는 BatchCount 미만). 구간의 삼각형을 차례대로
    // 빠짐없이 나눈다. voxel cluster에는 묶음이 없다(0).
    ROCKS_POLYTEDATA_API uint32 BatchCount(uint32 cluster, uint32 range) const noexcept;
    ROCKS_POLYTEDATA_API PolyteTriangleBatch Batch(uint32 cluster, uint32 range,
                                                   uint32 batch) const noexcept;

    // 삼각형의 정점 번호 셋이다. 도는 방향은 원본과 같다.
    ROCKS_POLYTEDATA_API void Triangle(const PolytePageCluster& cluster, uint32 triangle,
                                       uint32 (&vertices)[3]) const noexcept;

    // voxel cluster의 brick이다(index는 cluster.brickCount 미만).
    ROCKS_POLYTEDATA_API PolytePageBrick Brick(const PolytePageCluster& cluster,
                                               uint32 index) const noexcept;

    // 메시 공간 위치(cm)다. 삼각형 cluster에만 쓴다. 같은 격자점이면 cluster가 달라도 bit까지 같다.
    ROCKS_POLYTEDATA_API Vec3 Position(const PolytePageCluster& cluster,
                                       uint32 vertex) const noexcept;

    ROCKS_POLYTEDATA_API PolytePageVertex Attributes(const PolytePageCluster& cluster,
                                                     uint32 vertex) const noexcept;

    // cluster가 쓰는 index번째 본이다(cluster.boneCount 미만, 오름차순).
    ROCKS_POLYTEDATA_API uint32 Bone(const PolytePageCluster& cluster, uint32 index) const noexcept;

    // 정점(voxel cluster는 brick)의 영향이다(influence는 cluster.influences 미만). 가중치가 큰
    // 것부터이고 남는 칸은 0이다.
    ROCKS_POLYTEDATA_API PolytePageInfluence Influence(const PolytePageCluster& cluster,
                                                       uint32 vertex,
                                                       uint32 influence) const noexcept;

private:
    explicit PolytePageView(Span<const uint32> words) noexcept : words_(words) {
    }

    bool CheckCluster(uint32 index, uint32 sectionCount) const noexcept;
    bool CheckBricks(const PolytePageCluster& cluster) const noexcept;
    bool CheckTriangles(const PolytePageCluster& cluster) const noexcept;
    bool CheckBatches(uint32 index, const PolytePageCluster& cluster) const noexcept;
    // 삼각형 묶음을 적은 자리(word)다.
    uint32 BatchPlace(uint32 cluster, uint32 rangeCount) const noexcept;
    bool CheckSkin(uint32 index, uint32 boneCount, bool assembly) const noexcept;
    uint32 Header(uint32 cluster, uint32 word) const noexcept;
    float HeaderFloat(uint32 cluster, uint32 word) const noexcept;
    // place번째 word부터 bit만큼 뒤에서 count(≤ 32) bit를 읽는다.
    uint32 Bits(uint32 place, uint64 bit, uint32 count) const noexcept;
    bool Holds(uint32 place, uint64 bits) const noexcept;

    Span<const uint32> words_;
};

} // namespace rocks
