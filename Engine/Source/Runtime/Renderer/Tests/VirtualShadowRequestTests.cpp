#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 가상 그림자의 페이지 요청 가운데 CPU가 정하는 것의 시험이다(Docs/Design/VirtualShadows 3.4절):
// 거친 페이지의 목록, 받는 곳 mask의 반지름, 광원 자료의 맵 번호. 화면의 화소로 요청하는 셰이더는
// Sandbox의 자기 시험이 본다.
using namespace rocks;

namespace virtual_shadow_request_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

constexpr uint64 SunKey = 100;

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    return light;
}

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

RenderLightDesc RandomLocalLight(RandomStream& random) noexcept {
    constexpr RenderLightKind Kinds[] = {RenderLightKind::Point, RenderLightKind::Spot,
                                         RenderLightKind::Rect};
    RenderLightDesc light;
    light.kind = Kinds[random.NextUInt32Below(3)];
    light.position =
        RandomDirection(random) * static_cast<double>(random.NextFloatInRange(0.0f, 3000.0f));
    light.attenuationRadius = random.NextFloatInRange(100.0f, 1500.0f);
    light.direction = RandomDirection(random);
    Vec3d side = Cross(light.direction, RandomDirection(random));
    while (side.Length() < 0.05) {
        side = Cross(light.direction, RandomDirection(random));
    }

    light.tangent = side * (1.0 / side.Length());
    if (light.kind == RenderLightKind::Spot) {
        light.cosOuterCone = random.NextFloatInRange(0.3f, 0.95f);
    }

    return light;
}

RenderView RandomView(RandomStream& random) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.cameraRotation = Rotator<double>(random.NextFloatInRange(-80.0f, 80.0f),
                                          random.NextFloatInRange(-180.0f, 180.0f), 0.0);
    desc.renderSize = IntVec2(320, 180);
    desc.bufferSize = desc.renderSize;
    if (random.NextUInt32Below(3) == 0) {
        desc.projection = ViewProjection::Orthographic;
        desc.orthoWidth = random.NextFloatInRange(300.0f, 4000.0f);
    } else {
        desc.horizontalFov = random.NextFloatInRange(0.5f, 2.0f);
        desc.nearPlane = 10.0;
    }

    return MakeRenderView(desc).Value();
}

// 화면에 그려지는 점인지다. 절두체에는 가까운 평면이 없으므로 clip 좌표로 본다.
bool ViewHolds(const RenderView& view, const Vec3d& world) noexcept {
    const Vec3d local = world - view.cameraLocation;
    const Vec4d clip =
        view.translatedWorldToClipNoJitter.TransformVector4(Vec4d(local.x, local.y, local.z, 1.0));
    return clip.w > 0.0 && math::Abs(clip.x) <= clip.w && math::Abs(clip.y) <= clip.w &&
           clip.z >= 0.0 && clip.z <= clip.w;
}

} // namespace

// 방향광은 단계 15–18과 마지막 단계에서 카메라에 가장 가까운 2 × 2 페이지다.
TEST(VirtualShadowCoarsePages_CoversTheSunLevels) {
    SystemAllocator allocator;
    RandomStream random(1);
    constexpr int32 Levels[] = {15, 16, 17, 18, 22};
    const VirtualShadowSettings settings = PlainVirtualShadowSettings();
    REQUIRE(settings.lastClipmapLevel == 22);
    RenderView view = RandomView(random);
    VirtualShadowMapList maps(allocator);
    Array<VirtualShadowPageMark> marks(allocator);
    uint32 offCenter = 0;
    for (uint32 round = 0; round < 50; ++round) {
        view.cameraLocation = Vec3d(random.NextFloatInRange(-3.0e6f, 3.0e6f),
                                    random.NextFloatInRange(-3.0e6f, 3.0e6f),
                                    random.NextFloatInRange(-1.0e5f, 1.0e5f));
        maps.Begin(settings);
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), view.cameraLocation));
        REQUIRE(maps.AddClipmap(SunKey, 1, 2, Sun(), view.cameraLocation));
        REQUIRE(maps.Finish());
        // 앞에 있던 항목은 그대로 둔다.
        marks.Clear();
        REQUIRE(AppendVirtualShadowCoarseMarks(maps, 1, view, marks));
        REQUIRE(AppendVirtualShadowCoarseMarks(maps, 0, view, marks));
        REQUIRE(marks.Size() == 10);
        for (usize index = 0; index < marks.Size(); ++index) {
            const VirtualShadowPageMark& mark = marks[index];
            const VirtualShadowMap& map = maps.Maps()[mark.map];
            CHECK(map.view == (index < 5 ? 1u : 0u) && map.level == Levels[index % 5]);
            CHECK(mark.mip == 0 && !mark.detail);
            CHECK(mark.lastX == mark.firstX + 1 && mark.lastY == mark.firstY + 1);
            // 카메라에서 네 페이지의 바깥까지는 어느 쪽으로든 반 페이지가 넘는다.
            const Vec2d camera =
                VirtualShadowTexelOf(VirtualShadowClipOf(map.projection, view.cameraLocation)) *
                (1.0 / VirtualShadowPageTexels);
            CHECK(camera.x - mark.firstX >= 0.5 - 1.0e-6 && camera.x - mark.firstX <= 1.5 + 1.0e-6);
            CHECK(camera.y - mark.firstY >= 0.5 - 1.0e-6 && camera.y - mark.firstY <= 1.5 + 1.0e-6);
            offCenter += mark.firstX < 62 || mark.firstX > 64 ? 1u : 0u;
        }
    }

    CHECK(offCenter > 100);
}

// clipmap이 거친 단계까지 가지 않으면 마지막 단계에만 둔다.
TEST(VirtualShadowCoarsePages_ShortClipmapKeepsItsLastLevel) {
    SystemAllocator allocator;
    RandomStream random(2);
    const RenderView view = RandomView(random);
    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    VirtualShadowMapList maps(allocator);
    maps.Begin(settings);
    REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()));
    REQUIRE(maps.Finish());
    Array<VirtualShadowPageMark> marks(allocator);
    REQUIRE(AppendVirtualShadowCoarseMarks(maps, 0, view, marks));
    REQUIRE(marks.Size() == 1);
    CHECK(maps.Maps()[marks[0].map].level == 10);
}

// 화면에 보이는 점을 비추는 맵은 빠지지 않는다. 보이지 않는 맵은 대부분 뺀다.
TEST(VirtualShadowCoarsePages_KeepsVisibleLocalMaps) {
    RandomStream random(3);
    uint32 seen = 0;
    uint32 skipped = 0;
    for (uint32 round = 0; round < 400; ++round) {
        const RenderView view = RandomView(random);
        const RenderLightDesc light = RandomLocalLight(random);
        SystemAllocator allocator;
        VirtualShadowMapList maps(allocator);
        maps.Begin(PlainVirtualShadowSettings());
        REQUIRE(maps.AddLocalLight(1, light, 3.0, 10.0));
        REQUIRE(maps.Finish());
        Array<VirtualShadowPageMark> marks(allocator);
        REQUIRE(AppendVirtualShadowCoarseMarks(maps, 0, view, marks));
        const Span<const VirtualShadowMap> list = maps.Maps();
        bool marked[6] = {};
        for (const VirtualShadowPageMark& mark : marks) {
            REQUIRE(mark.map < list.Size() && list.Size() <= 6);
            CHECK(mark.mip == VirtualShadowMipCount - 1 && !mark.detail);
            CHECK(mark.firstX == 0 && mark.lastX == 0 && mark.firstY == 0 && mark.lastY == 0);
            marked[mark.map] = true;
        }

        skipped += static_cast<uint32>(list.Size() - marks.Size());
        for (uint32 sample = 0; sample < 200; ++sample) {
            const Vec3d point =
                light.position +
                RandomDirection(random) * static_cast<double>(random.NextFloatInRange(
                                              1.0f, static_cast<float>(light.attenuationRadius)));
            if (!ViewHolds(view, point)) {
                continue;
            }

            for (uint32 index = 0; index < list.Size(); ++index) {
                const Vec4d clip = VirtualShadowClipOf(list[index].projection, point);
                if (clip.w > 0.0 && math::Abs(clip.x) < clip.w && math::Abs(clip.y) < clip.w) {
                    ++seen;
                    CHECK(marked[index]);
                }
            }
        }
    }

    CHECK(seen > 1000);
    CHECK(skipped > 400);
}

// 카메라 뒤의 광원은 요청하지 않는다.
TEST(VirtualShadowCoarsePages_SkipsLightsBehindTheCamera) {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = 1.5;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(320, 180);
    desc.bufferSize = desc.renderSize;
    const RenderView view = MakeRenderView(desc).Value();
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.attenuationRadius = 500.0;
    light.position = ViewForwardOf(view) * -2000.0;
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    maps.Begin(PlainVirtualShadowSettings());
    REQUIRE(maps.AddLocalLight(1, light, 3.0, 10.0));
    REQUIRE(maps.Finish());
    Array<VirtualShadowPageMark> marks(allocator);
    REQUIRE(AppendVirtualShadowCoarseMarks(maps, 0, view, marks));
    CHECK(marks.IsEmpty());
}

TEST(VirtualShadowCoarsePages_ReportsFailedAllocation) {
    SystemAllocator allocator;
    RandomStream random(4);
    const RenderView view = RandomView(random);
    VirtualShadowMapList maps(allocator);
    maps.Begin(PlainVirtualShadowSettings());
    REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()));
    REQUIRE(maps.Finish());
    test::NFailAllocator failing(allocator);
    Array<VirtualShadowPageMark> marks(failing);
    failing.FailOnAttempt(1);
    const auto added = AppendVirtualShadowCoarseMarks(maps, 0, view, marks);
    REQUIRE(!added);
    CHECK(added.Error() == ErrorCode::OutOfMemory);
}

// 광선은 화면의 깊이를 따라 건너뛰고 점을 법선 쪽으로 민 자리에서, 카메라까지의 거리의 1.5배만큼
// 가면서 각반지름만큼 벌어진다. 어느 단계를 읽는 점이든 그 옆 이동이 반지름 안이어야 한다.
TEST(VirtualShadowRequest_MaskReachHoldsTheRays) {
    RandomStream random(5);
    uint32 orthographicViews = 0;
    for (uint32 round = 0; round < 2000; ++round) {
        const RenderView view = RandomView(random);
        const bool orthographic = view.projection == ViewProjection::Orthographic;
        orthographicViews += orthographic ? 1 : 0;
        VirtualShadowSettings settings = PlainVirtualShadowSettings();
        settings.normalBias = random.NextFloatInRange(0.0f, 4.0f);
        settings.screenRayLength = random.NextFloatInRange(0.0f, 0.1f);
        const VirtualShadowScreen screen = VirtualShadowScreenOf(view, settings);
        const double angle = random.NextFloatInRange(0.0f, 0.1f);
        const double sine = platform::PlatformMath::Sin(angle);
        const double distance = platform::PlatformMath::Pow(
            2.0, static_cast<double>(random.NextFloatInRange(7.0f, 22.0f)));
        const double bias = random.NextFloatInRange(0.0f, 3.0f);
        const int32 level = VirtualShadowClipmapLevelAt(distance, bias);
        const double texel = platform::PlatformMath::Pow(2.0, static_cast<double>(level - 11));
        const VirtualShadowMaskReach reach = VirtualShadowMaskReachOf(sine, texel, screen);
        // 화면의 깊이는 카메라까지의 거리를 넘지 않는다.
        const double scale = orthographic ? 1.0 : distance;
        const double pushed = math::Max(screen.normalBias * scale, 0.02);
        const auto sideways = [&](double source) noexcept {
            const double along =
                distance * VirtualShadowDirectionalRayLength + screen.screenReach * scale;
            return (along * source + pushed) / texel + 1.0;
        };
        CHECK(sideways(sine) <= reach.radius);
        // 빛이 지나는 표면은 광선을 적어도 이만큼 벌린다.
        CHECK(sideways(math::Max(sine, VirtualShadowMaxMaskSine)) <= reach.thick);
        CHECK(reach.thick >= reach.radius);
    }

    CHECK(orthographicViews > 100 && orthographicViews < 1900);
}

// 해(각지름 0.53°)의 반지름은 두 칸쯤이고, 배율이 0이면 광선이 벌어지지 않는다.
TEST(VirtualShadowRequest_MaskReachOfTheSun) {
    const VirtualShadowScreen screen{Vec3d()};
    RenderLightDesc sun = Sun();
    sun.sourceRadius = 0.00467f;
    const VirtualShadowMaskReach reach =
        VirtualShadowMaskReachOf(VirtualShadowSourceSine(sun), 1.0, screen);
    CHECK(reach.radius > 16.0 && reach.radius < 48.0);
    CHECK(reach.thick > 100.0 && reach.thick < 160.0);
    sun.shadowSourceAngleFactor = 0.0f;
    CHECK(VirtualShadowSourceSine(sun) == 0.0);
    CHECK(VirtualShadowMaskReachOf(0.0, 1.0, screen).radius < 8.0);
    // 화면 광선은 거리마다 screenReach만큼 받는 점을 옮긴다. 가장 먼 점은 카메라에서 4096
    // texel이고, 광선이 기운 만큼만 옆으로 간다.
    VirtualShadowScreen far{Vec3d()};
    far.screenReach = 0.25;
    const VirtualShadowMaskReach wide = VirtualShadowMaskReachOf(0.01, 1.0, far);
    const VirtualShadowMaskReach narrow = VirtualShadowMaskReachOf(0.01, 1.0, screen);
    CHECK(math::Abs(wide.radius - narrow.radius - 4096.0 * 0.25 * 0.01) < 1.0e-9);
    CHECK(math::Abs(wide.thick - narrow.thick - 4096.0 * 0.25 * VirtualShadowMaxMaskSine) < 1.0e-9);
    // 직교 화면의 값은 거리와 상관없는 cm다.
    far.orthographic = true;
    CHECK(math::Abs(VirtualShadowMaskReachOf(0.01, 0.5, far).radius -
                    VirtualShadowMaskReachOf(0.01, 0.5, screen).radius - 0.25 / 0.5 * 0.01) <
          1.0e-9);
    // 사인은 1을 넘지 않는다.
    sun.sourceRadius = 0.5f;
    sun.shadowSourceAngleFactor = 4.0f;
    CHECK(VirtualShadowSourceSine(sun) == 1.0);
}

// 넓은 방향광은 mask를 두지 않는다. 맵 자료에도 없다고 적힌다.
TEST(VirtualShadowRequest_WideSunHasNoMask) {
    SystemAllocator allocator;
    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 9;
    uint32 words[2] = {};
    for (uint32 wide = 0; wide < 2; ++wide) {
        RenderLightDesc sun = Sun();
        sun.sourceRadius = wide != 0 ? 0.1f : 0.005f;
        VirtualShadowMapList maps(allocator);
        maps.Begin(settings);
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, sun, Vec3d()));
        REQUIRE(maps.Finish());
        words[wide] = maps.FlagWords();
        for (const VirtualShadowMap& map : maps.Maps()) {
            CHECK((map.mask == VirtualShadowNone) == (wide != 0));
            uint32 data[VirtualShadowMapWords];
            VirtualShadowScreen screen;
            screen.normalBias = 0.001;
            EncodeVirtualShadowMap(map, screen, data);
            CHECK(data[VirtualShadowMapMask] == map.mask);
            const VirtualShadowMaskReach reach = VirtualShadowMaskReachOf(
                VirtualShadowSourceSine(sun), VirtualShadowTexelSize(map.projection, 1.0), screen);
            CHECK(platform::BitCast<float>(data[VirtualShadowMapMaskRadius]) ==
                  (wide != 0 ? 0.0f : static_cast<float>(reach.radius)));
            CHECK(platform::BitCast<float>(data[VirtualShadowMapThickMaskRadius]) ==
                  (wide != 0 ? 0.0f : static_cast<float>(reach.thick)));
            CHECK((data[VirtualShadowMapFlags] & VirtualShadowMapCoarseOnly) == 0);
        }
    }

    CHECK(words[1] < words[0]);
}

// 광선 추적 광원의 맵에만 표시가 붙는다. 프레임이 바뀌면 다시 정한다.
TEST(VirtualShadowRequest_CoarseOnlyLights) {
    SystemAllocator allocator;
    RenderLightDesc lamp;
    lamp.kind = RenderLightKind::Point;
    lamp.attenuationRadius = 500.0;
    VirtualShadowMapList maps(allocator);
    for (uint32 frame = 0; frame < 2; ++frame) {
        maps.Begin(PlainVirtualShadowSettings());
        const auto lampIndex = maps.AddLocalLight(1, lamp, 3.0, 10.0);
        const auto sunIndex = maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d());
        REQUIRE(lampIndex && sunIndex);
        if (frame == 0) {
            maps.SetCoarseOnly(sunIndex.Value());
        }

        REQUIRE(maps.Finish());
        for (const VirtualShadowMap& map : maps.Maps()) {
            uint32 data[VirtualShadowMapWords];
            EncodeVirtualShadowMap(map, VirtualShadowScreen{Vec3d()}, data);
            CHECK(((data[VirtualShadowMapFlags] & VirtualShadowMapCoarseOnly) != 0) ==
                  (map.clipmap && frame == 0));
        }
    }
}

// texel의 크기는 투영의 것과 같다.
TEST(VirtualShadowRequest_TexelSizeInTheMapData) {
    SystemAllocator allocator;
    RandomStream random(6);
    VirtualShadowMapList maps(allocator);
    maps.Begin(PlainVirtualShadowSettings());
    REQUIRE(maps.AddLocalLight(1, RandomLocalLight(random), 3.0, 10.0));
    REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()));
    REQUIRE(maps.Finish());
    for (const VirtualShadowMap& map : maps.Maps()) {
        uint32 data[VirtualShadowMapWords];
        EncodeVirtualShadowMap(map, VirtualShadowScreen{Vec3d()}, data);
        const double texel = platform::BitCast<float>(data[VirtualShadowMapTexelSize]);
        const double depth = 250.0;
        const double expected = VirtualShadowTexelSize(map.projection, depth);
        CHECK(math::Abs((map.clipmap ? texel : texel * depth) - expected) <= expected * 1.0e-6);
    }
}

// 맵 자료에 화면의 값이 들어 있다. 화소의 폭은 화면의 식과 같고, 법선 치우침은 화면 반폭에
// 비례한다.
TEST(VirtualShadowRequest_ScreenInTheMapData) {
    SystemAllocator allocator;
    RandomStream random(7);
    uint32 orthographicViews = 0;
    for (uint32 trial = 0; trial < 24; ++trial) {
        const RenderView view = RandomView(random);
        const bool orthographic = view.projection == ViewProjection::Orthographic;
        orthographicViews += orthographic ? 1 : 0;
        VirtualShadowMapList maps(allocator);
        maps.Begin(PlainVirtualShadowSettings());
        REQUIRE(maps.AddLocalLight(1, RandomLocalLight(random), 3.0, 10.0));
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), view.cameraLocation));
        REQUIRE(maps.Finish());
        VirtualShadowSettings settings = PlainVirtualShadowSettings();
        settings.normalBias = 0.5f;
        settings.screenRayLength = 0.02f;
        const VirtualShadowScreen screen = VirtualShadowScreenOf(view, settings);
        CHECK(screen.camera == view.cameraLocation);
        const double depth = 700.0;
        const double pixel = VirtualShadowPixelSize(view, depth);
        // 화면의 폭을 화소 크기로 다시 구한다.
        const double halfWidth = pixel * view.renderSize.x * 0.5;
        // 화면을 따라 가는 거리는 화면 반높이의 몫이다.
        const double halfHeight = pixel * view.renderSize.y * 0.5;
        CHECK(math::Abs(screen.screenReach * (orthographic ? 1.0 : depth) - halfHeight * 0.02) <=
              halfHeight * 1.0e-6);
        for (const VirtualShadowMap& map : maps.Maps()) {
            uint32 data[VirtualShadowMapWords];
            EncodeVirtualShadowMap(map, screen, data);
            CHECK(((data[VirtualShadowMapFlags] & VirtualShadowMapOrthographicView) != 0) ==
                  orthographic);
            const double scale = orthographic ? 1.0 : depth;
            const double storedPixel =
                platform::BitCast<float>(data[VirtualShadowMapPixelSize]) * scale;
            const double storedBias =
                platform::BitCast<float>(data[VirtualShadowMapNormalBias]) * scale;
            CHECK(math::Abs(storedPixel - pixel) <= pixel * 1.0e-6);
            CHECK(math::Abs(storedBias - halfWidth * 0.0005) <= halfWidth * 1.0e-9);
        }
    }

    CHECK(orthographicViews > 0 && orthographicViews < 24);
}

// 광원 자료의 한 칸이 그림자 view의 수와 맵 번호를 함께 담는다. 음수면 맵 번호 + 1이다.
TEST(VirtualShadowRequest_LightDataHoldsTheMap) {
    CHECK(ForwardLightVirtualShadowValue(0) == -1.0f);
    CHECK(ForwardLightVirtualShadowValue(41) == -42.0f);
    // float가 정확히 담는 가장 큰 번호다.
    CHECK(static_cast<uint32>(-ForwardLightVirtualShadowValue((1u << 24) - 1)) == 1u << 24);
}

} // namespace virtual_shadow_request_tests_file
