#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>

// MeshReduction 시험이 쓰는 메시다.
namespace rocks::mesh_reduction_tests {

struct TestMesh {
    explicit TestMesh(Allocator& allocator) noexcept : positions(allocator), indices(allocator) {
    }

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(indices.Size() / 3);
    }

    Array<Vec3> positions;
    Array<uint32> indices;
};

// 한 변이 cells칸인 xy 격자다(칸 크기 1cm, 높이는 height(x, y)).
template <typename Height>
bool AppendGrid(uint32 cells, const Vec3& origin, const Height& height, TestMesh& mesh) noexcept {
    const auto first = static_cast<uint32>(mesh.positions.Size());
    for (uint32 y = 0; y <= cells; ++y) {
        for (uint32 x = 0; x <= cells; ++x) {
            const Vec3 local(static_cast<float>(x), static_cast<float>(y), height(x, y));
            if (!mesh.positions.TryPushBack(origin + local)) {
                return false;
            }
        }
    }

    for (uint32 y = 0; y < cells; ++y) {
        for (uint32 x = 0; x < cells; ++x) {
            const uint32 corner = first + y * (cells + 1) + x;
            const uint32 above = corner + cells + 1;
            const uint32 added[] = {corner, corner + 1, above, above, corner + 1, above + 1};
            if (!mesh.indices.TryAppend(Span<const uint32>(added, 6))) {
                return false;
            }
        }
    }

    return true;
}

inline float FlatHeight(uint32, uint32) noexcept {
    return 0.0f;
}

// 반지름이 radius인 구다. 정점은 위치마다 하나다(극점 둘, 경도 이음매 없음).
inline bool AppendSphere(uint32 rings, uint32 segments, float radius, TestMesh& mesh) noexcept {
    constexpr double Pi = 3.14159265358979323846;
    const auto first = static_cast<uint32>(mesh.positions.Size());
    if (!mesh.positions.TryPushBack(Vec3(0.0f, 0.0f, radius))) {
        return false;
    }

    for (uint32 ring = 1; ring < rings; ++ring) {
        const double polar = Pi * ring / rings;
        for (uint32 segment = 0; segment < segments; ++segment) {
            const double azimuth = 2.0 * Pi * segment / segments;
            const double across = platform::PlatformMath::Sin(polar) * radius;
            const Vec3 position(static_cast<float>(across * platform::PlatformMath::Cos(azimuth)),
                                static_cast<float>(across * platform::PlatformMath::Sin(azimuth)),
                                static_cast<float>(platform::PlatformMath::Cos(polar) * radius));
            if (!mesh.positions.TryPushBack(position)) {
                return false;
            }
        }
    }

    const auto last = static_cast<uint32>(mesh.positions.Size());
    if (!mesh.positions.TryPushBack(Vec3(0.0f, 0.0f, -radius))) {
        return false;
    }

    const auto vertex = [&](uint32 ring, uint32 segment) noexcept {
        return ring == 0       ? first
               : ring == rings ? last
                               : first + 1 + (ring - 1) * segments + segment % segments;
    };
    for (uint32 ring = 0; ring < rings; ++ring) {
        for (uint32 segment = 0; segment < segments; ++segment) {
            const uint32 a = vertex(ring, segment);
            const uint32 b = vertex(ring + 1, segment);
            const uint32 c = vertex(ring + 1, segment + 1);
            const uint32 d = vertex(ring, segment + 1);
            const uint32 lower[] = {a, b, c};
            const uint32 upper[] = {a, c, d};
            if ((ring + 1 != rings && !mesh.indices.TryAppend(Span<const uint32>(lower, 3))) ||
                (ring != 0 && !mesh.indices.TryAppend(Span<const uint32>(upper, 3)))) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::mesh_reduction_tests
