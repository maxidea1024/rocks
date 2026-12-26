#include "ShaderBallMesh.h"

#include <Core/Math/MathUtility.h>
#include <MeshTools/Import/BasicShapeMesh.h>

// 셰이더 볼 기하다(Docs/Design/MaterialEditor 12.5절 MED36).
namespace rocks {

namespace {

// 공이다: 반지름과 중심 높이(위 극이 +50).
constexpr float ShaderBallRadius = 40.0f;
constexpr float ShaderBallCenterZ = BasicShapeHalfSize - ShaderBallRadius;
// 공을 두른 홈이다: 위 극에서 잰 각의 처음과 끝, 바닥 반지름. 가장자리는 각지다.
constexpr float ShaderBallGrooveStart = 98.0f;
constexpr float ShaderBallGrooveEnd = 107.0f;
constexpr float ShaderBallGrooveRadius = 37.0f;
// 목의 반지름과 받침에 이어지는 오목한 모서리의 반지름이다.
constexpr float ShaderBallNeckRadius = 14.0f;
constexpr float ShaderBallFilletRadius = 6.0f;
// 받침의 윗면 높이와 둥근 가장자리 반지름이다(반지름은 도형의 반 크기, 바닥은 −50).
constexpr float ShaderBallBaseTopZ = -42.0f;
constexpr float ShaderBallBaseEdgeRadius = 4.0f;
// 단면 호의 조각 수다.
constexpr uint32 ShaderBallUpperSteps = 26;
constexpr uint32 ShaderBallGrooveSteps = 3;
constexpr uint32 ShaderBallLowerSteps = 14;
constexpr uint32 ShaderBallFilletSteps = 6;
constexpr uint32 ShaderBallBaseEdgeSteps = 10;
// 충돌 단면이 공을 따르는 각이다. 받침 모서리에서 공에 그은 접선의 자리 위쪽만 쓴다.
constexpr float ShaderBallHullAngles[] = {80.0f, 60.0f, 40.0f, 20.0f};

// 단면의 한 점이다. (반지름, z)와 그 점의 법선이다.
struct ProfilePoint {
    Vec2 position{};
    Vec2 normal{};
    // 앞 점과 각지게 만난다. 자리는 앞 점과 같고 법선만 다르다.
    bool isSplit = false;
};

constexpr usize ShaderBallMaxProfilePoints = 80;

// 위 극에서 아래 극까지의 단면이다. 점 수는 조각 수 상수로 정해진다.
struct ShaderBallProfile {
    ProfilePoint points[ShaderBallMaxProfilePoints];
    usize count = 0;

    void Add(const ProfilePoint& point) noexcept {
        ROCKS_ASSERT(count < ShaderBallMaxProfilePoints);
        points[count++] = point;
    }
};

// 위 극에서 잰 각 degrees의 단면 방향이다.
Vec2 PolarDirection(float degrees) noexcept {
    const float angle = math::DegreesToRadians(degrees);
    return Vec2(math::Sin(angle), math::Cos(angle));
}

float Interpolated(float from, float to, uint32 step, uint32 steps) noexcept {
    return from + (to - from) * static_cast<float>(step) / static_cast<float>(steps);
}

// 공 중심의 호를 더한다. isSplit이면 첫 점이 앞 점과 각지게 만난다.
void AppendBallArc(ShaderBallProfile& profile, float radius, float from, float to, uint32 steps,
                   bool isSplit) noexcept {
    for (uint32 step = 0; step <= steps; ++step) {
        const Vec2 direction = PolarDirection(Interpolated(from, to, step, steps));
        const Vec2 center(0.0f, ShaderBallCenterZ);
        profile.Add({center + direction * radius, direction, isSplit && step == 0});
    }
}

// 홈의 옆벽이다. 앞 점에서 같은 각의 반지름 radius까지 곧게 간다.
void AppendGrooveWall(ShaderBallProfile& profile, float angle, float fromRadius, float toRadius,
                      float side) noexcept {
    const Vec2 direction = PolarDirection(angle);
    const Vec2 normal(direction.y * side, -direction.x * side);
    const Vec2 center(0.0f, ShaderBallCenterZ);
    profile.Add({center + direction * fromRadius, normal, true});
    profile.Add({center + direction * toRadius, normal, false});
}

// 위 극에서 아래 극까지의 단면이다.
void MakeShaderBallProfile(ShaderBallProfile& profile) noexcept {
    AppendBallArc(profile, ShaderBallRadius, 0.0f, ShaderBallGrooveStart, ShaderBallUpperSteps,
                  false);
    AppendGrooveWall(profile, ShaderBallGrooveStart, ShaderBallRadius, ShaderBallGrooveRadius,
                     1.0f);
    AppendBallArc(profile, ShaderBallGrooveRadius, ShaderBallGrooveStart, ShaderBallGrooveEnd,
                  ShaderBallGrooveSteps, true);
    AppendGrooveWall(profile, ShaderBallGrooveEnd, ShaderBallGrooveRadius, ShaderBallRadius, -1.0f);
    const float neckAngle =
        180.0f - math::RadiansToDegrees(math::Asin(ShaderBallNeckRadius / ShaderBallRadius));
    AppendBallArc(profile, ShaderBallRadius, ShaderBallGrooveEnd, neckAngle, ShaderBallLowerSteps,
                  true);

    // 목은 공의 끝에서 곧게 내려와 오목한 모서리로 받침 윗면에 붙는다.
    const Vec2 neckTop = profile.points[profile.count - 1].position;
    const Vec2 fillet(ShaderBallNeckRadius + ShaderBallFilletRadius,
                      ShaderBallBaseTopZ + ShaderBallFilletRadius);
    profile.Add({neckTop, Vec2(1.0f, 0.0f), true});
    for (uint32 step = 0; step <= ShaderBallFilletSteps; ++step) {
        const Vec2 up = PolarDirection(Interpolated(90.0f, 0.0f, step, ShaderBallFilletSteps));
        profile.Add({fillet - up * ShaderBallFilletRadius, up, false});
    }

    const Vec2 edge(BasicShapeHalfSize - ShaderBallBaseEdgeRadius,
                    ShaderBallBaseTopZ - ShaderBallBaseEdgeRadius);
    for (uint32 step = 0; step <= ShaderBallBaseEdgeSteps; ++step) {
        const Vec2 out = PolarDirection(Interpolated(0.0f, 180.0f, step, ShaderBallBaseEdgeSteps));
        profile.Add({edge + out * ShaderBallBaseEdgeRadius, out, false});
    }

    profile.Add({Vec2(0.0f, -BasicShapeHalfSize), Vec2(0.0f, -1.0f), false});
}

Vec3 Revolved(const Vec2& profile, const Vec2& direction) noexcept {
    return Vec3(direction.x * profile.x, direction.y * profile.x, profile.y);
}

} // namespace

Result<void> BuildShaderBallMesh(BasicShapeWriter& writer) noexcept {
    ShaderBallProfile profile;
    MakeShaderBallProfile(profile);
    const usize last = profile.count - 1;

    // 단면 점마다 고리의 첫 정점과 위 극에서 잰 단면 길이다. 각진 점은 앞 고리를 함께 쓴다. 두 극은
    // 정점 하나다.
    uint32 rings[ShaderBallMaxProfilePoints] = {};
    float lengths[ShaderBallMaxProfilePoints] = {};
    for (usize index = 0; index <= last; ++index) {
        const ProfilePoint& point = profile.points[index];
        if (index > 0) {
            lengths[index] =
                lengths[index - 1] + (point.position - profile.points[index - 1].position).Length();
        }

        if (point.isSplit) {
            rings[index] = rings[index - 1];
            continue;
        }

        const uint32 count = index == 0 || index == last ? 1 : ShaderBallSides;
        for (uint32 side = 0; side < count; ++side) {
            const Vec2 direction = ShapeRingDirection(side, ShaderBallSides);
            auto vertex = writer.Vertex(count == 1 ? Vec3(0.0f, 0.0f, point.position.y)
                                                   : Revolved(point.position, direction));
            if (!vertex) {
                return Result<void>::Failure(vertex.Error());
            }

            if (side == 0) {
                rings[index] = vertex.Value();
            }
        }
    }

    const auto corner = [&](usize index, uint32 side, float u) noexcept {
        const bool isPole = index == 0 || index == last;
        const Vec2 direction = ShapeRingDirection(side, ShaderBallSides);
        return BasicShapeWriter::Corner{isPole ? rings[index]
                                               : rings[index] + side % ShaderBallSides,
                                        isPole ? Vec3(0.0f, 0.0f, profile.points[index].normal.y)
                                               : Revolved(profile.points[index].normal, direction),
                                        Vec2(u, lengths[index] / lengths[last])};
    };
    for (usize index = 0; index < last; ++index) {
        if (profile.points[index + 1].isSplit) {
            continue;
        }

        for (uint32 side = 0; side < ShaderBallSides; ++side) {
            const float u0 = ShapeRingU(side, ShaderBallSides);
            const float u1 = ShapeRingU(side + 1, ShaderBallSides);
            // 극 코너는 조각 가운데 u다.
            const float middle = (u0 + u1) * 0.5f;
            BasicShapeWriter::Corner corners[4];
            usize count = 0;
            corners[count++] = corner(index, side, index == 0 ? middle : u0);
            if (index != 0) {
                corners[count++] = corner(index, side + 1, u1);
            }

            corners[count++] = corner(index + 1, side + 1, index + 1 == last ? middle : u1);
            if (index + 1 != last) {
                corners[count++] = corner(index + 1, side, u0);
            }

            Vec3 outward{};
            for (usize used = 0; used < count; ++used) {
                outward = outward + corners[used].normal;
            }

            if (auto added =
                    writer.Polygon(Span<const BasicShapeWriter::Corner>(corners, count), outward);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AppendShaderBallHullOutline(Array<Vec2>& outline) noexcept {
    const float edge = BasicShapeHalfSize - ShaderBallBaseEdgeRadius;
    if (auto added = outline.TryPushBack(Vec2(edge, -BasicShapeHalfSize)); !added) {
        return added;
    }

    if (auto added = outline.TryPushBack(
            Vec2(BasicShapeHalfSize, ShaderBallBaseTopZ - ShaderBallBaseEdgeRadius));
        !added) {
        return added;
    }

    for (const float angle : ShaderBallHullAngles) {
        const Vec2 position =
            Vec2(0.0f, ShaderBallCenterZ) + PolarDirection(angle) * ShaderBallRadius;
        if (auto added = outline.TryPushBack(position); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
