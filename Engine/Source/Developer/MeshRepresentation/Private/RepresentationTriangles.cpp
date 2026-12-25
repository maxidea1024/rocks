#include "RepresentationTriangles.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::mesh_representation {
namespace {

// 넓이가 없는 것으로 보는 법선 길이의 제곱이다.
constexpr float MinNormalSquared = 1.0e-8f;

// 정사각형을 원판으로, 원판을 반구로 옮기는 넓이 보존 사상이다(Shirley·Chiu 1997).
Vec3d HemisphereDirection(double u, double v) noexcept {
    const double x = u * 2.0 - 1.0;
    const double y = v * 2.0 - 1.0;
    if (x == 0.0 && y == 0.0) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    constexpr double quarter = math::Pi<double> / 4.0;
    const bool wide = math::Abs(x) > math::Abs(y);
    const double radius = wide ? x : y;
    const double angle = wide ? quarter * (y / x) : 2.0 * quarter - quarter * (x / y);
    const double squared = radius * radius;
    const double side = radius * math::Sqrt(2.0 - squared);
    return Vec3d(side * deterministic::Cos(angle), side * deterministic::Sin(angle), 1.0 - squared);
}

} // namespace

bool ValidTriangles(Span<const Vec3> positions, Span<const uint32> indices,
                    Span<const MeshDistanceFieldSection> sections) noexcept {
    for (const MeshDistanceFieldSection& section : sections) {
        const uint64 end = static_cast<uint64>(section.firstIndex) +
                           static_cast<uint64>(section.triangleCount) * TriangleCorners;
        if (end > indices.Size()) {
            return false;
        }
    }

    for (const uint32 index : indices) {
        if (index >= positions.Size()) {
            return false;
        }
    }

    return true;
}

Result<void> CollectTriangles(Span<const Vec3> positions, Span<const uint32> indices,
                              Span<const MeshDistanceFieldSection> sections, bool asIfTwoSided,
                              RepresentationTriangles& out) noexcept {
    uint64 all = 0;
    uint64 twoSided = 0;
    for (const MeshDistanceFieldSection& section : sections) {
        const bool sectionTwoSided = asIfTwoSided || section.twoSided;
        all += section.triangleCount;
        twoSided += sectionTwoSided ? section.triangleCount : 0;
        for (uint32 triangle = 0; section.included && triangle < section.triangleCount;
             ++triangle) {
            const uint32* corners =
                indices.Data() + section.firstIndex + triangle * TriangleCorners;
            const Vec3& a = positions[corners[0]];
            const Vec3& b = positions[corners[1]];
            const Vec3& c = positions[corners[2]];
            if (!(Cross(c - a, b - a).LengthSquared() >= MinNormalSquared)) {
                continue;
            }

            if (auto added = out.indices.TryAppend(Span<const uint32>(corners, TriangleCorners));
                !added) {
                return added;
            }

            if (auto added = out.twoSided.TryPushBack(sectionTwoSided ? uint8{1} : uint8{0});
                !added) {
                return added;
            }

            out.anyOneSided = out.anyOneSided || !sectionTwoSided;
        }
    }

    out.mostlyTwoSided = asIfTwoSided || twoSided * 4 >= all;
    return out.indices.IsEmpty() ? Result<void>::Success()
                                 : out.bvh.Build(positions, out.indices.View());
}

void FillHemisphereDirections(render::LcgFractionStream& random, uint32 grid,
                              Span<Vec3d> out) noexcept {
    usize next = 0;
    for (uint32 x = 0; x < grid; ++x) {
        for (uint32 y = 0; y < grid; ++y) {
            const double u =
                (x + static_cast<double>(random.NextFraction())) / static_cast<double>(grid);
            const double v =
                (y + static_cast<double>(random.NextFraction())) / static_cast<double>(grid);
            out[next++] = HemisphereDirection(u, v);
        }
    }
}

} // namespace rocks::mesh_representation
