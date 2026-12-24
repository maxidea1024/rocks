#include <Core/Math/MathUtility.h>
#include <Renderer/RadiaLightingUpdate.h>
#include <Renderer/RenderView.h>
#include <Shared/RadiaLightingLayout.h>
#include <TestSupport/Test.h>

// surface cache의 어느 페이지를 다시 비출지 정하는 식(Docs/Design/Renderer 37.5h절 4.2)의 시험이다.
using namespace rocks;

namespace radia_lighting_update_tests_file {

using render::RadiaLightingBucketCount;
using render::RadiaLightingUpdateSide;
using render::RadiaSettings;
using render::RadiaUpdateBucket;
using render::RadiaUpdateLimit;
using render::RadiaUpdateSpeed;
using render::RenderView;
using render::SelectRadiaUpdateLimit;

RenderView MakeView(const Vec3d& location) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.renderSize = IntVec2(512, 512);
    desc.bufferSize = desc.renderSize;
    desc.cameraLocation = location;
    return render::MakeRenderView(desc).Value();
}

// 셰이더의 판정(RadiaBoxNearFrustum)을 점 하나로 한 것이다. offset은 카메라에서 본 자리다.
bool NearFrustum(Span<const shader::ShaderFloat4> view, const Vec3d& offset) noexcept {
    for (uint32 index = 0; index < render::RadiaLightingViewPlaneCount; ++index) {
        const shader::ShaderFloat4& plane = view[render::RadiaLightingViewPlanes + index];
        if (plane.x * offset.x + plane.y * offset.y + plane.z * offset.z + plane.w < 0.0) {
            return false;
        }
    }

    return true;
}

TEST(RadiaLightingUpdate_TileBudget) {
    // ceil(4096 ÷ √32 + 0.5) = 725 texel → 타일 91개가 한 변이다.
    RadiaSettings settings;
    CHECK(RadiaLightingUpdateSide(settings, 32.0f, 4096) == 91);
    // 간접광의 기본값이다: ceil(4096 ÷ 8 + 0.5) = 513 texel → 65.
    CHECK(RadiaLightingUpdateSide(settings, settings.radiosity.updateFactor, 4096) == 65);
    // 두 배 빠르면 넓이도 두 배다: ceil(1024.5) = 1025 texel → 129.
    settings.lighting.updateSpeed = 2.0f;
    CHECK(RadiaLightingUpdateSide(settings, 32.0f, 4096) == 129);
    settings.lighting.updateAll = true;
    CHECK(RadiaLightingUpdateSide(settings, 32.0f, 4096) == 512);
    settings.freeze = true;
    CHECK(RadiaLightingUpdateSide(settings, 32.0f, 4096) == 0);

    // 작은 atlas에서도 페이지 하나(16 × 16 타일)는 들어간다.
    settings = RadiaSettings{};
    CHECK(RadiaLightingUpdateSide(settings, 1024.0f, 256) == 16);
}

TEST(RadiaLightingUpdate_SpeedFallsWithTheDistance) {
    CHECK(RadiaUpdateSpeed(0.0, 2000.0, false) == 1.0f);
    CHECK(RadiaUpdateSpeed(0.0, 2000.0, true) == 2.0f);
    CHECK(RadiaUpdateSpeed(2000.0, 2000.0, false) == 0.5f);
    CHECK(RadiaUpdateSpeed(6000.0, 2000.0, true) == 0.5f);
}

TEST(RadiaLightingUpdate_BucketsFollowTheAge) {
    // 4 × 프레임 수 × 속도가 두 배가 될 때마다 한 칸 급해진다.
    CHECK(RadiaUpdateBucket(1, 1.0f) == 13);
    CHECK(RadiaUpdateBucket(2, 1.0f) == 12);
    CHECK(RadiaUpdateBucket(1, 2.0f) == 12);
    CHECK(RadiaUpdateBucket(1, 0.01f) == 15);
    CHECK(RadiaUpdateBucket(8192, 1.0f) == 0);
    CHECK(RadiaUpdateBucket(1000000, 2.0f) == 0);
    // 한 번도 비추지 않은 페이지는 방금 비춘 페이지보다 늘 급하다.
    CHECK(RadiaUpdateBucket(render::RadiaLightingNeverLitFrames, 0.1f) <
          RadiaUpdateBucket(1, 2.0f));
}

TEST(RadiaLightingUpdate_LimitCutsTheLastBucket) {
    uint32 tiles[RadiaLightingBucketCount] = {};
    tiles[2] = 100;
    tiles[5] = 300;
    tiles[9] = 50;
    CHECK((SelectRadiaUpdateLimit(tiles, 250) == RadiaUpdateLimit{5, 150}));
    CHECK((SelectRadiaUpdateLimit(tiles, 100) == RadiaUpdateLimit{2, 100}));
    CHECK((SelectRadiaUpdateLimit(tiles, 60) == RadiaUpdateLimit{2, 60}));
    CHECK(SelectRadiaUpdateLimit(tiles, 1000).lastBucket == RadiaLightingBucketCount);
    CHECK((SelectRadiaUpdateLimit(tiles, 0) == RadiaUpdateLimit{0, 0}));
}

// 한 프레임에 여덟 페이지만 비춰도 모든 페이지의 차례가 오고, 빠른 페이지를 더 자주 비춘다.
TEST(RadiaLightingUpdate_EveryPageGetsItsTurn) {
    constexpr uint32 PageCount = 64;
    constexpr uint32 Frames = 2000;
    constexpr uint32 PagesPerFrame = 8;
    float speeds[PageCount];
    uint32 last[PageCount] = {};
    uint32 lit[PageCount] = {};
    uint32 longest = 0;
    for (uint32 page = 0; page < PageCount; ++page) {
        speeds[page] = RadiaUpdateSpeed(250.0 * page, 2000.0, page < PageCount / 4);
    }

    for (uint32 frame = 1; frame <= Frames; ++frame) {
        uint32 buckets[RadiaLightingBucketCount] = {};
        for (uint32 page = 0; page < PageCount; ++page) {
            ++buckets[RadiaUpdateBucket(frame - last[page], speeds[page])];
        }

        const RadiaUpdateLimit limit = SelectRadiaUpdateLimit(buckets, PagesPerFrame);
        uint32 inLastBucket = 0;
        uint32 chosen = 0;
        for (uint32 page = 0; page < PageCount; ++page) {
            const uint32 wait = frame - last[page];
            const uint32 bucket = RadiaUpdateBucket(wait, speeds[page]);
            longest = math::Max(longest, wait);
            if (bucket > limit.lastBucket ||
                (bucket == limit.lastBucket && inLastBucket++ >= limit.limit)) {
                continue;
            }

            last[page] = frame;
            ++lit[page];
            ++chosen;
        }

        CHECK(chosen == PagesPerFrame);
    }

    CHECK(longest < 200);
    CHECK(lit[0] > 2 * lit[PageCount - 1]);
}

TEST(RadiaLightingUpdate_ViewRowsHoldTheFrustum) {
    const Vec3d location(123456789.25, -98765432.5, 1000.125);
    const RenderView view = MakeView(location);
    shader::ShaderFloat4 rows[render::RadiaLightingViewFloat4Count];
    render::PackRadiaLightingView(view, 500.0f, rows);
    const shader::ShaderFloat4& high = rows[render::RadiaLightingViewCameraHigh];
    const shader::ShaderFloat4& low = rows[render::RadiaLightingViewCameraLow];
    CHECK(math::Abs(double{high.x} + double{low.x} - location.x) < 1.0e-3);
    CHECK(math::Abs(double{high.y} + double{low.y} - location.y) < 1.0e-3);
    CHECK(math::Abs(double{high.z} + double{low.z} - location.z) < 1.0e-3);

    // 시야각이 90도이므로 옆 평면은 y = x다. 여유 500 cm는 옆으로 707 cm다.
    CHECK(NearFrustum(rows, Vec3d(1000.0, 0.0, 0.0)));
    CHECK(NearFrustum(rows, Vec3d(1000.0, 1700.0, 0.0)));
    CHECK(!NearFrustum(rows, Vec3d(1000.0, 1720.0, 0.0)));
    CHECK(!NearFrustum(rows, Vec3d(-2000.0, 0.0, 0.0)));

    // 음수면 화면 가운데의 점도 가깝지 않다.
    render::PackRadiaLightingView(view, -1.0f, rows);
    CHECK(!NearFrustum(rows, Vec3d(1000.0, 0.0, 0.0)));
}

} // namespace radia_lighting_update_tests_file
