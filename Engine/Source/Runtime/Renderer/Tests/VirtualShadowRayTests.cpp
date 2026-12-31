#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowRays.h>
#include <Shared/VirtualShadowLayout.h>
#include <TestSupport/Test.h>

// 가상 그림자 맵 안의 광선이 그림자의 정의와 맞는지 본다(Docs/Design/VirtualShadows 10.8절). 장면은
// 땅과 상자이고, 맵에 저장된 깊이는 texel의 가운데를 지나는 빛의 직선이 처음 닿는 표면의 식으로
// 구한다. 셰이더가 같은 식인지는 Sandbox의 자기 시험이 본다.
namespace rocks::render::virtual_shadow_ray_tests {

using virtual_shadow_layout::VirtualShadowMapTexels;
using virtual_shadow_rays::Answer;
using virtual_shadow_rays::DirectionalRays;
using virtual_shadow_rays::Page;
using virtual_shadow_rays::Query;

static_assert(virtual_shadow_rays::MapTexels == VirtualShadowMapTexels &&
              virtual_shadow_rays::PageTexels == virtual_shadow_layout::VirtualShadowPageTexels);

constexpr double Pi = 3.14159265358979323846;
constexpr int32 FirstLevel = 6;
constexpr int32 LastLevel = 16;
constexpr double Far = 1.0e9;
// 기본 설정에서 화면의 깊이를 따라가 건너뛰는 거리 ÷ 카메라까지의 거리다(세로 시야각 90도).
constexpr double DefaultPush = 0.015;

// 축에 나란한 상자다(cm).
struct Box3 {
    Vec3d low;
    Vec3d high;
};

// 땅(점과 법선)과 상자들이 있는 장면을 방향광의 맵으로 본 것이다.
class Scene {
public:
    Scene(Allocator& allocator, const Vec3d& toLight, const Vec3d& camera) noexcept
        : levels_(allocator), boxes_(allocator), toLight_(toLight), camera_(camera) {
        RenderLightDesc sun;
        sun.kind = RenderLightKind::Directional;
        sun.direction = toLight;
        const Vec3d side = Cross(sun.direction, Vec3d(0.3, 0.9, 0.1));
        sun.tangent = side * (1.0 / side.Length());
        const double depth = VirtualShadowCameraDepth(sun, camera);
        for (int32 level = FirstLevel; level <= LastLevel; ++level) {
            CHECK(levels_.TryPushBack(MakeVirtualShadowClipmapLevel(sun, camera, level, depth)));
        }
    }

    void AddBox(const Vec3d& low, const Vec3d& high) noexcept {
        CHECK(boxes_.TryPushBack(Box3{low, high}));
    }

    void SetGround(const Vec3d& normal) noexcept {
        ground_ = normal;
    }

    // 페이지를 군데군데 빼고 most단계 안의 성긴 페이지로 대신한다. 0이면 모두 있다.
    void DropPages(uint32 most) noexcept {
        dropped_ = most;
    }

    Page FindPage(uint32 step, const IntVec2& page) const noexcept {
        const uint32 last = static_cast<uint32>(levels_.Size()) - 1;
        IntVec2 place = page;
        uint32 coarser = 0;
        while (coarser < dropped_ && step + coarser < last && IsDropped(step + coarser, place)) {
            place = VirtualShadowNextLevelPage(place, step + coarser);
            ++coarser;
        }

        return Page{true, coarser};
    }

    double LoadDepth(uint32 step, const IntVec2& texel) const noexcept {
        const VirtualShadowProjection& map = levels_[step].projection;
        const double u = ((texel.x + 0.5) * 2.0 / VirtualShadowMapTexels - 1.0) / map.scale;
        const double v = (1.0 - (texel.y + 0.5) * 2.0 / VirtualShadowMapTexels) / map.scale;
        const double along = FirstHit(map.origin + map.axisX * u + map.axisY * v, map.axisZ);
        return along >= Far ? 0.0 : math::Max(0.5 - along / (2.0 * map.depthRange), 0.0);
    }

    Answer Trace(double sinRadius, const Query& query) const noexcept {
        const DirectionalRays<Scene> rays(levels_.View(), 0.0, false, *this);
        return rays.Trace(toLight_, sinRadius, query);
    }

    const Array<VirtualShadowClipmapLevel>& Levels() const noexcept {
        return levels_;
    }

    const Vec3d& Camera() const noexcept {
        return camera_;
    }

    const Vec3d& ToLight() const noexcept {
        return toLight_;
    }

private:
    // 셋에 하나를 뺀다. 표의 규칙처럼, 성긴 단계로 옮긴 광선이 그 단계에서 같은 답을 얻는다.
    bool IsDropped(uint32 step, const IntVec2& page) const noexcept {
        const uint32 mixed = (static_cast<uint32>(page.x) * 73856093u) ^
                             (static_cast<uint32>(page.y) * 19349663u) ^ (step * 83492791u);
        return (mixed >> 7) % 3 == 0;
    }

    // 한 단계 성긴 맵에서 같은 자리를 담은 페이지다.
    IntVec2 VirtualShadowNextLevelPage(const IntVec2& page, uint32 step) const noexcept {
        const IntVec2 offset = VirtualShadowNextLevelOffset(levels_[step], levels_[step + 1]);
        return IntVec2((page.x >> 1) + offset.x, (page.y >> 1) + offset.y);
    }

    // origin을 지나는 직선이 빛을 따라 처음 닿는 표면까지의 거리다. 거리는 음수일 수 있다.
    double FirstHit(const Vec3d& origin, const Vec3d& direction) const noexcept {
        double nearest = Far;
        const double facing = Dot(ground_, direction);
        if (math::Abs(facing) > 1.0e-9) {
            nearest = -Dot(ground_, origin) / facing;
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

            if (enter <= leave) {
                nearest = math::Min(nearest, enter);
            }
        }

        return nearest;
    }

    Array<VirtualShadowClipmapLevel> levels_;
    Array<Box3> boxes_;
    Vec3d toLight_;
    Vec3d camera_;
    Vec3d ground_{0.0, 0.0, 1.0};
    uint32 dropped_ = 0;
};

Vec3d Unit(double x, double y, double z) noexcept {
    const Vec3d value(x, y, z);
    return value * (1.0 / value.Length());
}

void Randomize(RandomStream& random, Query& query) noexcept {
    query.lightNoise =
        Vec2d(random.NextFloatInRange(0.0f, 1.0f), random.NextFloatInRange(0.0f, 1.0f));
    query.texelNoise =
        Vec2d(random.NextFloatInRange(0.0f, 1.0f), random.NextFloatInRange(0.0f, 1.0f));
    query.stepNoise = random.NextFloatInRange(0.0f, 1.0f);
}

// 화소 여럿의 평균이다.
Answer Average(const Scene& scene, double sinRadius, Query query, uint32 pixels,
               RandomStream& random) noexcept {
    Answer sum{0.0, 0.0};
    for (uint32 pixel = 0; pixel < pixels; ++pixel) {
        Randomize(random, query);
        const Answer one = scene.Trace(sinRadius, query);
        sum.visibility += one.visibility;
        sum.distance += one.distance;
    }

    return Answer{sum.visibility / pixels, sum.distance / pixels};
}

// 높이 height에서 x가 0보다 큰 쪽을 모두 덮은 판이, 땅의 점 (x, 0, 0)에서 본 광원의 원판을 가리는
// 넓이의 몫이다. 원판의 점이 판 아래인가는 원판의 좌표의 일차식이므로 활꼴의 넓이가 된다.
double HalfPlaneCover(const Vec3d& toLight, double sinRadius, double x, double height) noexcept {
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

// 반평면의 반그림자가 광원의 원판에서 가려진 넓이와 같다.
TEST(VirtualShadowRays_PenumbraMatchesTheCoveredDisk) {
    SystemAllocator allocator;
    RandomStream random(41);
    constexpr double Distance = 1000.0;
    constexpr double Radius = 0.03;
    double worst = 0.0;
    uint32 partial = 0;
    constexpr double Tilts[] = {0.0, 0.5};
    constexpr double Ratios[] = {0.4, 0.8, 1.2};
    for (const double tilt : Tilts) {
        const Vec3d toLight = Unit(tilt, 0.2, 1.0);
        for (const double ratio : Ratios) {
            const double height = ratio * Distance;
            Scene scene(allocator, toLight, Vec3d(0.0, 0.0, Distance));
            scene.AddBox(Vec3d(0.0, -Far, height), Vec3d(Far, Far, height + 0.01));
            const double center = -height * toLight.x / toLight.z;
            const double width = height * Radius * 2.0;
            for (int32 place = -6; place <= 6; ++place) {
                const double x = center + width * place / 5.0;
                Query query;
                query.position = Vec3d(x, 0.0, 0.05);
                query.camera = Vec3d(x, 0.0, Distance);
                query.push = DefaultPush * Distance;
                query.rays = 64;
                query.samples = 32;
                const double visible = Average(scene, Radius, query, 32, random).visibility;
                const double expected = 1.0 - HalfPlaneCover(toLight, Radius, x, height);
                worst = math::Max(worst, math::Abs(visible - expected));
                partial += expected > 0.1 && expected < 0.9 ? 1u : 0u;
            }
        }
    }

    CHECK(partial > 20);
    CHECK(worst < 0.04);
}

// 막는 것이 없는 기운 땅은 어느 자리에서도 자기 그림자를 받지 않는다. 광원의 면은 모두 지평선 위에
// 있다.
TEST(VirtualShadowRays_BareGroundIsLit) {
    SystemAllocator allocator;
    RandomStream random(42);
    uint32 dark = 0;
    uint32 traced = 0;
    for (uint32 round = 0; round < 120; ++round) {
        const double angle = random.NextFloatInRange(0.0f, 1.35f);
        const double turn = random.NextFloatInRange(0.0f, 6.28f);
        const Vec3d toLight = Unit(math::Sin(angle) * math::Cos(turn),
                                   math::Sin(angle) * math::Sin(turn), math::Cos(angle));
        const Vec3d normal = round % 3 == 0 ? Unit(random.NextFloatInRange(-0.3f, 0.3f),
                                                   random.NextFloatInRange(-0.3f, 0.3f), 1.0)
                                            : Vec3d(0.0, 0.0, 1.0);
        const double radius = random.NextFloatInRange(0.0f, 0.02f);
        if (Dot(normal, toLight) < radius + 0.15) {
            continue;
        }

        const Vec3d camera(random.NextFloatInRange(-9000.0f, 9000.0f),
                           random.NextFloatInRange(-9000.0f, 9000.0f), 170.0);
        Scene scene(allocator, toLight, camera);
        scene.SetGround(normal);
        scene.DropPages(round % 4 == 3 ? 2u : 0u);
        for (uint32 pixel = 0; pixel < 60; ++pixel) {
            const double range = platform::PlatformMath::Pow(
                2.0, static_cast<double>(random.NextFloatInRange(7.0f, 14.0f)));
            const double around = random.NextFloatInRange(0.0f, 6.28f);
            Vec3d place(camera.x + range * math::Cos(around), camera.y + range * math::Sin(around),
                        0.0);
            place.z = -(place.x * normal.x + place.y * normal.y) / normal.z;
            const double away = (place - camera).Length();
            Query query;
            query.camera = camera;
            query.normal = normal;
            // 화면 가로 90도, 기본 설정(0.5)의 법선 치우침이다.
            query.position = place + normal * math::Max(0.02, 0.0005 * away);
            // 페이지가 섞인 곳에서는 옆 페이지의 texel이 시작한 단계보다 크다. 그 몫은 화면의
            // 깊이를 따라가 건너뛴 거리가 덮는다.
            query.push = round % 4 == 3 ? DefaultPush * away : 0.0;
            Randomize(random, query);
            const Answer answer = scene.Trace(radius, query);
            dark += answer.visibility < 1.0 ? 1u : 0u;
            ++traced;
        }
    }

    CHECK(traced > 4000);
    CHECK(dark == 0);
}

// 얇은 판 아래에는 빛이 새지 않는다. 막은 거리는 판까지의 거리다.
TEST(VirtualShadowRays_ThinPlateLeaksNoLight) {
    SystemAllocator allocator;
    RandomStream random(43);
    uint32 leaks = 0;
    double worst = 0.0;
    for (uint32 round = 0; round < 40; ++round) {
        const Vec3d toLight =
            Unit(random.NextFloatInRange(-1.0f, 1.0f), random.NextFloatInRange(-1.0f, 1.0f), 1.0);
        const Vec3d camera(random.NextFloatInRange(-100.0f, 100.0f), 0.0, 170.0);
        const double height = random.NextFloatInRange(30.0f, 300.0f);
        Scene scene(allocator, toLight, camera);
        scene.AddBox(Vec3d(-20000.0, -20000.0, height), Vec3d(20000.0, 20000.0, height + 0.5));
        scene.DropPages(round % 2 == 1 ? 2u : 0u);
        for (uint32 pixel = 0; pixel < 60; ++pixel) {
            Query query;
            query.camera = camera;
            query.position = Vec3d(random.NextFloatInRange(-1500.0f, 1500.0f),
                                   random.NextFloatInRange(-1500.0f, 1500.0f), 0.5);
            query.push = random.NextFloatInRange(0.0f, 10.0f);
            Randomize(random, query);
            const Answer answer = scene.Trace(0.005, query);
            leaks += answer.visibility > 0.0 ? 1u : 0u;
            const double expected = (height - 0.0) / toLight.z - query.push;
            worst = math::Max(worst, math::Abs(answer.distance - expected) / expected);
        }
    }

    CHECK(leaks == 0);
    CHECK(worst < 0.1);
}

// 벽에 닿은 바닥은 벽의 밑에서부터 어둡다. 벽의 앞은 밝다.
TEST(VirtualShadowRays_ContactShadowStartsAtTheWall) {
    SystemAllocator allocator;
    RandomStream random(44);
    const Vec3d toLight = Unit(1.0, 0.0, 1.0);
    const Vec3d camera(-300.0, 0.0, 170.0);
    Scene scene(allocator, toLight, camera);
    scene.AddBox(Vec3d(0.0, -Far, -10.0), Vec3d(20.0, Far, 200.0));
    uint32 wrong = 0;
    for (uint32 pixel = 0; pixel < 2000; ++pixel) {
        Query query;
        query.camera = camera;
        const bool behind = pixel % 2 == 0;
        // 벽의 뒤는 그림자의 끝(200)에서 반그림자만큼 안쪽, 앞은 벽에서 떨어진 쪽이다.
        query.position = Vec3d(behind ? random.NextFloatInRange(-190.0f, -0.5f)
                                      : random.NextFloatInRange(21.0f, 300.0f),
                               random.NextFloatInRange(-50.0f, 50.0f), 0.1);
        Randomize(random, query);
        const double visible = scene.Trace(0.005, query).visibility;
        wrong += visible != (behind ? 0.0 : 1.0) ? 1u : 0u;
    }

    CHECK(wrong == 0);
}

// 광선이 앞의 기둥 뒤를 지날 때, 기둥이 광원 쪽에서 가린 자리를 막힌 것으로 치지 않는다. 기둥은
// 땅에서 높이 떠 있고, 점은 그 그림자에서 충분히 떨어져 있다.
TEST(VirtualShadowRays_HiddenGroundBehindAnObjectIsNotABlocker) {
    SystemAllocator allocator;
    RandomStream random(45);
    const Vec3d toLight = Unit(0.0, 0.0, 1.0);
    const Vec3d camera(0.0, 0.0, 1000.0);
    constexpr double Radius = 0.05;
    Scene scene(allocator, toLight, camera);
    // 높이 1200에 있는 좁은 판이다. 땅에서 본 광원의 원판은 그 높이에서 반지름 60이다.
    scene.AddBox(Vec3d(-10.0, -Far, 1200.0), Vec3d(10.0, Far, 1200.5));
    uint32 dark = 0;
    for (uint32 pixel = 0; pixel < 1000; ++pixel) {
        Query query;
        query.camera = camera;
        query.position = Vec3d(random.NextFloatInRange(85.0f, 120.0f), 0.0, 0.5);
        query.samples = 32;
        query.push = DefaultPush * 1000.0;
        Randomize(random, query);
        dark += scene.Trace(Radius, query).visibility < 1.0 ? 1u : 0u;
    }

    CHECK(dark == 0);
    // 판 바로 아래에서는 판이 원판을 가리는 넓이만큼만 어둡다. 판의 뒤가 모두 막힌 것으로 치면 훨씬
    // 어둡다.
    Query query;
    query.camera = camera;
    query.position = Vec3d(0.0, 0.0, 0.5);
    query.rays = 64;
    query.samples = 32;
    query.push = DefaultPush * 1000.0;
    const double visible = Average(scene, Radius, query, 64, random).visibility;
    const double side = 10.0 / 60.0;
    const double rest = math::Sqrt(1.0 - side * side);
    const double covered = 2.0 * (side * rest + platform::PlatformMath::Atan2(side, rest)) / Pi;
    CHECK(math::Abs(visible - (1.0 - covered)) < 0.06);
}

// 성긴 단계에서 읽어 되돌린 깊이는, 같은 평면이면 그 단계에서 바로 읽은 것과 같다. 옮긴 texel은
// 표가 가리킨 페이지를 벗어나지 않는다.
TEST(VirtualShadowRays_CoarserLevelsGiveTheSameSurface) {
    SystemAllocator allocator;
    RandomStream random(46);
    const Vec3d toLight = Unit(0.3, -0.2, 1.0);
    const Vec3d camera(12345.0, -6789.0, 170.0);
    Scene scene(allocator, toLight, camera);
    scene.DropPages(3);
    const DirectionalRays<Scene> rays(scene.Levels().View(), 0.0, false, scene);
    uint32 coarser = 0;
    for (uint32 round = 0; round < 4000; ++round) {
        const uint32 step = random.NextUInt32Below(6);
        const double radius = VirtualShadowClipmapRadius(scene.Levels()[step].level);
        const Vec3d place(camera.x + radius * random.NextFloatInRange(-0.6f, 0.6f),
                          camera.y + radius * random.NextFloatInRange(-0.6f, 0.6f), 0.0);
        const Vec3d anchor = rays.Project(step, place);
        // 페이지의 가장자리도 본다.
        Vec2d texel(anchor.x + random.NextFloatInRange(-300.0f, 300.0f),
                    anchor.y + random.NextFloatInRange(-300.0f, 300.0f));
        if (round % 2 == 0) {
            texel.x = platform::PlatformMath::Floor(texel.x / 128.0) * 128.0 + 1.0e-9;
        }

        double depth = 0.0;
        REQUIRE(rays.Load(step, anchor, place, texel, depth));
        const Page page = scene.FindPage(
            step, IntVec2(static_cast<int32>(texel.x) / 128, static_cast<int32>(texel.y) / 128));
        coarser += page.coarser > 0 ? 1u : 0u;
        // 읽은 텍셀의 가운데는 물은 자리에서 성긴 텍셀 하나 안에 있다. 그동안 땅의 깊이가 바뀌는
        // 만큼이 오차다.
        const double texelSize =
            VirtualShadowTexelSize(scene.Levels()[step + page.coarser].projection, 0.0);
        const double direct = scene.LoadDepth(
            step, IntVec2(static_cast<int32>(texel.x), static_cast<int32>(texel.y)));
        const double error = math::Abs(depth - direct) / rays.DepthScale(step);
        CHECK(error < texelSize * 1.5);
    }

    CHECK(coarser > 1000);
}

// 광원 방향과 수직인 법선, 0인 광원 크기, 카메라와 아주 가까운 점에서도 값은 유한하고 범위 안이다.
TEST(VirtualShadowRays_DegenerateInputsStayFinite) {
    SystemAllocator allocator;
    RandomStream random(47);
    const Vec3d toLight = Unit(0.0, 0.0, 1.0);
    const Vec3d camera(0.0, 0.0, 1.0);
    Scene scene(allocator, toLight, camera);
    for (uint32 round = 0; round < 500; ++round) {
        Query query;
        query.camera = camera;
        query.normal = round % 2 == 0 ? Vec3d(1.0, 0.0, 0.0) : Vec3d(0.0, 1.0, 0.0);
        query.position = Vec3d(random.NextFloatInRange(-1.0f, 1.0f), 0.0, 0.01);
        query.rays = 1 + random.NextUInt32Below(8);
        query.samples = 1 + random.NextUInt32Below(8);
        Randomize(random, query);
        const Answer answer = scene.Trace(round % 3 == 0 ? 0.0 : 0.02, query);
        CHECK(answer.visibility >= 0.0 && answer.visibility <= 1.0);
        CHECK(math::IsFinite(answer.distance) && answer.distance >= 0.0);
    }
}

} // namespace rocks::render::virtual_shadow_ray_tests
