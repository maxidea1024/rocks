#include "VirtualShadowRayScene.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowLocalRays.h>
#include <Shared/VirtualShadowLayout.h>
#include <TestSupport/Test.h>

// 지역 광원의 맵 안의 광선이 그림자의 정의와 맞는지 본다(Docs/Design/VirtualShadows 10.8절).
// 방향광은 VirtualShadowRayTests.cpp가 본다.
namespace rocks::render::virtual_shadow_local_ray_tests {

using virtual_shadow_layout::VirtualShadowMapTexels;
using virtual_shadow_ray_scene::DefaultPush;
using virtual_shadow_ray_scene::Far;
using virtual_shadow_ray_scene::HalfPlaneCover;
using virtual_shadow_ray_scene::IsDroppedPage;
using virtual_shadow_ray_scene::Randomize;
using virtual_shadow_ray_scene::Surfaces;
using virtual_shadow_ray_scene::Unit;
using virtual_shadow_rays::Answer;
using virtual_shadow_rays::LocalRays;
using virtual_shadow_rays::Page;
using virtual_shadow_rays::Query;

static_assert(virtual_shadow_rays::LocalMipCount == virtual_shadow_layout::VirtualShadowMipCount);

// 화면의 화소가 카메라에서 1 cm마다 덮는 폭이다(가로 시야각 90도, 화소 1920개).
constexpr double PixelScale = 2.0 / 1920.0;

RenderLightDesc LightAt(RenderLightKind kind, const Vec3d& position) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = position;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 20000.0;
    light.cosOuterCone = 0.5f;
    return light;
}

// 땅과 상자들을 지역 광원의 맵으로 본 것이다.
class Scene {
public:
    Scene(Allocator& allocator, const RenderLightDesc& light) noexcept
        : surfaces_(allocator), faces_(allocator) {
        for (uint32 map = 0; map < VirtualShadowLocalMapCount(light); ++map) {
            CHECK(faces_.TryPushBack(MakeVirtualShadowLocalProjection(light, map)));
        }
    }

    Surfaces& World() noexcept {
        return surfaces_;
    }

    void DropPages(uint32 most) noexcept {
        dropped_ = most;
    }

    Page FindPage(uint32 face, uint32 mip, const IntVec2& page) const noexcept {
        constexpr uint32 Last = virtual_shadow_layout::VirtualShadowMipCount - 1;
        uint32 coarser = 0;
        while (coarser < dropped_ && mip + coarser < Last &&
               IsDroppedPage(face * 8 + mip + coarser,
                             IntVec2(page.x >> coarser, page.y >> coarser))) {
            ++coarser;
        }

        return Page{true, coarser};
    }

    double LoadDepth(uint32 face, uint32 mip, const IntVec2& texel) const noexcept {
        const VirtualShadowProjection& map = faces_[face];
        const double width = static_cast<double>(VirtualShadowMapTexels >> mip);
        const double u = ((texel.x + 0.5) * 2.0 / width - 1.0) / map.scale;
        const double v = (1.0 - (texel.y + 0.5) * 2.0 / width) / map.scale;
        const double w =
            surfaces_.FirstHit(map.origin, map.axisZ + map.axisX * u + map.axisY * v, map.nearZ);
        return w >= Far ? 0.0 : map.nearZ / w;
    }

    Answer Trace(double sourceRadius, const Query& query) const noexcept {
        const LocalRays<Scene> rays(faces_.View(), 0, 0.0, *this);
        return rays.Trace(sourceRadius, query);
    }

    double NearZ() const noexcept {
        return faces_[0].nearZ;
    }

    const Array<VirtualShadowProjection>& Faces() const noexcept {
        return faces_;
    }

private:
    Surfaces surfaces_;
    Array<VirtualShadowProjection> faces_;
    uint32 dropped_ = 0;
};

// 카메라가 distance만큼 떨어져 기본 설정으로 보는 화소다.
Query QueryFrom(const Vec3d& position, double distance) noexcept {
    Query query;
    query.position = position;
    query.push = DefaultPush * distance;
    query.pixelSize = PixelScale * distance;
    return query;
}

double Average(const Scene& scene, double sourceRadius, Query query, uint32 pixels,
               RandomStream& random) noexcept {
    double sum = 0.0;
    for (uint32 pixel = 0; pixel < pixels; ++pixel) {
        Randomize(random, query);
        sum += scene.Trace(sourceRadius, query).visibility;
    }

    return sum / pixels;
}

// 반평면의 반그림자가 광원의 원판에서 가려진 넓이와 같다. 점은 광원 바로 아래와, point 광원의 두
// 면이 만나는 45도 자리다. 식을 보는 시험이라 표본을 넉넉히 쓴다: 막는 것이 가까우면(높이 비 0.15)
// 표본 사이를 어림한 오차가 8개 0.15, 32개 0.05, 128개 0.03으로 준다.
TEST(VirtualShadowLocalRays_PenumbraMatchesTheCoveredDisk) {
    SystemAllocator allocator;
    RandomStream random(51);
    constexpr double Height = 1000.0;
    constexpr double SinRadius = 0.03;
    struct Place {
        RenderLightKind kind;
        double x;
        double y;
    };

    constexpr Place Places[] = {
        {RenderLightKind::Spot, 0.0, 0.0},        {RenderLightKind::Spot, 300.0, -200.0},
        {RenderLightKind::Point, 100.0, 0.0},     {RenderLightKind::Point, 1000.0, 0.0},
        {RenderLightKind::Point, -1000.0, 990.0}, {RenderLightKind::Rect, 0.0, 1000.0}};
    constexpr double Ratios[] = {0.15, 0.3, 0.45};
    double worst = 0.0;
    uint32 partial = 0;
    for (const Place& place : Places) {
        const Vec3d toLight = Vec3d(-place.x, -place.y, Height);
        const double distance = toLight.Length();
        const Vec3d axis = toLight * (1.0 / distance);
        for (const double ratio : Ratios) {
            const double plate = ratio * Height;
            const double center = -plate * axis.x / axis.z;
            const double width = plate / axis.z * SinRadius * 2.0;
            for (int32 step = -6; step <= 6; ++step) {
                // 점은 그대로 두고 판의 가장자리를 옮긴다.
                const double x = center + width * step / 5.0;
                Scene scene(allocator, LightAt(place.kind, Vec3d(0.0, 0.0, Height)));
                scene.World().AddBox(Vec3d(place.x - x, -Far, plate),
                                     Vec3d(Far, Far, plate + 0.01));
                Query query = QueryFrom(Vec3d(place.x, place.y, 0.02), 600.0);
                query.rays = 64;
                query.samples = 128;
                const double visible = Average(scene, SinRadius * distance, query, 32, random);
                const double expected = 1.0 - HalfPlaneCover(axis, SinRadius, x, plate);
                worst = math::Max(worst, math::Abs(visible - expected));
                partial += expected > 0.1 && expected < 0.9 ? 1u : 0u;
            }
        }
    }

    CHECK(partial > 60);
    CHECK(worst < 0.05);
}

// 막는 것이 없는 기운 땅은 자기 그림자를 받지 않는다. 광원의 면은 모두 지평선 위에 있다.
TEST(VirtualShadowLocalRays_BareGroundIsLit) {
    SystemAllocator allocator;
    RandomStream random(52);
    uint32 dark = 0;
    uint32 traced = 0;
    for (uint32 round = 0; round < 200; ++round) {
        const Vec3d normal =
            Unit(random.NextFloatInRange(-0.3f, 0.3f), random.NextFloatInRange(-0.3f, 0.3f), 1.0);
        const RenderLightKind kind =
            round % 3 == 0 ? RenderLightKind::Spot : RenderLightKind::Point;
        const Vec3d position(random.NextFloatInRange(-200.0f, 200.0f),
                             random.NextFloatInRange(-200.0f, 200.0f),
                             random.NextFloatInRange(150.0f, 900.0f));
        Scene scene(allocator, LightAt(kind, position));
        scene.World().SetGround(normal);
        scene.DropPages(round % 4 == 3 ? 2u : 0u);
        const double radius = random.NextFloatInRange(0.0f, 20.0f);
        for (uint32 pixel = 0; pixel < 60; ++pixel) {
            const double spread = kind == RenderLightKind::Spot ? 0.9 : 3.0;
            Vec3d place(position.x + position.z * random.NextFloatInRange(-1.0f, 1.0f) * spread,
                        position.y + position.z * random.NextFloatInRange(-1.0f, 1.0f) * spread,
                        0.0);
            place.z = -(place.x * normal.x + place.y * normal.y) / normal.z;
            const Vec3d toLight = position - place;
            const double distance = toLight.Length();
            if (Dot(normal, toLight) < radius + 0.15 * distance) {
                continue;
            }

            const double away = platform::PlatformMath::Pow(
                2.0, static_cast<double>(random.NextFloatInRange(6.0f, 13.0f)));
            Query query = QueryFrom(place + normal * math::Max(0.02, 0.0005 * away), away);
            query.normal = normal;
            Randomize(random, query);
            const Answer answer = scene.Trace(radius, query);
            dark += answer.visibility < 1.0 ? 1u : 0u;
            ++traced;
        }
    }

    CHECK(traced > 4000);
    CHECK(dark == 0);
}

// 얇은 판 아래에는 빛이 새지 않는다. 막은 거리는 광선을 따라 판까지의 거리다.
TEST(VirtualShadowLocalRays_ThinPlateLeaksNoLight) {
    SystemAllocator allocator;
    RandomStream random(53);
    uint32 leaks = 0;
    double worst = 0.0;
    for (uint32 round = 0; round < 40; ++round) {
        const double light = random.NextFloatInRange(400.0f, 1500.0f);
        const double plate = light * random.NextFloatInRange(0.05f, 0.4f);
        const RenderLightKind kind =
            round % 2 == 0 ? RenderLightKind::Point : RenderLightKind::Spot;
        Scene scene(allocator, LightAt(kind, Vec3d(0.0, 0.0, light)));
        scene.World().AddBox(Vec3d(-9.0e4, -9.0e4, plate), Vec3d(9.0e4, 9.0e4, plate + 0.5));
        scene.DropPages(round % 4 >= 2 ? 2u : 0u);
        for (uint32 pixel = 0; pixel < 60; ++pixel) {
            const double spread = kind == RenderLightKind::Spot ? 0.9 : 1.5;
            const Vec3d place(light * spread * random.NextFloatInRange(-1.0f, 1.0f),
                              light * spread * random.NextFloatInRange(-1.0f, 1.0f), 0.1);
            Query query = QueryFrom(place, random.NextFloatInRange(100.0f, 800.0f));
            Randomize(random, query);
            const Answer answer = scene.Trace(0.005 * light, query);
            leaks += answer.visibility > 0.0 ? 1u : 0u;
            const double distance = (Vec3d(0.0, 0.0, light) - place).Length();
            const double expected = plate * distance / light - query.push;
            worst = math::Max(worst, math::Abs(answer.distance - expected) / (plate + 1.0));
        }
    }

    CHECK(leaks == 0);
    CHECK(worst < 0.1);
}

// 벽에 닿은 바닥은 벽의 밑에서부터 어둡다. 벽의 앞은 밝다.
TEST(VirtualShadowLocalRays_ContactShadowStartsAtTheWall) {
    SystemAllocator allocator;
    RandomStream random(54);
    Scene scene(allocator, LightAt(RenderLightKind::Point, Vec3d(400.0, 0.0, 400.0)));
    scene.World().AddBox(Vec3d(0.0, -Far, -10.0), Vec3d(20.0, Far, 200.0));
    uint32 wrong = 0;
    for (uint32 pixel = 0; pixel < 2000; ++pixel) {
        const bool behind = pixel % 2 == 0;
        // 벽의 그림자는 x가 −400일 때까지다. 반그림자만큼 안쪽을 본다.
        const Vec3d place(behind ? random.NextFloatInRange(-330.0f, -0.5f)
                                 : random.NextFloatInRange(21.0f, 380.0f),
                          random.NextFloatInRange(-200.0f, 200.0f), 0.1);
        Query query = QueryFrom(place, 300.0);
        query.push = 0.0;
        Randomize(random, query);
        const double visible = scene.Trace(2.0, query).visibility;
        wrong += visible != (behind ? 0.0 : 1.0) ? 1u : 0u;
    }

    CHECK(wrong == 0);
}

// 크기가 없는 광원은 시작점만 읽으므로 답은 0이나 1이고, 광선을 여러 번 쏘아도 같은 자리를 본다.
TEST(VirtualShadowLocalRays_PointSourceReadsTheStartOnly) {
    SystemAllocator allocator;
    RandomStream random(55);
    Scene scene(allocator, LightAt(RenderLightKind::Spot, Vec3d(0.0, 0.0, 1000.0)));
    scene.World().AddBox(Vec3d(0.0, -Far, 300.0), Vec3d(Far, Far, 301.0));
    uint32 wrong = 0;
    for (uint32 pixel = 0; pixel < 1000; ++pixel) {
        const bool under = pixel % 2 == 0;
        const Vec3d place(under ? random.NextFloatInRange(2.0f, 400.0f)
                                : random.NextFloatInRange(-400.0f, -2.0f),
                          0.0, 0.05);
        Query query = QueryFrom(place, 400.0);
        Randomize(random, query);
        const double visible = scene.Trace(0.0, query).visibility;
        wrong += visible != (under ? 0.0 : 1.0) ? 1u : 0u;
    }

    CHECK(wrong == 0);
}

// 가까운 면 안팎의 점, 광원보다 큰 광원, 광원 쪽과 수직인 법선에서도 값은 유한하고 범위 안이다.
// 아무 것도 없는 곳은 밝다.
TEST(VirtualShadowLocalRays_DegenerateInputsStayFinite) {
    SystemAllocator allocator;
    RandomStream random(56);
    const Vec3d position(0.0, 0.0, 5000.0);
    const RenderLightKind kinds[] = {RenderLightKind::Spot, RenderLightKind::Point,
                                     RenderLightKind::Rect};
    for (const RenderLightKind kind : kinds) {
        Scene scene(allocator, LightAt(kind, position));
        for (uint32 round = 0; round < 2000; ++round) {
            const Vec3d away =
                Unit(random.NextFloatInRange(-1.0f, 1.0f), random.NextFloatInRange(-1.0f, 1.0f),
                     random.NextFloatInRange(-1.0f, 1.0f));
            const double distance = scene.NearZ() * random.NextFloatInRange(0.1f, 12.0f);
            Query query = QueryFrom(position + away * distance, 200.0);
            query.normal = round % 2 == 0 ? Unit(-away.y, away.x, 0.0) : away * -1.0;
            query.rays = 1 + random.NextUInt32Below(8);
            query.samples = 1 + random.NextUInt32Below(8);
            Randomize(random, query);
            const Answer answer = scene.Trace(random.NextFloatInRange(0.0f, 100.0f), query);
            CHECK(answer.visibility == 1.0);
            CHECK(math::IsFinite(answer.distance) && answer.distance >= 0.0);
        }
    }
}

} // namespace rocks::render::virtual_shadow_local_ray_tests
