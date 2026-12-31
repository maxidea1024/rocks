#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <PolyteBuild/PolyteBrick.h>
#include <PolyteBuild/PolyteVertexFormat.h>

// Polyte cluster와 그 정점·삼각형이다(Docs/Design/Polyte 2.3절).
namespace rocks {

// cluster 하나의 상한이다(UE NaniteDefinitions.h). 정점 번호는 cluster 안 uint8이다.
inline constexpr uint32 PolyteClusterMaxTriangles = 128;
inline constexpr uint32 PolyteClusterMaxVertices = 256;
// cluster 하나가 쓰는 서로 다른 섹션 수의 상한이다.
inline constexpr uint32 PolyteClusterMaxSections = 64;

// 묶음이 없음을 뜻하는 번호다.
inline constexpr uint32 PolyteNoGroup = NumericLimits<uint32>::Max();

struct PolyteSphere {
    Vec3 center{};
    float radius = 0.0f;
};

// voxel 하나의 모양이다(Docs/Design/Polyte 10.3.4절, 10.3.5절). 색과 UV는 정점 속성에 있다.
struct PolyteVoxelShape {
    // 법선이 흩어진 정도를 부호로 바꾼 것이다: 0은 평면, 128은 고름, 255는 줄기다.
    uint8 roughness = 128;
    // 가리는 비율이다. 255가 완전히 가림이다.
    uint8 coverage = 255;
};

// 삼각형 cluster이거나 voxel cluster다. voxel cluster는 삼각형이 없고 정점 하나가 voxel 하나다.
struct PolyteCluster {
    bool IsVoxels() const noexcept {
        return brickCount != 0;
    }

    // PolyteClusterSet의 정점·삼각형 배열 안 자리다.
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
    // voxel cluster의 brick 배열과 voxel 모양 배열 안 자리, voxel 한 변(cm)이다.
    uint32 firstBrick = 0;
    uint32 brickCount = 0;
    uint32 firstVoxel = 0;
    float voxelSize = 0.0f;
    // 이 cluster를 자식으로 가진 묶음이다. 그 묶음을 줄인 결과(부모)가 이 cluster를 대신한다.
    uint32 group = PolyteNoGroup;
    // 줄여서 이 cluster를 만든 묶음이다. 잎이면 PolyteNoGroup이다.
    uint32 generatingGroup = PolyteNoGroup;
    // 잎은 0이고 줄일 때마다 1씩 커진다.
    uint32 level = 0;
    Vec3 boxMin{};
    Vec3 boxMax{};
    PolyteSphere sphere;
    // 오차를 화면 크기로 바꿀 때 거리를 재는 구다. 같은 묶음에서 나온 cluster는 구와 오차가 같다.
    PolyteSphere lodSphere;
    // 원본과의 차이(cm)다. 잎은 0이다.
    float lodError = 0.0f;
    // 가장 긴 모서리(cm)다. voxel cluster는 가장 긴 brick 대각선이다.
    float edgeLength = 0.0f;
    // 넓이(cm²)다. voxel cluster는 0이다.
    float surfaceArea = 0.0f;
};

// cluster 목록과 그 데이터다. 정점은 cluster마다 따로 있다: 두 cluster가 함께 쓰는 정점은 위치가
// bit까지 같은 사본이다(+0과 −0은 같다).
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다.
struct PolyteClusterSet {
    explicit PolyteClusterSet(Allocator& allocator) noexcept
        : clusters(allocator), positions(allocator), attributes(allocator), triangles(allocator),
          triangleSections(allocator), bricks(allocator), voxelShapes(allocator) {
    }

    Span<const Vec3> Positions(const PolyteCluster& cluster) const noexcept {
        return positions.View().Slice(cluster.firstVertex, cluster.vertexCount);
    }

    // 정점마다 format.Stride()개다.
    Span<const float> Attributes(const PolyteCluster& cluster) const noexcept {
        const usize stride = format.Stride();
        return attributes.View().Slice(cluster.firstVertex * stride, cluster.vertexCount * stride);
    }

    // 삼각형마다 cluster 안 정점 번호 셋이다.
    Span<const uint8> Triangles(const PolyteCluster& cluster) const noexcept {
        return triangles.View().Slice(static_cast<usize>(cluster.firstTriangle) * 3,
                                      static_cast<usize>(cluster.triangleCount) * 3);
    }

    // 삼각형마다의 섹션 번호다. 작은 번호부터 모여 있다.
    Span<const uint16> TriangleSections(const PolyteCluster& cluster) const noexcept {
        return triangleSections.View().Slice(cluster.firstTriangle, cluster.triangleCount);
    }

    // voxel cluster의 brick이다. 작은 섹션 번호부터 모여 있다.
    Span<const PolyteBrick> Bricks(const PolyteCluster& cluster) const noexcept {
        return bricks.View().Slice(cluster.firstBrick, cluster.brickCount);
    }

    // voxel cluster의 정점마다의 모양이다.
    Span<const PolyteVoxelShape> VoxelShapes(const PolyteCluster& cluster) const noexcept {
        return voxelShapes.View().Slice(cluster.firstVoxel,
                                        cluster.IsVoxels() ? cluster.vertexCount : 0);
    }

    PolyteVertexFormat format;
    // voxelShapes의 값에 뜻이 있는지다. 거짓이면 page에 적지 않는다.
    bool voxelRoughness = false;
    bool voxelCoverage = false;
    Array<PolyteCluster> clusters;
    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint8> triangles;
    Array<uint16> triangleSections;
    Array<PolyteBrick> bricks;
    Array<PolyteVoxelShape> voxelShapes;
};

} // namespace rocks
