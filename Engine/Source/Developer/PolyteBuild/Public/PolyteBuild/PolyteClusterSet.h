#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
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

struct PolyteCluster {
    // PolyteClusterSet의 정점·삼각형 배열 안 자리다.
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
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
    // 가장 긴 모서리(cm)다.
    float edgeLength = 0.0f;
    // 넓이(cm²)다.
    float surfaceArea = 0.0f;
};

// cluster 목록과 그 데이터다. 정점은 cluster마다 따로 있다: 두 cluster가 함께 쓰는 정점은 위치가
// bit까지 같은 사본이다(+0과 −0은 같다).
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다.
struct PolyteClusterSet {
    explicit PolyteClusterSet(Allocator& allocator) noexcept
        : clusters(allocator), positions(allocator), attributes(allocator), triangles(allocator),
          triangleSections(allocator) {
    }

    Span<const Vec3> Positions(const PolyteCluster& cluster) const noexcept {
        return positions.View().Slice(cluster.firstVertex, cluster.vertexCount);
    }

    // 정점마다 format.AttributeCount()개다.
    Span<const float> Attributes(const PolyteCluster& cluster) const noexcept {
        const usize stride = format.AttributeCount();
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

    PolyteVertexFormat format;
    Array<PolyteCluster> clusters;
    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint8> triangles;
    Array<uint16> triangleSections;
};

} // namespace rocks
