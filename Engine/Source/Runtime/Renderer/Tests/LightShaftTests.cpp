#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightShaft.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/TemporalAA.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// LS1a 시험이다(Docs/Design/Renderer 40.5g절): 셰이더 값(크기·종횡비·UV 범위·흐림 원점·광원 앞
// 판정), 다운샘플 둘·방사 흐림·가림 마무리의 UE 식.
namespace rocks::test {
namespace light_shaft_tests_file {

using render::LightShaftImage;
using render::LightShaftParameters;
using render::RenderLightDesc;
using render::RenderView;

constexpr double ShaftTolerance = 1.0e-9;
// 시험 view(가로 512·세로 256 — 다운샘플 2면 256 × 128)와 작은 정사각 view다.
constexpr int32 ShaftWideWidth = 512;
constexpr int32 ShaftWideHeight = 256;
constexpr int32 ShaftSquareSize = 64;
// 빛무리 흔들림 시험: 다운샘플 크기, 원반 반지름(texel), 한 texel 안에서 옮기는 걸음 수, 재는
// 거리의 시작과 수(texel), 미리 흐림이 없을 때 하한과 있을 때 상한(모의 계산 0.57·0.016)이다.
constexpr int32 ShaftHaloSize = 128;
constexpr double ShaftHaloDiscRadius = 1.5;
constexpr uint32 ShaftHaloSteps = 4;
constexpr double ShaftHaloFirstDistance = 15.0;
constexpr uint32 ShaftHaloDistances = 35;
constexpr double ShaftHaloRawWobble = 0.2;
constexpr double ShaftHaloSteadyWobble = 0.05;
constexpr double ShaftKernelTolerance = 1.0e-6;

RenderView MakeShaftView(int32 width, int32 height) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(width, height);
    desc.bufferSize = IntVec2(width, height);
    return render::MakeRenderView(desc).Value();
}

// 카메라는 +X를 본다. toLight는 광원 쪽 단위 벡터다.
RenderLightDesc MakeSun(const Vec3d& toLight) noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = toLight;
    return light;
}

bool ShaftNear(double value, double expected) noexcept {
    return math::Abs(value - expected) <= ShaftTolerance * math::Max(1.0, math::Abs(expected));
}

Vec3d ShaftTexel(const LightShaftImage& image, int32 x, int32 y) noexcept {
    return image
        .texels[static_cast<usize>(y) * static_cast<usize>(image.size.x) + static_cast<usize>(x)];
}

// 셰이더 edge mask를 시험 쪽에서 다시 쓴 것이다(UE 식).
double ShaftEdge(const LightShaftParameters& parameters, double u, double v) noexcept {
    const double nu = (u - parameters.uvMinMax.x) / parameters.uvMinMax.z;
    const double nv = (v - parameters.uvMinMax.y) / parameters.uvMinMax.w;
    const double edge = 1.0 - nu * (1.0 - nu) * nv * (1.0 - nv) * 8.0;
    return edge * edge * edge * edge;
}

} // namespace light_shaft_tests_file

using namespace light_shaft_tests_file;

// 셰이더 값: 크기는 view ÷ 배율 올림(배율은 [1, 8]로 자른다), 종횡비 (1, 가로/세로), UV 범위는 반
// texel 안쪽이다. 광원이 view 전방이면 흐림 원점이 화면 가운데(× 역종횡비)이고, 카메라 뒤면 그리지
// 않는다. 덮어쓰기 방향이 있으면 그것을 쓴다.
TEST(Renderer_LightShaftParameters) {
    const RenderView wide = MakeShaftView(ShaftWideWidth, ShaftWideHeight);
    RenderLightDesc sun = MakeSun(Vec3d(1.0, 0.0, 0.0));
    const LightShaftParameters front = render::ComputeLightShaftParameters(wide, sun, 2);
    CHECK(front.visible);
    CHECK(front.extent == IntVec2(256, 128));
    CHECK(front.aspectRatio == Vec4d(1.0, 2.0, 1.0, 0.5));
    CHECK(ShaftNear(front.uvMinMax.x, 0.5 / 256.0) &&
          ShaftNear(front.uvMinMax.w, 1.0 - 0.5 / 128.0));
    CHECK(math::Abs(front.blurOrigin.x - 0.5) < 1.0e-6 &&
          math::Abs(front.blurOrigin.y - 0.25) < 1.0e-6);
    CHECK(ShaftNear(front.inverseOcclusionDepthRange, 1.0 / 100000.0));
    CHECK(front.bloomScale == static_cast<double>(0.2f) && front.bloomMaxBrightness == 100.0);

    const RenderLightDesc behind = MakeSun(Vec3d(-1.0, 0.0, 0.0));
    CHECK(!render::ComputeLightShaftParameters(wide, behind, 2).visible);
    RenderLightDesc overridden = behind;
    overridden.lightShaftOverrideToLight = Vec3d(3.0, 0.0, 0.0);
    CHECK(render::LightShaftToLight(overridden) == Vec3d(1.0, 0.0, 0.0));
    CHECK(render::ComputeLightShaftParameters(wide, overridden, 2).visible);

    CHECK(render::ComputeLightShaftParameters(wide, sun, 3).extent == IntVec2(171, 86));
    CHECK(render::ComputeLightShaftParameters(wide, sun, 0).extent == IntVec2(512, 256));
    CHECK(render::ComputeLightShaftParameters(wide, sun, 20).extent == IntVec2(64, 32));
    // 광원이 화면 오른쪽 위(+Y 오른쪽, +Z 위)면 원점도 오른쪽 위다(v는 아래로 는다).
    sun.direction = Vec3d(1.0, 0.3, 0.2).TryNormalize().Value();
    const LightShaftParameters corner = render::ComputeLightShaftParameters(wide, sun, 2);
    CHECK(corner.visible && corner.blurOrigin.x > 0.5 && corner.blurOrigin.y < 0.25);
}

// TAA jitter: 광선 축 TAA를 거치면 원점은 jitter와 무관하다(TAA 결과가 jitter 없는 자리에 있다).
// 거치지 않으면 장면과 함께 jitter만큼 움직인다.
TEST(Renderer_LightShaftOriginJitter) {
    RenderView view = MakeShaftView(ShaftWideWidth, ShaftWideHeight);
    const RenderLightDesc sun = MakeSun(Vec3d(1.0, 0.1, 0.1).TryNormalize().Value());
    const LightShaftParameters still = render::ComputeLightShaftParameters(view, sun, 2, true);
    REQUIRE(render::ApplyTemporalJitter(view, Vec2d(0.5, -0.25), 1, 8));
    const LightShaftParameters temporal = render::ComputeLightShaftParameters(view, sun, 2, true);
    CHECK(temporal.blurOrigin == still.blurOrigin);
    const LightShaftParameters plain = render::ComputeLightShaftParameters(view, sun, 2, false);
    CHECK(math::Abs(plain.blurOrigin.x - still.blurOrigin.x - 0.5 / ShaftWideWidth) < 1.0e-6);
    CHECK(math::Abs(plain.blurOrigin.y - still.blurOrigin.y + 0.25 / ShaftWideHeight * 0.5) <
          1.0e-6);
}

// 다운샘플 표본: 배율 2의 texel 하나는 장면 texel 2 × 2를 같은 몫으로 읽는다. 밝은 texel이 넷 중
// 어디에 있어도 값이 같아야 한다(한쪽으로 치우치지 않는다).
TEST(Renderer_LightShaftDownsampleTaps) {
    SystemAllocator allocator;
    const RenderView view = MakeShaftView(ShaftSquareSize, ShaftSquareSize);
    const LightShaftParameters parameters =
        render::ComputeLightShaftParameters(view, MakeSun(Vec3d(1.0, 0.0, 0.0)), 2);
    const usize count = static_cast<usize>(ShaftSquareSize * ShaftSquareSize);
    Array<Vec3d> colors(allocator);
    Array<double> depths(allocator);
    REQUIRE(colors.TryResize(count) && depths.TryResize(count));
    for (double& depth : depths) {
        depth = 100000.0;
    }

    LightShaftImage low(allocator);
    double full = 0.0;
    for (int32 tap = 0; tap < 5; ++tap) {
        for (Vec3d& color : colors) {
            color = tap == 4 ? Vec3d(1.0, 1.0, 1.0) : Vec3d();
        }

        if (tap < 4) {
            colors[static_cast<usize>((32 + tap / 2) * ShaftSquareSize + 32 + tap % 2)] =
                Vec3d(1.0, 1.0, 1.0);
        }

        REQUIRE(render::LightShaftDownsampleBloom(parameters, colors.View(), depths.View(),
                                                  view.renderSize, low));
        const double value = ShaftTexel(low, 16, 16).x;
        CHECK(value > 0.0);
        if (tap == 0) {
            full = value * 4.0;
        } else {
            CHECK(ShaftNear(value, tap == 4 ? full : full * 0.25));
        }
    }
}

// 다운샘플 표본의 무게중심은 배율·크기와 상관없이 출력 texel 중심이다: 깊이가 가로로 고르게 느는
// 장면이면 가림 mask가 그 texel 중심의 깊이다(어느 쪽으로 치우치면 반 픽셀만큼 다르다).
TEST(Renderer_LightShaftDownsampleCentered) {
    SystemAllocator allocator;
    RenderLightDesc light = MakeSun(Vec3d(1.0, 0.0, 0.0));
    light.occlusionDepthRange = 6400.0f;
    for (const int32 size : {64, 63}) {
        const RenderView view = MakeShaftView(size, size);
        Array<double> depths(allocator);
        REQUIRE(depths.TryResize(static_cast<usize>(size * size)));
        for (int32 y = 0; y < size; ++y) {
            for (int32 x = 0; x < size; ++x) {
                depths[static_cast<usize>(y * size + x)] = (x + 0.5) * 100.0;
            }
        }

        for (const uint32 factor : {2u, 3u, 4u, 8u}) {
            const LightShaftParameters parameters =
                render::ComputeLightShaftParameters(view, light, factor);
            LightShaftImage low(allocator);
            REQUIRE(render::LightShaftDownsampleOcclusion(parameters, depths.View(),
                                                          view.renderSize, low));
            const int32 center = low.size.x / 2;
            const double expected = (center + 0.5) / low.size.x * size * 100.0 / 6400.0;
            CHECK(ShaftNear(ShaftTexel(low, center, center).x, expected));
        }
    }
}

// 다운샘플(가림): 깊이 × 역범위를 0–1로 자른 값과 edge mask 중 큰 값이다. 가운데 texel은 깊이
// 값, 모서리는 edge(≈ 1)다. 장면 크기가 맞지 않으면 InvalidArgument다.
TEST(Renderer_LightShaftDownsampleOcclusion) {
    SystemAllocator allocator;
    const RenderView view = MakeShaftView(ShaftSquareSize, ShaftSquareSize);
    const LightShaftParameters parameters =
        render::ComputeLightShaftParameters(view, MakeSun(Vec3d(1.0, 0.0, 0.0)), 2);
    Array<double> depths(allocator);
    REQUIRE(depths.TryResize(static_cast<usize>(ShaftSquareSize * ShaftSquareSize)));
    for (double& depth : depths) {
        depth = 50000.0;
    }

    LightShaftImage low(allocator);
    REQUIRE(render::LightShaftDownsampleOcclusion(parameters, depths.View(), view.renderSize, low));
    REQUIRE(low.size == IntVec2(32, 32));
    const double centerUv = 16.5 / 32.0;
    const double centerEdge = ShaftEdge(parameters, centerUv, centerUv);
    CHECK(ShaftNear(ShaftTexel(low, 16, 16).x, math::Max(0.5, centerEdge)));
    CHECK(ShaftTexel(low, 16, 16).y == 1.0);
    CHECK(ShaftTexel(low, 0, 0).x > 0.99);
    const Result<void> mismatched =
        render::LightShaftDownsampleOcclusion(parameters, depths.View(), IntVec2(8, 8), low);
    CHECK(!mismatched && mismatched.Error() == ErrorCode::InvalidArgument);
}

// 다운샘플(bloom): 휘도 L = dot(C, (0.3, 0.59, 0.11)), 조정 = clamp(L − 문턱, 0, 최대), bloom =
// 배율·C/L·조정·2에 깊이 거리 mask(범위 뒤 반)·(1 − edge)·원점 mask²·tint를 곱한다. 범위 앞 반의
// 깊이는 0이고, 최대 밝기가 조정을 자른다.
TEST(Renderer_LightShaftDownsampleBloom) {
    SystemAllocator allocator;
    const RenderView view = MakeShaftView(ShaftSquareSize, ShaftSquareSize);
    RenderLightDesc sun = MakeSun(Vec3d(1.0, 0.0, 0.0));
    sun.bloomThreshold = 0.245f;
    sun.bloomTint = Vec3d(1.0, 0.5, 0.25);
    const LightShaftParameters parameters = render::ComputeLightShaftParameters(view, sun, 2);
    const usize count = static_cast<usize>(ShaftSquareSize * ShaftSquareSize);
    Array<Vec3d> colors(allocator);
    Array<double> depths(allocator);
    REQUIRE(colors.TryResize(count) && depths.TryResize(count));
    for (usize index = 0; index < count; ++index) {
        colors[index] = Vec3d(2.0, 1.0, 0.5);
        depths[index] = 100000.0;
    }

    LightShaftImage low(allocator);
    REQUIRE(render::LightShaftDownsampleBloom(parameters, colors.View(), depths.View(),
                                              view.renderSize, low));
    const double luminance = 2.0 * 0.3 + 1.0 * 0.59 + 0.5 * 0.11;
    const double adjusted = luminance - static_cast<double>(0.245f);
    const double centerUv = 16.5 / 32.0;
    const double originDistance =
        Vec2d(centerUv - parameters.blurOrigin.x, centerUv - parameters.blurOrigin.y).Length();
    const double originMask = 1.0 - math::Clamp(originDistance * 2.0, 0.0, 1.0);
    const double masks =
        0.5 * (1.0 - ShaftEdge(parameters, centerUv, centerUv)) * originMask * originMask;
    const double gain = static_cast<double>(0.2f) / luminance * adjusted * 2.0 * masks;
    CHECK(ShaftNear(ShaftTexel(low, 16, 16).x, 2.0 * gain));
    CHECK(ShaftNear(ShaftTexel(low, 16, 16).y, 1.0 * gain * 0.5));
    CHECK(ShaftNear(ShaftTexel(low, 16, 16).z, 0.5 * gain * 0.25));

    for (double& depth : depths) {
        depth = 40000.0;
    }

    REQUIRE(render::LightShaftDownsampleBloom(parameters, colors.View(), depths.View(),
                                              view.renderSize, low));
    CHECK(ShaftTexel(low, 16, 16).x == 0.0);

    sun.bloomThreshold = 0.0f;
    sun.bloomMaxBrightness = 0.5f;
    for (double& depth : depths) {
        depth = 100000.0;
    }

    const LightShaftParameters clamped = render::ComputeLightShaftParameters(view, sun, 2);
    REQUIRE(render::LightShaftDownsampleBloom(clamped, colors.View(), depths.View(),
                                              view.renderSize, low));
    const double clampedGain = static_cast<double>(0.2f) / luminance * 0.5 * 2.0 * masks;
    CHECK(ShaftNear(ShaftTexel(low, 16, 16).x, 2.0 * clampedGain));
}

// 방사 흐림: 상수 영상은 그대로다. 한 점 영상은 원점에서 그 점 너머의 texel에만 꼬리가 생긴다
// (표본이 texel에서 원점 쪽으로만 간다). 첫 pass 거리 0이면 그대로다.
TEST(Renderer_LightShaftRadialBlur) {
    SystemAllocator allocator;
    const RenderView view = MakeShaftView(ShaftSquareSize, ShaftSquareSize);
    const LightShaftParameters parameters =
        render::ComputeLightShaftParameters(view, MakeSun(Vec3d(1.0, 0.0, 0.0)), 2);
    LightShaftImage source(allocator);
    source.size = parameters.extent;
    REQUIRE(source.texels.TryResize(static_cast<usize>(source.size.x * source.size.y)));
    for (Vec3d& texel : source.texels) {
        texel = Vec3d(0.75, 0.5, 0.25);
    }

    LightShaftImage blurred(allocator);
    REQUIRE(render::LightShaftRadialBlur(parameters, 1, 0.1, source, blurred));
    bool constant = true;
    for (const Vec3d& texel : blurred.texels) {
        constant = constant && ShaftNear(texel.x, 0.75) && ShaftNear(texel.z, 0.25);
    }

    CHECK(constant);
    for (Vec3d& texel : source.texels) {
        texel = Vec3d();
    }

    source.texels[static_cast<usize>(16 * source.size.x + 22)] = Vec3d(12.0, 12.0, 12.0);
    // pass 2는 첫 pass 거리 × 4.8² > 1이라 원점까지 간다.
    REQUIRE(render::LightShaftRadialBlur(parameters, 2, 0.1, source, blurred));
    CHECK(ShaftTexel(blurred, 28, 16).x > 0.0);
    CHECK(ShaftTexel(blurred, 10, 16).x == 0.0);
    CHECK(ShaftTexel(blurred, 22, 26).x == 0.0);
    REQUIRE(render::LightShaftRadialBlur(parameters, 0, 0.0, source, blurred));
    CHECK(ShaftNear(ShaftTexel(blurred, 22, 16).x, 12.0) && ShaftTexel(blurred, 28, 16).x == 0.0);
}

// 해 원반(반지름 1.5 texel)이 texel 안에서 움직일 때 해에서 같은 거리의 빛무리 밝기가 얼마나
// 달라지는가다 (거리 15–50 texel에서 |값 − 평균| ÷ 평균의 최대). 할당 실패면 음수다.
double ShaftHaloWobble(bool prefilter) noexcept {
    SystemAllocator allocator;
    const RenderView view = MakeShaftView(ShaftHaloSize * 2, ShaftHaloSize * 2);
    LightShaftParameters parameters =
        render::ComputeLightShaftParameters(view, MakeSun(Vec3d(1.0, 0.0, 0.0)), 2);
    double values[ShaftHaloSteps][ShaftHaloDistances] = {};
    for (uint32 step = 0; step < ShaftHaloSteps; ++step) {
        const double center =
            ShaftHaloSize * 0.5 + static_cast<double>(step) / static_cast<double>(ShaftHaloSteps);
        const double middle = ShaftHaloSize * 0.5 + 0.5;
        LightShaftImage image(allocator);
        image.size = parameters.extent;
        if (!image.texels.TryResize(static_cast<usize>(image.size.x * image.size.y))) {
            return -1.0;
        }

        for (int32 y = 0; y < image.size.y; ++y) {
            for (int32 x = 0; x < image.size.x; ++x) {
                // 원반이 덮은 texel 면적을 4 × 4 표본으로 센다.
                uint32 covered = 0;
                for (uint32 tap = 0; tap < 16; ++tap) {
                    const Vec2d offset(x + (tap % 4 + 0.5) * 0.25 - center,
                                       y + (tap / 4 + 0.5) * 0.25 - middle);
                    covered += offset.Length() < ShaftHaloDiscRadius ? 1u : 0u;
                }

                const double value = covered / 16.0;
                image.texels[static_cast<usize>(y * image.size.x + x)] = Vec3d(value, value, value);
            }
        }

        parameters.blurOrigin = Vec2d(center / ShaftHaloSize, middle / ShaftHaloSize);
        LightShaftImage next(allocator);
        if (prefilter && (!render::LightShaftPrefilter(image, false, next) ||
                          !render::LightShaftPrefilter(next, true, image))) {
            return -1.0;
        }

        LightShaftImage first(allocator);
        LightShaftImage second(allocator);
        LightShaftImage halo(allocator);
        if (!render::LightShaftRadialBlur(parameters, 0, 0.1, image, first) ||
            !render::LightShaftRadialBlur(parameters, 1, 0.1, first, second) ||
            !render::LightShaftRadialBlur(parameters, 2, 0.1, second, halo)) {
            return -1.0;
        }

        for (uint32 index = 0; index < ShaftHaloDistances; ++index) {
            const double distance = ShaftHaloFirstDistance + static_cast<double>(index);
            values[step][index] =
                render::SampleLightShaftImage(
                    halo, Vec2d((center + distance) / ShaftHaloSize, middle / ShaftHaloSize))
                    .x;
        }
    }

    double worst = 0.0;
    for (uint32 index = 0; index < ShaftHaloDistances; ++index) {
        double mean = 0.0;
        for (uint32 step = 0; step < ShaftHaloSteps; ++step) {
            mean += values[step][index] / static_cast<double>(ShaftHaloSteps);
        }

        for (uint32 step = 0; step < ShaftHaloSteps; ++step) {
            worst = math::Max(worst, math::Abs(values[step][index] - mean) / mean);
        }
    }

    return worst;
}

// 미리 흐림: 상수 영상은 그대로고(가중치 합 1), 한 점은 가로·세로로 표준 편차 2 texel Gaussian이
// 된다.
TEST(Renderer_LightShaftPrefilterKernel) {
    SystemAllocator allocator;
    LightShaftImage source(allocator);
    source.size = IntVec2(32, 32);
    REQUIRE(source.texels.TryResize(32 * 32));
    for (Vec3d& texel : source.texels) {
        texel = Vec3d(0.75, 0.5, 0.25);
    }

    LightShaftImage wide(allocator);
    LightShaftImage smooth(allocator);
    REQUIRE(render::LightShaftPrefilter(source, false, wide));
    REQUIRE(render::LightShaftPrefilter(wide, true, smooth));
    CHECK(math::Abs(ShaftTexel(smooth, 0, 0).x - 0.75) < ShaftKernelTolerance);
    CHECK(math::Abs(ShaftTexel(smooth, 16, 9).z - 0.25) < ShaftKernelTolerance);
    for (Vec3d& texel : source.texels) {
        texel = Vec3d();
    }

    source.texels[16 * 32 + 16] = Vec3d(1.0, 1.0, 1.0);
    REQUIRE(render::LightShaftPrefilter(source, false, wide));
    REQUIRE(render::LightShaftPrefilter(wide, true, smooth));
    const double peak = ShaftTexel(smooth, 16, 16).x;
    // exp(−d² ÷ 8): 거리 2에서 0.60653, 대각선 (2, 2)에서 0.36788이다.
    CHECK(math::Abs(ShaftTexel(smooth, 18, 16).x / peak - 0.60653066) < ShaftKernelTolerance);
    CHECK(math::Abs(ShaftTexel(smooth, 16, 14).x / peak - 0.60653066) < ShaftKernelTolerance);
    CHECK(math::Abs(ShaftTexel(smooth, 18, 18).x / peak - 0.36787944) < ShaftKernelTolerance);
    CHECK(ShaftTexel(smooth, 23, 16).x == 0.0);
}

// 작은 해가 texel 안에서 움직여도 빛무리는 흔들리지 않는다(40.5g절 — 방사 흐림이 texel
// 격자를 12배쯤 키운다). 미리 흐림이 없으면 크게 흔들리므로 시험이 결함을 볼 수 있다.
TEST(Renderer_LightShaftHaloIsSteady) {
    const double raw = ShaftHaloWobble(false);
    const double steady = ShaftHaloWobble(true);
    REQUIRE(raw >= 0.0 && steady >= 0.0);
    CHECK(raw > ShaftHaloRawWobble);
    CHECK(steady < ShaftHaloSteadyWobble);
}

// 호스트가 프레임마다 준 광선 축 설정이 다음 ApplyFrame의 view 결과에 실린다(40.5g절 설정 전달).
// 주지 않으면 RendererDesc 값이다.
TEST(Renderer_LightShaftSettingsReachViews) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(ShaftWideWidth, ShaftWideHeight);
    view.bufferSize = view.renderSize;
    render::RenderLightAdd sun{render::RenderLightId{SlotHandle{0, 1}},
                               MakeSun(Vec3d(1.0, 0.0, 0.0))};
    sun.desc.lightShaftBloom = true;
    sun.desc.tangent = Vec3d(0.0, 1.0, 0.0);
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.lightAdds = Span<const render::RenderLightAdd>(&sun, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    REQUIRE(renderer.Views()[0].lightShaftBlooms.Size() == 1);
    CHECK(renderer.Views()[0].lightShaftBlooms[0].extent == IntVec2(256, 128));
    CHECK(renderer.Views()[0].lightShaftBlurPasses == render::LightShaftDefaultBlurPasses);

    packet.changes = {};
    render::RendererSystemSettings system;
    render::LightShaftSettings& settings = system.lightShaft;
    settings.downsampleFactor = 4;
    settings.blurPasses = 1;
    settings.firstPassDistance = 0.25f;
    renderer.SetSystemSettings(system);
    REQUIRE(renderer.ApplyFrame(packet, 2));
    REQUIRE(renderer.Views()[0].lightShaftBlooms.Size() == 1);
    CHECK(renderer.Views()[0].lightShaftBlooms[0].extent == IntVec2(128, 64));
    CHECK(renderer.Views()[0].lightShaftBlurPasses == 1);
    CHECK(renderer.Views()[0].lightShaftFirstPassDistance == 0.25f);

    settings.enabled = false;
    renderer.SetSystemSettings(system);
    REQUIRE(renderer.ApplyFrame(packet, 3));
    CHECK(renderer.Views()[0].lightShaftBlooms.IsEmpty());
}

// render.light_shaft.* 대입이 LightShaftSettingsFromCVars로 온다.
TEST(Renderer_LightShaftSettingsFromCVars) {
    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {{"render.light_shaft.quality", "0"},
                                          {"render.light_shaft.allow_taa", "0"},
                                          {"render.light_shaft.downsample_factor", "4"},
                                          {"render.light_shaft.blur_passes", "1"},
                                          {"render.light_shaft.first_pass_distance", "0.25"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::LightShaftSettings settings = render::LightShaftSettingsFromCVars();
    CHECK(!settings.enabled && !settings.allowTemporalAntiAliasing);
    CHECK(settings.downsampleFactor == 4 && settings.blurPasses == 1);
    CHECK(settings.firstPassDistance == 0.25f);
}

// 가림 마무리: x = 0이면 원점 근처는 어둡기이고 원점에서 멀수록 1로 간다(saturate(0.2·거리)). x =
// 1이면 어디나 1이다.
TEST(Renderer_LightShaftFinishOcclusion) {
    SystemAllocator allocator;
    const RenderView view = MakeShaftView(ShaftSquareSize, ShaftSquareSize);
    RenderLightDesc sun = MakeSun(Vec3d(1.0, 0.0, 0.0));
    sun.occlusionMaskDarkness = 0.1f;
    const LightShaftParameters parameters = render::ComputeLightShaftParameters(view, sun, 2);
    LightShaftImage source(allocator);
    source.size = parameters.extent;
    REQUIRE(source.texels.TryResize(static_cast<usize>(source.size.x * source.size.y)));
    LightShaftImage finished(allocator);
    REQUIRE(render::LightShaftFinishOcclusion(parameters, source, finished));
    const double darkness = static_cast<double>(0.1f);
    const auto expected = [&](int32 x, int32 y) noexcept {
        const double distance = Vec2d((x + 0.5) / 32.0 - parameters.blurOrigin.x,
                                      (y + 0.5) / 32.0 - parameters.blurOrigin.y)
                                    .Length();
        return math::Lerp(darkness, 1.0, math::Clamp(distance * 0.2, 0.0, 1.0));
    };
    CHECK(ShaftNear(ShaftTexel(finished, 16, 16).x, expected(16, 16)));
    CHECK(ShaftNear(ShaftTexel(finished, 0, 0).x, expected(0, 0)));
    CHECK(ShaftTexel(finished, 0, 0).x > ShaftTexel(finished, 16, 16).x);
    for (Vec3d& texel : source.texels) {
        texel = Vec3d(1.0, 1.0, 1.0);
    }

    REQUIRE(render::LightShaftFinishOcclusion(parameters, source, finished));
    bool open = true;
    for (const Vec3d& texel : finished.texels) {
        open = open && ShaftNear(texel.x, 1.0);
    }

    CHECK(open);
}

// 광선 축 TAA 섞기(40.5h절 LS1c — UE AA_LERP 64): 이웃 범위 안 history는 1/64로 현재 값 쪽으로
// 가고, 범위 밖 history는 이웃 최대(YCoCg)로 잘린 뒤 섞이며, reset이면 현재 값이다.
TEST(Renderer_LightShaftTemporalBlend) {
    const Vec3d neighbors[] = {Vec3d(0.8, 0.8, 0.8), Vec3d(1.0, 1.0, 1.0), Vec3d(1.2, 1.2, 1.2),
                               Vec3d(0.9, 0.9, 0.9), Vec3d(1.1, 1.1, 1.1)};
    const Span<const Vec3d> around(neighbors, 5);
    const Vec3d filtered(1.0, 1.0, 1.0);
    const Vec3d inside =
        render::LightShaftTemporalBlend(filtered, Vec3d(1.1, 1.1, 1.1), around, false);
    CHECK(ShaftNear(inside.x, 1.1 + (1.0 - 1.1) / 64.0));
    const Vec3d outside =
        render::LightShaftTemporalBlend(filtered, Vec3d(10.0, 10.0, 10.0), around, false);
    CHECK(ShaftNear(outside.y, 1.2 + (1.0 - 1.2) / 64.0));
    const Vec3d reset =
        render::LightShaftTemporalBlend(filtered, Vec3d(10.0, 10.0, 10.0), around, true);
    CHECK(ShaftNear(reset.x, 1.0) && ShaftNear(reset.z, 1.0));
    // 색이 다르면 YCoCg 축마다 자른다: 빨간 history는 회색 이웃의 Co 범위(0)로 잘린다.
    const Vec3d red =
        render::LightShaftTemporalBlend(filtered, Vec3d(1.0, 0.0, 0.0), around, false);
    CHECK(ShaftNear(red.x, red.z));
}

} // namespace rocks::test
