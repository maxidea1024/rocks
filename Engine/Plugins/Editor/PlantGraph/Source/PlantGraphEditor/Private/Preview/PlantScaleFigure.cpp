#include "PlantScaleFigure.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

struct FigureLimb {
    Vec3 from;
    Vec3 to;
    float fromRadius;
    float toRadius;
};

// 양쪽 팔다리는 Y를 뒤집어 한 번 더 만든다.
constexpr FigureLimb MiddleLimbs[] = {
    // 머리, 목, 가슴, 배
    {Vec3(0.0f, 0.0f, 163.5f), Vec3(0.0f, 0.0f, 169.5f), 7.5f, 10.5f},
    {Vec3(0.0f, 0.0f, 146.0f), Vec3(0.0f, 0.0f, 158.0f), 6.0f, 5.5f},
    {Vec3(0.0f, 0.0f, 114.0f), Vec3(0.0f, 0.0f, 134.0f), 13.0f, 14.5f},
    {Vec3(0.0f, 0.0f, 96.0f), Vec3(0.0f, 0.0f, 114.0f), 14.0f, 13.0f}};
constexpr FigureLimb SideLimbs[] = {
    // 어깨, 위팔, 아래팔, 손, 허벅지, 종아리, 발
    {Vec3(0.0f, 5.0f, 138.0f), Vec3(0.0f, 18.0f, 139.0f), 9.0f, 6.5f},
    {Vec3(0.0f, 19.0f, 138.0f), Vec3(-1.0f, 24.0f, 111.0f), 5.5f, 4.3f},
    {Vec3(-1.0f, 24.0f, 111.0f), Vec3(3.0f, 26.0f, 87.0f), 4.3f, 2.9f},
    {Vec3(3.0f, 26.0f, 85.0f), Vec3(5.0f, 26.0f, 74.0f), 3.6f, 2.8f},
    {Vec3(0.0f, 8.5f, 92.0f), Vec3(1.0f, 9.5f, 49.0f), 9.0f, 5.8f},
    {Vec3(1.0f, 9.5f, 49.0f), Vec3(-1.0f, 10.0f, 9.0f), 5.8f, 4.0f},
    {Vec3(-3.0f, 10.0f, 4.0f), Vec3(14.0f, 11.5f, 3.5f), 4.0f, 3.5f}};

constexpr uint32 Sides = 12;
// 끝마다 반구의 고리다. 꼭짓점의 고리까지 센다.
constexpr uint32 CapRings = 4;

Result<void> AddLimb(const FigureLimb& limb, ProceduralMeshSection& out) noexcept {
    const Vec3 axis = (limb.to - limb.from).NormalizedOr(Vec3::Up());
    const Vec3 other = math::Abs(axis.x) < 0.9f ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
    const Vec3 side = Cross(axis, other).NormalizedOr(other);
    const Vec3 across = Cross(axis, side);
    const auto first = static_cast<uint32>(out.vertices.Size());
    constexpr uint32 Rings = CapRings * 2;
    for (uint32 ring = 0; ring < Rings; ++ring) {
        const bool isEnd = ring >= CapRings;
        const uint32 step = isEnd ? ring - CapRings : ring;
        // 시작 쪽은 아래 꼭짓점에서 옆으로, 끝 쪽은 옆에서 위 꼭짓점으로 간다.
        const float angle =
            math::HalfPi<float> * static_cast<float>(step) / static_cast<float>(CapRings - 1) -
            (isEnd ? 0.0f : math::HalfPi<float>);
        const Vec3 center = isEnd ? limb.to : limb.from;
        const float radius = isEnd ? limb.toRadius : limb.fromRadius;
        for (uint32 corner = 0; corner < Sides; ++corner) {
            const float turn =
                math::TwoPi<float> * static_cast<float>(corner) / static_cast<float>(Sides);
            const Vec3 around = side * math::Cos(turn) + across * math::Sin(turn);
            const Vec3 normal = around * math::Cos(angle) + axis * math::Sin(angle);
            ProceduralMeshVertex vertex;
            vertex.position = center + normal * radius;
            vertex.normal = normal;
            vertex.tangent = ProceduralMeshTangent(Cross(axis, around));
            if (auto added = out.vertices.TryPushBack(vertex); !added) {
                return added;
            }
        }
    }

    for (uint32 ring = 0; ring + 1 < Rings; ++ring) {
        for (uint32 corner = 0; corner < Sides; ++corner) {
            const uint32 a = first + ring * Sides + corner;
            const uint32 b = first + ring * Sides + (corner + 1) % Sides;
            const uint32 corners[] = {a, a + Sides, b, b, a + Sides, b + Sides};
            // 꼭짓점의 고리는 한 점이라 그쪽 변이 있는 삼각형은 넓이가 없다.
            const usize skipped = ring == 0 ? 3 : 0;
            const usize count = ring == 0 || ring + 2 == Rings ? 3 : 6;
            const Span<const uint32> faces(corners);
            if (auto added = out.indices.TryAppend(faces.Slice(skipped, count)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

constexpr Vec3 Mirrored(const Vec3& value) noexcept {
    return Vec3(value.x, -value.y, value.z);
}

} // namespace

Result<void> BuildPlantScaleFigure(ProceduralMeshSection& out) noexcept {
    for (const FigureLimb& limb : MiddleLimbs) {
        if (auto added = AddLimb(limb, out); !added) {
            return added;
        }
    }

    for (const FigureLimb& limb : SideLimbs) {
        if (auto added = AddLimb(limb, out); !added) {
            return added;
        }

        const FigureLimb other{Mirrored(limb.from), Mirrored(limb.to), limb.fromRadius,
                               limb.toRadius};
        if (auto added = AddLimb(other, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Vec3d PlantScaleFigurePlace(const Box<double>& plant) noexcept {
    constexpr double HalfWidth = 30.0;
    constexpr double Share = 0.05;
    const double gap = HalfWidth + (plant.max.y - plant.min.y) * Share;
    return Vec3d((plant.min.x + plant.max.x) * 0.5, plant.min.y - gap, 0.0);
}

} // namespace rocks::plant
