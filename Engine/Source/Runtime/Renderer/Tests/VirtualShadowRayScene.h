#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowRays.h>
#include <TestSupport/Test.h>

// 가상 그림자의 광선 시험이 함께 쓰는 장면과 정답이다(Docs/Design/VirtualShadows 10.8절). 장면은
// 땅과 상자이고, 그림자 맵의 깊이는 빛의 직선이 처음 닿는 표면의 식으로 구한다.
namespace rocks::render::virtual_shadow_ray_scene {

inline constexpr double Pi = 3.14159265358979323846;
inline constexpr double Far = 1.0e9;
// 기본 설정에서 화면의 깊이를 따라가 건너뛰는 거리 ÷ 카메라까지의 거리다(세로 시야각 90도).
inline constexpr double DefaultPush = 0.015;

// 축에 나란한 상자다(cm).
struct Box3 {
    Vec3d low;
    Vec3d high;
};

// 원점을 지나는 땅과 상자들이다.
class Surfaces {
public:
    explicit Surfaces(Allocator& allocator) noexcept : boxes_(allocator) {
    }

    void AddBox(const Vec3d& low, const Vec3d& high) noexcept {
        CHECK(boxes_.TryPushBack(Box3{low, high}));
    }

    void SetGround(const Vec3d& normal) noexcept {
        ground_ = normal;
    }

    // origin에서 direction으로 처음 닿는 표면까지의 거리(direction의 길이가 단위)다. first보다 앞은
    // 보지 않는다. 닿는 것이 없으면 Far다.
    double FirstHit(const Vec3d& origin, const Vec3d& direction, double first) const noexcept {
        double nearest = Far;
        const double facing = Dot(ground_, direction);
        if (math::Abs(facing) > 1.0e-9) {
            const double along = -Dot(ground_, origin) / facing;
            nearest = along >= first ? math::Min(along, Far) : Far;
        }

        for (const Box3& box : boxes_) {
            double enter = -Far;
            double leave = Far;
            const double starts[] = {origin.x, origin.y, origin.z};
            const double steps[] = {direction.x, direction.y, direction.z};
            const double lows[] = {box.low.x, box.low.y, box.low.z};
            const double highs[] = {box.high.x, box.high.y, box.high.z};
            for (uint32 axis = 0; axis < 3; ++axis) {
                if (math::Abs(steps[axis]) < 1.0e-12) {
                    leave = starts[axis] < lows[axis] || starts[axis] > highs[axis] ? -Far : leave;
                    continue;
                }

                const double a = (lows[axis] - starts[axis]) / steps[axis];
                const double b = (highs[axis] - starts[axis]) / steps[axis];
                enter = math::Max(enter, math::Min(a, b));
                leave = math::Min(leave, math::Max(a, b));
            }

            if (enter <= leave && enter >= first) {
                nearest = math::Min(nearest, enter);
            }
        }

        return nearest;
    }

private:
    Array<Box3> boxes_;
    Vec3d ground_{0.0, 0.0, 1.0};
};

// 페이지 셋에 하나를 빼는 규칙이다.
inline bool IsDroppedPage(uint32 step, const IntVec2& page) noexcept {
    const uint32 mixed = (static_cast<uint32>(page.x) * 73856093u) ^
                         (static_cast<uint32>(page.y) * 19349663u) ^ (step * 83492791u);
    return (mixed >> 7) % 3 == 0;
}

inline Vec3d Unit(double x, double y, double z) noexcept {
    const Vec3d value(x, y, z);
    return value * (1.0 / value.Length());
}

inline void Randomize(RandomStream& random, virtual_shadow_rays::Query& query) noexcept {
    query.lightNoise =
        Vec2d(random.NextFloatInRange(0.0f, 1.0f), random.NextFloatInRange(0.0f, 1.0f));
    query.texelNoise =
        Vec2d(random.NextFloatInRange(0.0f, 1.0f), random.NextFloatInRange(0.0f, 1.0f));
    query.stepNoise = random.NextFloatInRange(0.0f, 1.0f);
}

// 높이 height에서 x가 0보다 큰 쪽을 모두 덮은 판이, 땅의 점 (x, 0, 0)에서 본 광원의 원판을 가리는
// 넓이의 몫이다. 원판의 점이 판 아래인가는 원판의 좌표의 일차식이므로 활꼴의 넓이가 된다.
inline double HalfPlaneCover(const Vec3d& toLight, double sinRadius, double x,
                             double height) noexcept {
    Vec3d tangent;
    Vec3d bitangent;
    virtual_shadow_rays::MakeBasis(toLight, tangent, bitangent);
    const double middle = x * toLight.z + height * toLight.x;
    const double slopeX = x * tangent.z + height * tangent.x;
    const double slopeY = x * bitangent.z + height * bitangent.x;
    const double reach = math::Sqrt(slopeX * slopeX + slopeY * slopeY) * sinRadius;
    const double side = math::Clamp(middle / reach, -1.0, 1.0);
    const double rest = math::Sqrt(1.0 - side * side);
    return 0.5 + (side * rest + platform::PlatformMath::Atan2(side, rest)) / Pi;
}

} // namespace rocks::render::virtual_shadow_ray_scene
