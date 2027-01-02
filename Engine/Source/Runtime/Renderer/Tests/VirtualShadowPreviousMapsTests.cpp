#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowSettings.h>
#include <Shared/VirtualShadowLayout.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TestSupport/Test.h>

// 이번 표를 만들기 전에 도는 pass가 지난 표에서 무엇을 읽는지의 시험이다(Docs/Design/VirtualShadows
// 8.4절).
using namespace rocks;

namespace virtual_shadow_previous_maps_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

constexpr uint64 SunKey = 100;
constexpr uint64 LeftView = 1;
constexpr uint64 RightView = 2;

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    return light;
}

RenderLightDesc Lamp() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.attenuationRadius = 800.0;
    return light;
}

// 한 프레임에 더할 화면이다.
struct Screen {
    uint64 key;
    Vec3d camera;
};

// 해 하나를 화면마다 더한다. 광원의 번호는 화면의 차례다. 앞에 전구를 lamps개 둔다(번호가 그만큼
// 밀린다).
bool Frame(VirtualShadowMapList& maps, Span<const Screen> screens,
           const VirtualShadowSettings& settings = {}, const RenderLightDesc& sun = Sun(),
           uint32 lamps = 0) noexcept {
    maps.Begin(settings);
    for (uint32 lamp = 0; lamp < lamps; ++lamp) {
        if (!maps.AddLocalLight(lamp + 1, Lamp(), 0.0, 100.0)) {
            return false;
        }
    }

    for (usize number = 0; number < screens.Size(); ++number) {
        if (!maps.AddClipmap(SunKey, static_cast<uint32>(number), screens[number].key, sun,
                             screens[number].camera)) {
            return false;
        }
    }

    if (!screens.IsEmpty()) {
        maps.SetLastCamera(screens[screens.Size() - 1].camera);
    }

    return maps.Finish().IsOk();
}

TEST(VirtualShadowPreviousMaps_FollowTheViewAndTheLight) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Screen both[] = {{LeftView, Vec3d(10.0, 20.0, 30.0)},
                           {RightView, Vec3d(500.0, 0.0, 0.0)}};
    const Screen left[] = {both[0]};
    const Screen right[] = {both[1]};
    // 첫 프레임에는 없다.
    REQUIRE(Frame(maps, both));
    CHECK(maps.Previous(0).IsNone() && maps.Previous(1).IsNone());
    const uint32 firstLeft = maps.FirstReadMap(0);
    const uint32 firstRight = maps.FirstReadMap(1);
    CHECK(firstLeft != firstRight);

    // 앞에 전구가 끼어 이번 번호는 밀려도 지난 표의 번호를 준다. 카메라는 마지막 화면의 것이다.
    REQUIRE(Frame(maps, both, {}, Sun(), 2));
    CHECK(maps.Previous(0).IsNone() && maps.Previous(1).IsNone());
    const VirtualShadowPreviousMaps previousLeft = maps.Previous(2);
    const VirtualShadowPreviousMaps previousRight = maps.Previous(3);
    CHECK(previousLeft.firstReadMap == firstLeft && previousRight.firstReadMap == firstRight);
    CHECK(previousLeft.camera == both[1].camera && previousRight.camera == both[1].camera);
    CHECK(previousLeft.survivesFirstRun && previousRight.survivesFirstRun);
    const uint32 shiftedRight = maps.FirstReadMap(3);
    CHECK(shiftedRight != firstRight);

    // 화면을 뺀 프레임이다. 남은 화면은 자기 것을 찾는다.
    REQUIRE(Frame(maps, right));
    CHECK(maps.Previous(0).firstReadMap == shiftedRight);
    // 화면을 더한 프레임이다. 새 화면에는 없다.
    const uint32 aloneRight = maps.FirstReadMap(0);
    REQUIRE(Frame(maps, both));
    CHECK(maps.Previous(0).IsNone());
    CHECK(maps.Previous(1).firstReadMap == aloneRight);
    // 해를 읽는 화면이 없던 프레임 뒤에는 아무것도 없다.
    REQUIRE(Frame(maps, {}));
    REQUIRE(Frame(maps, left));
    CHECK(maps.Previous(0).IsNone());
    // 기억을 버리거나 끝맺지 못한 프레임 뒤에도 없다.
    maps.Reset();
    REQUIRE(Frame(maps, left));
    CHECK(maps.Previous(0).IsNone());
    maps.Begin(PlainVirtualShadowSettings());
    REQUIRE(Frame(maps, left));
    CHECK(maps.Previous(0).IsNone());
    REQUIRE(Frame(maps, left));
    CHECK(!maps.Previous(0).IsNone());
}

// 지난 거친 페이지의 가운데 점이 이번 맵에서도 같은 깊이의 같은 자리이고 맵 안인가다. camera는 지난
// 카메라다. 구현이 쓰는 옮기기 표를 보지 않고 투영으로 구한다.
bool CoarsePagesRemain(Span<const VirtualShadowMap> before, const Vec3d& camera,
                       Span<const VirtualShadowMap> now) noexcept {
    constexpr double PageNdc = 2.0 / VirtualShadowMapPages;
    for (const VirtualShadowMap& old : before) {
        if ((old.level < 15 || old.level > 18) && old.stepsLeft != 0) {
            continue;
        }

        const VirtualShadowMap* same = nullptr;
        for (const VirtualShadowMap& map : now) {
            same = map.level == old.level ? &map : same;
        }

        if (same == nullptr) {
            return false;
        }

        // 카메라의 양쪽에서 가장 가까운 페이지의 가운데다.
        const VirtualShadowProjection& from = old.projection;
        const Vec4d center = VirtualShadowClipOf(from, camera);
        const auto pageOf = [](double ndc, int32 step) noexcept {
            return (math::Floor(ndc / PageNdc - 0.5) + 0.5 + step) * PageNdc;
        };
        for (int32 page = 0; page < 4; ++page) {
            const double x = pageOf(center.x, page % 2);
            const double y = pageOf(center.y, page / 2);
            const Vec3d point =
                from.origin + from.axisX * (x / from.scale) + from.axisY * (y / from.scale);
            const Vec4d clip = VirtualShadowClipOf(same->projection, point);
            const double depth = VirtualShadowClipOf(from, point).z;
            if (math::Abs(clip.x) >= 1.0 || math::Abs(clip.y) >= 1.0 ||
                math::Abs(clip.z - depth) > 1.0e-9) {
                return false;
            }
        }
    }

    return true;
}

TEST(VirtualShadowPreviousMaps_SurviveWhileCoarsePagesStay) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    RandomStream random(41);
    Array<VirtualShadowMap> before(allocator);
    uint32 kept = 0;
    uint32 lost = 0;
    Screen screen[] = {{LeftView, Vec3d(1.0e6, -3.0e6, 2.0e4)}};
    REQUIRE(Frame(maps, screen));
    for (uint32 trial = 0; trial < 4000; ++trial) {
        before.Clear();
        REQUIRE(before.TryAppend(maps.Maps()));
        // 단계 15의 맵은 폭이 약 2.6 km다. 그 언저리를 오간다.
        const Vec3d last = screen[0].camera;
        const double reach = math::Max(0.0f, random.NextFloatInRange(-0.3f, 2.0f)) * 131072.0;
        screen[0].camera +=
            Vec3d(random.NextFloatInRange(-1.0f, 1.0f), random.NextFloatInRange(-1.0f, 1.0f),
                  random.NextFloatInRange(-1.0f, 1.0f)) *
            reach;
        REQUIRE(Frame(maps, screen));
        const VirtualShadowPreviousMaps previous = maps.Previous(0);
        CHECK(!previous.IsNone());
        const bool expected = CoarsePagesRemain(before.View(), last, maps.Maps());
        CHECK(previous.survivesFirstRun == expected);
        kept += expected ? 1u : 0u;
        lost += expected ? 0u : 1u;
    }

    CHECK(kept > 500 && lost > 500);
}

TEST(VirtualShadowPreviousMaps_ChangedMapsDoNotSurvive) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Screen screen[] = {{LeftView, Vec3d(10.0, 20.0, 30.0)}};
    // 해가 돌면 지난 표의 번호는 있어도(첫 화면이 읽는다) 첫 실행 뒤에는 남지 않는다.
    REQUIRE(Frame(maps, screen));
    RenderLightDesc turned = Sun();
    turned.direction = Vec3d(0.0, 0.8, -0.6);
    REQUIRE(Frame(maps, screen, {}, turned));
    CHECK(!maps.Previous(0).IsNone() && !maps.Previous(0).survivesFirstRun);
    REQUIRE(Frame(maps, screen, {}, turned));
    CHECK(maps.Previous(0).survivesFirstRun);

    // 비추는 물체의 묶음이 바뀌어도 그렇다.
    turned.lightingChannels ^= 2u;
    REQUIRE(Frame(maps, screen, {}, turned));
    CHECK(!maps.Previous(0).IsNone() && !maps.Previous(0).survivesFirstRun);

    // 거친 단계를 없애면 남지 않고, 또렷한 단계만 없애면 남는다.
    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    REQUIRE(Frame(maps, screen, settings));
    REQUIRE(Frame(maps, screen, settings));
    settings.firstClipmapLevel += 2;
    REQUIRE(Frame(maps, screen, settings));
    CHECK(maps.Previous(0).survivesFirstRun);
    settings.lastClipmapLevel -= 1;
    REQUIRE(Frame(maps, screen, settings));
    CHECK(!maps.Previous(0).IsNone() && !maps.Previous(0).survivesFirstRun);

    // 19–21에는 거친 페이지가 없고, 모든 단계가 15보다 또렷하면 마지막 단계만 갖는다.
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    REQUIRE(Frame(maps, screen, settings));
    settings.firstClipmapLevel = 10;
    REQUIRE(Frame(maps, screen, settings));
    CHECK(maps.Previous(0).survivesFirstRun);
}

} // namespace virtual_shadow_previous_maps_tests_file
