#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowSettings.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 가상 그림자의 맵 고르기와 투영, 표의 크기 시험이다(Docs/Design/VirtualShadows 7.2절 VS1). 식을
// 옮겨 적지 않고 정의로 견준다: 고른 단계가 점을 담는가, 카메라가 움직여도 같은 자리가 같은
// 페이지인가, 표를 만든 mip보다 또렷한 것을 읽는 화소가 없는가.
using namespace rocks;

namespace virtual_shadow_map_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

constexpr double MapTexels = VirtualShadowMapTexels;

Vec3d RandomDirection(RandomStream& random) noexcept {
    for (;;) {
        const Vec3d candidate(random.NextFloatInRange(-1.0f, 1.0f),
                              random.NextFloatInRange(-1.0f, 1.0f),
                              random.NextFloatInRange(-1.0f, 1.0f));
        const double length = candidate.Length();
        if (length > 0.05 && length <= 1.0) {
            return candidate * (1.0 / length);
        }
    }
}

// 방향과 접선이 임의인 광원이다.
RenderLightDesc RandomLight(RandomStream& random, RenderLightKind kind) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.direction = RandomDirection(random);
    Vec3d side = Cross(light.direction, RandomDirection(random));
    while (side.Length() < 0.05) {
        side = Cross(light.direction, RandomDirection(random));
    }

    light.tangent = side * (1.0 / side.Length());
    light.castShadows = true;
    return light;
}

RenderView MakeView(const Vec3d& location, double yaw, double fieldOfView, IntVec2 size) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = location;
    desc.cameraRotation = Rotator<double>(-15.0, yaw, 0.0);
    desc.horizontalFov = fieldOfView * math::Pi<double> / 180.0;
    desc.renderSize = size;
    desc.bufferSize = size;
    desc.nearPlane = 10.0;
    return MakeRenderView(desc).Value();
}

RenderView MakeOrthoView(const Vec3d& location, double width, IntVec2 size) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.projection = ViewProjection::Orthographic;
    desc.cameraLocation = location;
    desc.orthoWidth = width;
    desc.renderSize = size;
    desc.bufferSize = size;
    return MakeRenderView(desc).Value();
}

bool InsideMap(const Vec2d& texel) noexcept {
    return texel.x >= 0.0 && texel.x < MapTexels && texel.y >= 0.0 && texel.y < MapTexels;
}

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

} // namespace

// 단계의 넓이: 맡는 반지름은 2^(L+1), texel은 2^(L−11), 페이지는 2^(L−4) cm다.
TEST(VirtualShadowClipmap_LevelSizes) {
    RandomStream random(3);
    const RenderLightDesc light = RandomLight(random, RenderLightKind::Directional);
    for (int32 level = 0; level <= VirtualShadowMaxClipmapLevel; ++level) {
        const double texel = platform::PlatformMath::Pow(2.0, static_cast<double>(level - 11));
        const VirtualShadowClipmapLevel map =
            MakeVirtualShadowClipmapLevel(light, Vec3d(100.0, -50.0, 20.0), level, 0.0);
        CHECK(VirtualShadowClipmapRadius(level) ==
              platform::PlatformMath::Pow(2.0, static_cast<double>(level + 1)));
        CHECK(Near(VirtualShadowTexelSize(map.projection, 0.0) / texel, 1.0, 1e-12));
        CHECK(map.projection.orthographic && map.level == level);
    }
}

// 고른 단계의 맵이 그 점을 담는다. 치우침이 음수여도, 카메라가 원점에서 1000 km 떨어져 있어도
// 그렇다.
TEST(VirtualShadowClipmap_ChosenLevelHoldsThePoint) {
    RandomStream random(11);
    const double origins[] = {0.0, 1.0e4, 1.0e8};
    for (const double origin : origins) {
        for (uint32 trial = 0; trial < 2000; ++trial) {
            const RenderLightDesc light = RandomLight(random, RenderLightKind::Directional);
            const Vec3d camera = RandomDirection(random) * origin;
            const double distance = platform::PlatformMath::Pow(
                2.0, static_cast<double>(random.NextFloatInRange(0.0f, 22.9f)));
            const Vec3d point = camera + RandomDirection(random) * distance;
            const double setting = random.NextFloatInRange(-6.0f, 3.0f);
            const double screen = random.NextFloatInRange(-3.0f, 4.0f);
            const double pool = random.NextFloatInRange(0.0f, 2.0f);
            const double depth = VirtualShadowCameraDepth(light, camera);
            const int32 levels[] = {
                VirtualShadowClipmapLevelAt(distance,
                                            VirtualShadowClipmapBias(setting, screen, pool)),
                VirtualShadowOrthoClipmapLevelAt(distance, setting, screen, pool)};
            for (const int32 level : levels) {
                CHECK(VirtualShadowClipmapRadius(math::Max(level, 0)) > distance * 0.999999);
                const VirtualShadowClipmapLevel map =
                    MakeVirtualShadowClipmapLevel(light, camera, math::Max(level, 0), depth);
                const Vec4d clip = VirtualShadowClipOf(map.projection, point);
                CHECK(InsideMap(VirtualShadowTexelOf(clip)));
                CHECK(clip.z > 0.0 && clip.z < 1.0 && clip.w == 1.0);
                // 반지름의 절반만큼(맵 폭의 1/8) 더 남는다.
                const Vec2d texel = VirtualShadowTexelOf(clip);
                CHECK(texel.x >= MapTexels / 8.0 - 1.0 && texel.x <= MapTexels * 7.0 / 8.0 + 1.0);
                CHECK(texel.y >= MapTexels / 8.0 - 1.0 && texel.y <= MapTexels * 7.0 / 8.0 + 1.0);
            }
        }
    }
}

// 카메라를 옮기면 같은 월드 점의 페이지 주소가 VirtualShadowClipmapPageShift만큼 움직이고, 저장된
// 깊이의 뜻은 그대로다.
TEST(VirtualShadowClipmap_MovingTheCameraKeepsPages) {
    RandomStream random(23);
    uint32 kept = 0;
    uint32 dropped = 0;
    const double origins[] = {0.0, 1.0e8};
    for (const double origin : origins) {
        for (uint32 trial = 0; trial < 3000; ++trial) {
            const RenderLightDesc light = RandomLight(random, RenderLightKind::Directional);
            const int32 level = random.NextInt32InRange(6, 22);
            const double radius = VirtualShadowClipmapRadius(level);
            const Vec3d before = RandomDirection(random) * origin;
            const Vec3d after =
                before + RandomDirection(random) * (radius * random.NextFloatInRange(0.0f, 6.0f));
            const double depth = VirtualShadowCameraDepth(light, before);
            const VirtualShadowClipmapLevel previous =
                MakeVirtualShadowClipmapLevel(light, before, level, depth);
            const VirtualShadowClipmapLevel current =
                MakeVirtualShadowClipmapLevel(light, after, level, depth);
            const Vec3d point = before + RandomDirection(random) * radius;
            const Vec4d old = VirtualShadowClipOf(previous.projection, point);
            const Vec4d now = VirtualShadowClipOf(current.projection, point);
            const Vec2d oldTexel = VirtualShadowTexelOf(old);
            const Vec2d nowTexel = VirtualShadowTexelOf(now);
            IntVec2 shift(77, 77);
            if (!VirtualShadowClipmapPageShift(previous, current, shift)) {
                ++dropped;
                CHECK((shift == IntVec2(77, 77)));
                // 겹치지 않는다: 중심이 어느 축으로든 맵의 폭 이상 떨어져 있다.
                CHECK(math::Abs(oldTexel.x - nowTexel.x) >= MapTexels - 0.5 ||
                      math::Abs(oldTexel.y - nowTexel.y) >= MapTexels - 0.5);
                continue;
            }

            ++kept;
            const double tolerance = origin > 0.0 ? 1.0e-3 : 1.0e-6;
            CHECK(Near(oldTexel.x + shift.x * static_cast<double>(VirtualShadowPageTexels),
                       nowTexel.x, tolerance));
            CHECK(Near(oldTexel.y + shift.y * static_cast<double>(VirtualShadowPageTexels),
                       nowTexel.y, tolerance));
            CHECK(Near(old.z, now.z, 1.0e-9));
        }
    }

    CHECK(kept > 1000 && dropped > 500);
    // 단계가 다르면 옮길 수 없다.
    const RenderLightDesc light = RandomLight(random, RenderLightKind::Directional);
    IntVec2 shift;
    CHECK(!VirtualShadowClipmapPageShift(MakeVirtualShadowClipmapLevel(light, Vec3d(), 8, 0.0),
                                         MakeVirtualShadowClipmapLevel(light, Vec3d(), 9, 0.0),
                                         shift));
}

// 다음 단계로 가는 이동: 이 단계의 모든 페이지에서, 페이지 한가운데의 월드 점이 다음 단계의 그
// 페이지에 있다.
TEST(VirtualShadowClipmap_NextLevelCoversEveryPage) {
    RandomStream random(31);
    for (uint32 trial = 0; trial < 60; ++trial) {
        const RenderLightDesc light = RandomLight(random, RenderLightKind::Directional);
        const int32 level = random.NextInt32InRange(0, 21);
        const Vec3d camera = RandomDirection(random) *
                             platform::PlatformMath::Pow(
                                 2.0, static_cast<double>(random.NextFloatInRange(0.0f, 24.0f)));
        const VirtualShadowClipmapLevel fine =
            MakeVirtualShadowClipmapLevel(light, camera, level, 0.0);
        const VirtualShadowClipmapLevel coarse =
            MakeVirtualShadowClipmapLevel(light, camera, level + 1, 0.0);
        const IntVec2 offset = VirtualShadowNextLevelOffset(fine, coarse);
        const double texel = VirtualShadowTexelSize(fine.projection, 0.0);
        uint32 wrong = 0;
        for (int32 y = 0; y < static_cast<int32>(VirtualShadowMapPages); ++y) {
            for (int32 x = 0; x < static_cast<int32>(VirtualShadowMapPages); ++x) {
                const double u = (x + 0.5) * VirtualShadowPageTexels - MapTexels / 2.0;
                const double v = (y + 0.5) * VirtualShadowPageTexels - MapTexels / 2.0;
                const Vec3d point = fine.projection.origin + fine.projection.axisX * (u * texel) -
                                    fine.projection.axisY * (v * texel);
                const Vec2d there =
                    VirtualShadowTexelOf(VirtualShadowClipOf(coarse.projection, point));
                const IntVec2 page((x >> 1) + offset.x, (y >> 1) + offset.y);
                const bool same = math::FloorToInt32(there.x / VirtualShadowPageTexels) == page.x &&
                                  math::FloorToInt32(there.y / VirtualShadowPageTexels) == page.y;
                wrong += !same || !InsideMap(there) ? 1 : 0;
            }
        }

        CHECK(wrong == 0);
    }
}

// 깊이 중심은 카메라가 깊이 범위의 9/10 안에 있는 동안 그대로 쓴다. 그동안 맡는 구 전체가 [0, 1]
// 안의 깊이를 갖는다.
TEST(VirtualShadowClipmap_DepthCenterHolds) {
    RandomStream random(41);
    const RenderLightDesc light = RandomLight(random, RenderLightKind::Directional);
    const Vec3d forward = LightShadowBasis(light).z;
    for (int32 level = 0; level <= 22; ++level) {
        const double radius = VirtualShadowClipmapRadius(level);
        CHECK(VirtualShadowDepthHolds(level, 5.0, 5.0));
        CHECK(VirtualShadowDepthHolds(level, radius * 898.0, 0.0));
        CHECK(VirtualShadowDepthHolds(level, radius * -898.0, 0.0));
        CHECK(!VirtualShadowDepthHolds(level, radius * 900.0, 0.0));
        CHECK(!VirtualShadowDepthHolds(level, radius * -900.0, 0.0));
        const Vec3d camera = forward * (radius * 898.0);
        const VirtualShadowClipmapLevel map =
            MakeVirtualShadowClipmapLevel(light, camera, level, 0.0);
        const double nearer = VirtualShadowClipOf(map.projection, camera - forward * radius).z;
        const double farther = VirtualShadowClipOf(map.projection, camera + forward * radius).z;
        // 광원에 가까울수록 크다.
        CHECK(nearer > farther && farther > 0.0 && nearer < 1.0);
    }
}

// 행렬이 식과 같은 clip을 낸다.
TEST(VirtualShadowProjection_MatrixMatchesTheFormula) {
    RandomStream random(53);
    for (uint32 trial = 0; trial < 500; ++trial) {
        const RenderLightKind kinds[] = {RenderLightKind::Directional, RenderLightKind::Spot,
                                         RenderLightKind::Point, RenderLightKind::Rect};
        RenderLightDesc light = RandomLight(random, kinds[trial % 4]);
        light.position = RandomDirection(random) * 1.0e6;
        light.cosOuterCone = random.NextFloatInRange(0.1f, 0.99f);
        VirtualShadowProjection projection;
        if (light.kind == RenderLightKind::Directional) {
            projection =
                MakeVirtualShadowClipmapLevel(light, light.position, 12,
                                              VirtualShadowCameraDepth(light, light.position))
                    .projection;
        } else {
            const uint32 maps = VirtualShadowLocalMapCount(light);
            CHECK(maps == (light.kind == RenderLightKind::Spot ? 1u : 6u));
            projection = MakeVirtualShadowLocalProjection(light, trial % maps);
        }

        const Vec3d local = RandomDirection(random) * 3000.0;
        const Vec4d expected = VirtualShadowClipOf(projection, projection.origin + local);
        const Vec4d clip = VirtualShadowOriginToClip(projection)
                               .TransformVector4(Vec4d(local.x, local.y, local.z, 1.0));
        const double tolerance = 1.0e-5;
        CHECK(Near(clip.x, expected.x, tolerance) && Near(clip.y, expected.y, tolerance) &&
              Near(clip.z, expected.z, tolerance) && Near(clip.w, expected.w, tolerance));
    }

    RenderLightDesc sun;
    sun.kind = RenderLightKind::Directional;
    CHECK(VirtualShadowLocalMapCount(sun) == 0);
}

// point의 어느 방향이든 면 하나 이상이 담는다. spot의 맵은 바깥 원뿔을 담는다. 깊이는 가까울수록
// 크다.
TEST(VirtualShadowProjection_LocalMapsCoverTheLight) {
    RandomStream random(61);
    RenderLightDesc point = RandomLight(random, RenderLightKind::Point);
    point.position = Vec3d(300.0, -200.0, 50.0);
    for (uint32 trial = 0; trial < 5000; ++trial) {
        const Vec3d direction = RandomDirection(random);
        uint32 holders = 0;
        for (uint32 face = 0; face < VirtualShadowLocalMapCount(point); ++face) {
            const VirtualShadowProjection map = MakeVirtualShadowLocalProjection(point, face);
            const Vec4d clip = VirtualShadowClipOf(map, point.position + direction * 100.0);
            holders += clip.w > 0.0 && math::Abs(clip.x) <= clip.w && math::Abs(clip.y) <= clip.w
                           ? 1u
                           : 0u;
        }

        CHECK(holders >= 1);
    }

    const float cosines[] = {0.05f, 0.5f, 0.9f, 0.999f};
    for (const float cosine : cosines) {
        RenderLightDesc spot = RandomLight(random, RenderLightKind::Spot);
        spot.cosOuterCone = cosine;
        const VirtualShadowProjection map = MakeVirtualShadowLocalProjection(spot, 0);
        const ShadowBasis basis = LightShadowBasis(spot);
        const double sine = math::Sqrt(1.0 - static_cast<double>(cosine) * cosine);
        for (uint32 step = 0; step < 64; ++step) {
            const double angle = step * 2.0 * math::Pi<double> / 64.0;
            const Vec3d edge = basis.z * static_cast<double>(cosine) +
                               basis.x * (sine * math::Cos(angle)) +
                               basis.y * (sine * math::Sin(angle));
            const Vec4d clip = VirtualShadowClipOf(map, spot.position + edge * 500.0);
            CHECK(clip.w > 0.0 && math::Abs(clip.x) <= clip.w * (1.0 + 1.0e-6) &&
                  math::Abs(clip.y) <= clip.w * (1.0 + 1.0e-6));
        }

        const Vec4d nearer = VirtualShadowClipOf(map, spot.position + basis.z * 10.0);
        const Vec4d farther = VirtualShadowClipOf(map, spot.position + basis.z * 20.0);
        CHECK(nearer.z / nearer.w > farther.z / farther.w && farther.z > 0.0);
        CHECK(Near(nearer.z / nearer.w, ShadowSpotMinNear / 10.0, 1.0e-12));
    }

    // 투영 하나가 담지 못하는 원뿔은 89°로 자른다. 배율이 0이나 음수가 되지 않는다.
    RenderLightDesc wide = RandomLight(random, RenderLightKind::Spot);
    wide.cosOuterCone = -0.5f;
    CHECK(MakeVirtualShadowLocalProjection(wide, 0).scale > 0.01);
}

// 치우침: 설정 값을 움직임으로 잇고, 광원의 해상도 배율 두 배는 한 단계다. 합은 0 아래로 내려가지
// 않고 풀의 치우침은 그 위에 더한다.
TEST(VirtualShadowDetail_BiasRules) {
    const VirtualShadowResolutionBias bias{0.5f, 1.5f};
    CHECK(Near(VirtualShadowSettingBias(bias, 0.0, 1.0f), 0.5, 1e-9));
    CHECK(Near(VirtualShadowSettingBias(bias, 1.0, 1.0f), 1.5, 1e-9));
    CHECK(Near(VirtualShadowSettingBias(bias, 0.25, 1.0f), 0.75, 1e-9));
    CHECK(Near(VirtualShadowSettingBias(bias, 7.0, 2.0f), 0.5, 1e-9));
    CHECK(Near(VirtualShadowSettingBias(bias, -1.0, 0.25f), 2.5, 1e-9));
    // 움직일 때의 값이 더 또렷하면 쓰지 않는다. 움직이는 동안 그릴 것이 늘어나서는 안 된다.
    CHECK(Near(VirtualShadowSettingBias({0.5f, -1.0f}, 1.0, 1.0f), 0.5, 1e-9));
    CHECK(VirtualShadowClipmapBias(-3.0, 1.0, 0.0) == 0.0);
    CHECK(VirtualShadowClipmapBias(-3.0, 1.0, 1.5) == 1.5);
    CHECK(VirtualShadowClipmapBias(1.0, 0.25, 0.5) == 1.75);
    CHECK(VirtualShadowClipmapBias(1.0, 0.25, -4.0) == 1.25);
    // 단계는 거리가 두 배일 때 하나 는다. 거리 0도 유한한 값이다.
    CHECK(VirtualShadowClipmapLevelAt(1024.0, 0.0) == 10);
    CHECK(VirtualShadowClipmapLevelAt(2048.0, 0.0) == 11);
    CHECK(VirtualShadowClipmapLevelAt(1024.0, 0.99) == 10);
    CHECK(VirtualShadowClipmapLevelAt(1024.0, 1.0) == 11);
    CHECK(VirtualShadowClipmapLevelAt(0.0, 0.0) < 0);
}

// WPO를 끄는 문턱은 단계에서 셋을 뺀 것(과 치우침)이고, 단계마다 거리가 두 배(제곱은 네 배)다.
TEST(VirtualShadowDetail_WorldOffsetRanges) {
    CHECK(VirtualShadowWorldOffsetShift(0.0, 3) == -3);
    CHECK(VirtualShadowWorldOffsetShift(0.25, 3) == -3);
    CHECK(VirtualShadowWorldOffsetShift(1.0, 3) == -4);
    CHECK(VirtualShadowWorldOffsetShift(1.75, 3) == -4);
    // 설정이 하나 줄면 움직이는 마지막 단계도 하나 준다.
    CHECK(VirtualShadowWorldOffsetShift(0.25, 1) == -1);
    CHECK(VirtualShadowWorldOffsetShift(0.0, 0) == 0);
    // 단계 10이면 2^7 = 128 cm다.
    CHECK(VirtualShadowWorldOffsetRange(10, -3) == 16384.0);
    CHECK(VirtualShadowWorldOffsetRange(11, -3) == 65536.0);
    CHECK(VirtualShadowWorldOffsetRange(3, -4) == 0.25);
}

// 단계를 읽는 점은 모두 그 단계의 깊이 끝보다 광원에 가깝다. 빛의 방향으로 그만큼 떨어진 점이
// 끝이다.
TEST(VirtualShadowDetail_DynamicDepthEndHoldsTheReadPoints) {
    RandomStream random(71);
    const RenderLightDesc sun = RandomLight(random, RenderLightKind::Directional);
    const Vec3d camera(4.0e5, -7.0e5, 3.0e4);
    for (uint32 round = 0; round < 4000; ++round) {
        const int32 level = static_cast<int32>(6 + random.NextUInt32Below(12));
        const double bias = random.NextFloatInRange(0.0f, 2.0f);
        // 깊이 중심은 카메라에서 벗어나 있을 수 있다.
        const double radius = VirtualShadowClipmapRadius(level);
        const double depth = VirtualShadowCameraDepth(sun, camera) +
                             random.NextFloatInRange(-100.0f, 100.0f) * radius;
        const VirtualShadowProjection projection =
            MakeVirtualShadowClipmapLevel(sun, camera, level, depth).projection;
        const double end = VirtualShadowDynamicDepthEnd(projection, camera, level, bias);
        const Vec3d offset(random.NextFloatInRange(-1.0f, 1.0f),
                           random.NextFloatInRange(-1.0f, 1.0f),
                           random.NextFloatInRange(-1.0f, 1.0f));
        const Vec3d point = camera + offset * radius;
        if (VirtualShadowClipmapLevelAt((point - camera).Length(), bias) <= level) {
            CHECK(VirtualShadowClipOf(projection, point).z > end);
        }

        const double reach = radius * platform::PlatformMath::Pow(2.0, -bias);
        const Vec3d edge = camera + projection.axisZ * reach;
        CHECK(Near(VirtualShadowClipOf(projection, edge).z, end, 1.0e-9));
    }
}

// 화면 화소와 그림자 texel의 크기가 맞는다: 치우침이 화면 값 하나뿐이면 texel은 화소의 0.5–4배
// 안이다. 원근은 거리에, 직교는 거리와 상관없이 화소 크기에 따른다.
TEST(VirtualShadowDetail_TexelsMatchPixels) {
    const IntVec2 sizes[] = {IntVec2(640, 360), IntVec2(1920, 1080), IntVec2(3840, 2160)};
    const double angles[] = {30.0, 60.0, 90.0};
    for (const IntVec2& size : sizes) {
        for (const double angle : angles) {
            const RenderView view = MakeView(Vec3d(), 0.0, angle, size);
            const double screen = VirtualShadowScreenBias(view);
            for (double distance = 100.0; distance < 1.0e6; distance *= 1.7) {
                const int32 level = VirtualShadowClipmapLevelAt(
                    distance, VirtualShadowClipmapBias(0.0, screen, 0.0));
                const double texel =
                    platform::PlatformMath::Pow(2.0, static_cast<double>(level - 11));
                const double ratio = texel / VirtualShadowPixelSize(view, distance);
                // 치우침이 0에서 잘리면 texel은 더 성길 수 있다.
                CHECK(ratio > 0.99 && (screen < 0.0 || ratio < 2.01));
            }
        }

        const RenderView ortho = MakeOrthoView(Vec3d(), 5000.0, size);
        const double pixel = 5000.0 / size.x;
        CHECK(Near(VirtualShadowPixelSize(ortho, 1.0), pixel, 1.0e-6 * pixel));
        CHECK(Near(VirtualShadowPixelSize(ortho, 900.0), pixel, 1.0e-6 * pixel));
        const int32 level =
            VirtualShadowOrthoClipmapLevelAt(1.0, 0.0, VirtualShadowScreenBias(ortho), 0.0);
        const double ratio =
            platform::PlatformMath::Pow(2.0, static_cast<double>(level - 11)) / pixel;
        CHECK(ratio > 0.99 && ratio < 2.01);
        // 멀면 담는 쪽이 이긴다.
        CHECK(VirtualShadowOrthoClipmapLevelAt(1.0e6, 0.0, VirtualShadowScreenBias(ortho), 0.0) ==
              19);
    }
}

// 표를 만든 mip보다 또렷한 mip을 읽는 화소가 없다: 감쇠 구 안이고 화면에 보이는 임의의 점.
TEST(VirtualShadowDetail_FinestMipBoundsEveryPixel) {
    RandomStream random(71);
    const RenderLightKind kinds[] = {RenderLightKind::Spot, RenderLightKind::Point,
                                     RenderLightKind::Rect};
    uint32 seen = 0;
    double tightest = 1.0e9;
    for (uint32 trial = 0; trial < 400; ++trial) {
        RenderLightDesc light = RandomLight(random, kinds[trial % 3]);
        light.position = RandomDirection(random) * random.NextFloatInRange(0.0f, 20000.0f);
        light.attenuationRadius = random.NextFloatInRange(50.0f, 5000.0f);
        light.cosOuterCone = random.NextFloatInRange(0.1f, 0.98f);
        const double bias = random.NextFloatInRange(-3.0f, 3.0f);
        const RenderView view =
            trial % 5 == 0 ? MakeOrthoView(Vec3d(), 4000.0, IntVec2(1280, 720))
                           : MakeView(Vec3d(), random.NextFloatInRange(0.0f, 360.0f),
                                      random.NextFloatInRange(20.0f, 110.0f), IntVec2(1280, 720));
        const double finest = VirtualShadowFinestMip(view, light, bias);
        for (uint32 sample = 0; sample < 400; ++sample) {
            const Vec3d point =
                light.position + RandomDirection(random) * (light.attenuationRadius *
                                                            random.NextFloatInRange(0.01f, 1.0f));
            const Vec3d relative = point - view.cameraLocation;
            const Vec4d clip = view.translatedWorldToClipNoJitter.TransformVector4(
                Vec4d(relative.x, relative.y, relative.z, 1.0));
            const Vec4d eye = view.translatedWorldToView.TransformVector4(
                Vec4d(relative.x, relative.y, relative.z, 1.0));
            if (clip.w <= 0.0 || math::Abs(clip.x) > clip.w || math::Abs(clip.y) > clip.w ||
                eye.z < view.nearPlane) {
                continue;
            }

            for (uint32 map = 0; map < VirtualShadowLocalMapCount(light); ++map) {
                const VirtualShadowProjection projection =
                    MakeVirtualShadowLocalProjection(light, map);
                const Vec4d place = VirtualShadowClipOf(projection, point);
                if (place.w <= 0.0 || math::Abs(place.x) > place.w ||
                    math::Abs(place.y) > place.w) {
                    continue;
                }

                ++seen;
                const double mip = VirtualShadowLocalMip(projection, place.w,
                                                         VirtualShadowPixelSize(view, eye.z), bias);
                CHECK(mip >= finest - 1.0e-9);
                tightest = math::Min(tightest, mip - finest);
            }
        }
    }

    CHECK(seen > 1000);
    // 하한이 쓸모없이 낮지 않다.
    CHECK(tightest < 1.0);
}

// 가장 또렷한 mip: 또렷해지는 쪽은 바로, 성겨지는 쪽은 반 단계를 넘어야 따른다.
TEST(VirtualShadowDetail_FirstMipHysteresis) {
    CHECK(SelectVirtualShadowFirstMip(-3.0, VirtualShadowNoMip) == 0);
    CHECK(SelectVirtualShadowFirstMip(2.7, VirtualShadowNoMip) == 2);
    CHECK(SelectVirtualShadowFirstMip(12.0, VirtualShadowNoMip) == 7);
    CHECK(SelectVirtualShadowFirstMip(1.99, 2) == 1);
    CHECK(SelectVirtualShadowFirstMip(3.01, 2) == 2);
    CHECK(SelectVirtualShadowFirstMip(3.49, 2) == 2);
    CHECK(SelectVirtualShadowFirstMip(3.5, 2) == 3);
    CHECK(SelectVirtualShadowFirstMip(5.2, 2) == 4);
    CHECK(SelectVirtualShadowFirstMip(20.0, 7) == 7);
    // 고른 값은 언제나 필요한 mip보다 성기지 않다.
    RandomStream random(83);
    uint32 previous = VirtualShadowNoMip;
    for (uint32 step = 0; step < 2000; ++step) {
        const double finest = random.NextFloatInRange(-1.0f, 9.0f);
        previous = SelectVirtualShadowFirstMip(finest, previous);
        CHECK(previous < VirtualShadowMipCount);
        CHECK(static_cast<double>(previous) <= math::Max(finest, 0.0));
    }
}

// 표의 칸 수와 mip의 자리다.
TEST(VirtualShadowTables_CellCounts) {
    CHECK(VirtualShadowLocalCells(0).table == 21888);
    CHECK(VirtualShadowLocalCells(7).table == 64 && VirtualShadowLocalCells(7).flags == 1);
    CHECK((VirtualShadowLocalCells(9) == VirtualShadowLocalCells(7)));
    CHECK(VirtualShadowClipmapCells().table == 16384);
    CHECK(VirtualShadowClipmapCells().flags == 21845 && VirtualShadowClipmapCells().mask == 21845);
    CHECK(VirtualShadowClipmapCells().Bytes() == uint64{4} * (16384 + 21845 + 2 * 21845));
    for (uint32 first = 0; first < VirtualShadowMipCount; ++first) {
        uint32 offset = 0;
        uint32 flags = 0;
        for (uint32 mip = first; mip < VirtualShadowMipCount; ++mip) {
            CHECK(VirtualShadowMipOffset(first, mip) == offset);
            const uint32 side = VirtualShadowMapPages >> mip;
            offset += side * side;
            for (uint32 level = side; level != 0; level /= 2) {
                flags += level * level;
            }
        }

        CHECK(VirtualShadowLocalCells(first).table == (offset + 63) / 64 * 64);
        CHECK(VirtualShadowLocalCells(first).flags == flags);
        CHECK(VirtualShadowLocalCells(first).mask == 0);
    }
}

// 상한을 넘으면 먼 광원부터 낮춘다.
TEST(VirtualShadowTables_FitLowersFarLightsFirst) {
    SystemAllocator allocator;
    VirtualShadowTableRequest requests[] = {{6, 0, 100.0}, {6, 0, 900.0}, {1, 0, 500.0}};
    const auto total = [&requests](uint64 fixed) noexcept {
        for (const VirtualShadowTableRequest& request : requests) {
            fixed += request.mapCount * VirtualShadowLocalCells(request.firstMip).Bytes();
        }

        return fixed;
    };
    const Span<VirtualShadowTableRequest> view(requests, 3);
    const uint64 all = total(1000);
    auto fits = FitVirtualShadowTables(view, 1000, all, allocator);
    REQUIRE(fits);
    CHECK(fits.Value() == 0 && total(1000) == all);
    // 한 바이트가 모자라면 가장 먼 광원 하나만 한 단계 낮춘다.
    auto one = FitVirtualShadowTables(view, 1000, all - 1, allocator);
    REQUIRE(one);
    CHECK(one.Value() == 1);
    CHECK(requests[0].firstMip == 0 && requests[1].firstMip == 1 && requests[2].firstMip == 0);
    // 더 줄일 때도 먼 광원부터 차례로 한 단계씩이다. 앞의 둘이 줄인 만큼으로 한 바이트가 모자라면
    // 가장 가까운 광원까지 간다.
    const uint64 levels[] = {VirtualShadowLocalCells(0).Bytes(), VirtualShadowLocalCells(1).Bytes(),
                             VirtualShadowLocalCells(2).Bytes()};
    const uint64 saved = 6 * (levels[1] - levels[2]) + (levels[0] - levels[1]);
    auto two = FitVirtualShadowTables(view, 1000, total(1000) - saved - 1, allocator);
    REQUIRE(two);
    CHECK(requests[1].firstMip == 2 && requests[2].firstMip == 1 && requests[0].firstMip == 1);
    CHECK(two.Value() == 3);
    // 맞출 수 없으면 모두 마지막 mip에서 멈춘다.
    auto least = FitVirtualShadowTables(view, 1000, 0, allocator);
    REQUIRE(least);
    CHECK(least.Value() == 3);
    for (const VirtualShadowTableRequest& request : requests) {
        CHECK(request.firstMip == VirtualShadowMipCount - 1);
    }

    // 이미 끝까지 낮췄으면 낮춘 수는 0이다.
    auto again = FitVirtualShadowTables(view, 1000, 0, allocator);
    REQUIRE(again);
    CHECK(again.Value() == 0);
}

// 점 광원 1000개도 상한 안에 든다. 메모리가 모자라면 요청을 바꾸지 않는다.
TEST(VirtualShadowTables_FitManyLights) {
    SystemAllocator allocator;
    Array<VirtualShadowTableRequest> requests(allocator);
    for (uint32 index = 0; index < 1000; ++index) {
        REQUIRE(requests.TryPushBack({6, 0, static_cast<double>((index * 7919u) % 1000u)}));
    }

    test::NFailAllocator failing(allocator);
    failing.FailFromAttempt(1);
    auto failed =
        FitVirtualShadowTables(requests.View(), 0, VirtualShadowTableBudgetBytes, failing);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    for (const VirtualShadowTableRequest& request : requests) {
        CHECK(request.firstMip == 0);
    }

    auto fit = FitVirtualShadowTables(requests.View(), 0, VirtualShadowTableBudgetBytes, allocator);
    REQUIRE(fit);
    CHECK(fit.Value() == 1000);
    uint64 bytes = 0;
    for (const VirtualShadowTableRequest& far : requests) {
        bytes += far.mapCount * VirtualShadowLocalCells(far.firstMip).Bytes();
        // 가까운 광원이 먼 광원보다 성기지 않다.
        for (const VirtualShadowTableRequest& closer : requests) {
            if (closer.distance < far.distance && closer.firstMip > far.firstMip) {
                CHECK(false);
            }
        }
    }

    CHECK(bytes <= VirtualShadowTableBudgetBytes);
    CHECK(bytes > VirtualShadowTableBudgetBytes / 2);
}

TEST(VirtualShadowSettings_Clamp) {
    const VirtualShadowSettings defaults;
    CHECK((ClampVirtualShadowSettings(defaults) == defaults));
    CHECK(!defaults.enabled && defaults.cache && defaults.maxSmallLightUpdates == 1);
    VirtualShadowSettings low;
    low.maxPages = 1;
    low.maxPageAge = 0;
    low.firstClipmapLevel = -3;
    low.lastClipmapLevel = -5;
    low.worldOffsetLodBias = -1;
    low.directionalBias = {-9.0f, 9.0f};
    low.localBias = {platform::PlatformMath::QuietNaN<float>(), 1.0f};
    low.normalBias = -1.0f;
    // 광선 0은 한 번 읽으라는 뜻이라 남고, 표본은 하나는 있어야 한다.
    low.directionalRays = {0, 0};
    low.localRays = {3, 0};
    low.screenRayLength = -1.0f;
    // 0은 작은 광원의 변화를 화면에서 커질 때까지 그리지 않는다는 뜻이라 남는다.
    low.maxSmallLightUpdates = 0;
    low = ClampVirtualShadowSettings(low);
    CHECK(low.maxPages == VirtualShadowMinPages && low.maxPageAge == 1);
    CHECK(low.firstClipmapLevel == 0 && low.lastClipmapLevel == 0);
    CHECK(low.worldOffsetLodBias == 0);
    CHECK((low.directionalBias == VirtualShadowResolutionBias{-4.0f, 4.0f}));
    CHECK((low.localBias == VirtualShadowResolutionBias{0.0f, 1.0f}));
    CHECK(low.normalBias == 0.0f);
    CHECK((low.directionalRays == VirtualShadowRayCounts{0, 1}));
    CHECK((low.localRays == VirtualShadowRayCounts{3, 1}));
    CHECK(low.screenRayLength == 0.0f && low.maxSmallLightUpdates == 0);
    low.screenRayLength = platform::PlatformMath::QuietNaN<float>();
    CHECK(ClampVirtualShadowSettings(low).screenRayLength == 0.0f);
    VirtualShadowSettings high;
    high.maxPages = 1u << 20;
    high.maxPageAge = 1u << 30;
    high.firstClipmapLevel = 40;
    high.lastClipmapLevel = 50;
    high.worldOffsetLodBias = 1000;
    high.normalBias = 1.0e6f;
    high.directionalRays = {1000, 1000};
    high.localRays = {1u << 31, 1u << 31};
    high.screenRayLength = 2.0f;
    high.maxSmallLightUpdates = ~0u;
    high = ClampVirtualShadowSettings(high);
    CHECK(high.maxPages == VirtualShadowMaxPages);
    CHECK(high.maxPageAge == VirtualShadowMaxPageAge);
    CHECK(high.firstClipmapLevel == VirtualShadowMaxClipmapLevel);
    CHECK(high.lastClipmapLevel == VirtualShadowMaxClipmapLevel);
    CHECK(high.worldOffsetLodBias == VirtualShadowMaxWorldOffsetLodBias);
    CHECK(high.normalBias == VirtualShadowMaxNormalBias);
    const VirtualShadowRayCounts most{VirtualShadowMaxRays, VirtualShadowMaxRaySamples};
    CHECK(high.directionalRays == most && high.localRays == most);
    CHECK(high.screenRayLength == VirtualShadowMaxScreenRayLength);
    CHECK(high.maxSmallLightUpdates == VirtualShadowMaxSmallLightUpdates);
}

// 설정은 CVar에서 온다. 품질 묶음 없이도 기본값은 설정 struct와 같다.
TEST(VirtualShadowSettings_FromCVars) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK((RendererSystemSettingsFromCVars().virtualShadows == VirtualShadowSettings{}));
    }

    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.virtual_shadows.enabled", "true"},
        {"render.virtual_shadows.cache", "false"},
        {"render.virtual_shadows.occlusion", "false"},
        {"render.virtual_shadows.invalidate_on_lod_delta", "true"},
        {"render.virtual_shadows.max_pages", "1024"},
        {"render.virtual_shadows.max_page_age", "30"},
        {"render.virtual_shadows.clipmap.first_level", "7"},
        {"render.virtual_shadows.clipmap.last_level", "18"},
        {"render.virtual_shadows.clipmap.world_offset_lod_bias", "1"},
        {"render.virtual_shadows.resolution_bias.directional", "-1.5"},
        {"render.virtual_shadows.resolution_bias.directional_moving", "0.5"},
        {"render.virtual_shadows.resolution_bias.local", "1"},
        {"render.virtual_shadows.resolution_bias.local_moving", "2"},
        {"render.virtual_shadows.normal_bias", "0.25"},
        {"render.virtual_shadows.rays.directional", "0"},
        {"render.virtual_shadows.rays.local", "5"},
        {"render.virtual_shadows.samples.directional", "4"},
        {"render.virtual_shadows.samples.local", "16"},
        {"render.virtual_shadows.screen_ray_length", "0.03"},
        {"render.virtual_shadows.max_small_light_updates", "3"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    VirtualShadowSettings expected;
    expected.enabled = true;
    expected.cache = false;
    expected.occlusion = false;
    expected.invalidateOnLodDelta = true;
    expected.maxPages = 1024;
    expected.maxPageAge = 30;
    expected.firstClipmapLevel = 7;
    expected.lastClipmapLevel = 18;
    expected.worldOffsetLodBias = 1;
    expected.directionalBias = {-1.5f, 0.5f};
    expected.directionalRays = {0, 4};
    expected.localRays = {5, 16};
    expected.screenRayLength = 0.03f;
    expected.maxSmallLightUpdates = 3;
    expected.localBias = {1.0f, 2.0f};
    expected.normalBias = 0.25f;
    CHECK((RendererSystemSettingsFromCVars().virtualShadows == expected));
}

} // namespace virtual_shadow_map_tests_file
