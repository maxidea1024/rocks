#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/ScreenSpaceReflections.h>
#include <TestSupport/Test.h>

// RS10b screen-space 반사 CPU 시험이다(Docs/Design/Renderer 34.2절 — UE GetSSRQualityForView·
// RenderScreenSpaceReflections): 품질 등급 고르기(cvar·후처리 품질·세기), 등급마다 추적 설정,
// 셰이더 상수(세기·roughness fade 배율·이전 UV 배율·HZB UV 배율·노출 보정·velocity 없음), CPU
// 참조의 입력 거부와 추적하지 않는 픽셀(하늘·Unlit·거친 표면·Off).
using namespace rocks;

namespace screen_space_reflections_tests_file {

namespace {

bool Near(float value, float expected, float tolerance = 1e-5f) noexcept {
    const float difference = value - expected;
    return (difference < 0.0f ? -difference : difference) <= tolerance;
}

render::PostSettings PostWith(float quality, float intensity = 100.0f) noexcept {
    render::PostSettings post;
    post.screenSpaceReflectionQuality = quality;
    post.screenSpaceReflectionIntensity = intensity;
    return post;
}

// 4 × 4 버퍼의 참조 입력이다(HZB mip 하나, history 4 × 4 — 행렬은 항등).
struct SsrTestInputs {
    explicit SsrTestInputs(Allocator& allocator) noexcept
        : deviceZ(allocator), surfaces(allocator), hzbValues(allocator), history(allocator),
          out(allocator), ambiguous(allocator) {
        (void)deviceZ.TryResize(16);
        (void)surfaces.TryResize(16);
        (void)hzbValues.TryResize(4);
        (void)history.TryResize(16);
        (void)out.TryResize(16);
        (void)ambiguous.TryResize(16);
        for (usize index = 0; index < 16; ++index) {
            deviceZ[index] = 0.5f;
            surfaces[index].normal = Vec3d(0.0, 0.0, 1.0);
            surfaces[index].roughness = 0.05;
            surfaces[index].valid = true;
            history[index] = Vec3d(1.0, 1.0, 1.0);
            out[index] = Vec4(7.0f, 7.0f, 7.0f, 7.0f);
            ambiguous[index] = 9;
        }

        for (float& value : hzbValues) {
            value = 0.5f;
        }

        mip = {IntVec2(2, 2), hzbValues.View()};
    }

    render::ScreenSpaceReflectionReferenceInputs Inputs() const noexcept {
        render::ScreenSpaceReflectionReferenceInputs inputs;
        inputs.bufferSize = IntVec2(4, 4);
        inputs.deviceZ = deviceZ.View();
        inputs.surfaces = surfaces.View();
        inputs.hzb = Span<const render::ScreenSpaceReflectionHzbMip>(&mip, 1);
        inputs.historySize = IntVec2(4, 4);
        inputs.history = history.View();
        return inputs;
    }

    Array<float> deviceZ;
    Array<render::ScreenSpaceReflectionSurface> surfaces;
    Array<float> hzbValues;
    Array<Vec3d> history;
    Array<Vec4> out;
    Array<uint8> ambiguous;
    render::ScreenSpaceReflectionHzbMip mip;
};

render::ScreenSpaceReflectionSetup SetupFor(render::ScreenSpaceReflectionQuality quality) noexcept {
    return render::ComputeScreenSpaceReflectionSetup(
        quality, render::PostSettings{}, Mat4d::Identity(), IntVec2(0, 0), IntVec2(4, 4),
        IntVec2(2, 2), IntVec2(4, 4), IntVec2(0, 0), IntVec2(4, 4), 1.0f, true);
}

} // namespace

// cvar 0·세기 1 미만이면 Off, 그 밖은 후처리 품질 문턱(80·60·40)과 cvar의 작은 쪽 등급이다(cvar는
// 4로 자른다). 기본 후처리(품질 50)와 기본 cvar 3은 Medium이다.
TEST(ScreenSpaceReflections_QualityFollowsCvarAndPost) {
    using Quality = render::ScreenSpaceReflectionQuality;
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(100.0f), 0) == Quality::Off);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(100.0f, 0.99f), 4) == Quality::Off);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(100.0f, 1.0f), 4) == Quality::Epic);
    CHECK(render::SelectScreenSpaceReflectionQuality(render::PostSettings{},
                                                     render::DefaultScreenSpaceReflectionQuality) ==
          Quality::Medium);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(100.0f), 9) == Quality::Epic);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(100.0f), 3) == Quality::High);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(100.0f), 1) == Quality::Low);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(79.9f), 4) == Quality::High);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(60.0f), 4) == Quality::High);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(59.9f), 4) == Quality::Medium);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(40.0f), 2) == Quality::Medium);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(39.9f), 4) == Quality::Low);
    CHECK(render::SelectScreenSpaceReflectionQuality(PostWith(0.0f), 4) == Quality::Low);
}

// 등급마다 step·ray 수와 glossy 여부다(UE SSRTReflections.usf).
TEST(ScreenSpaceReflections_SettingsPerQuality) {
    using Quality = render::ScreenSpaceReflectionQuality;
    const struct {
        Quality quality;
        uint32 steps;
        uint32 rays;
        bool glossy;
    } cases[] = {{Quality::Off, 0, 0, false},
                 {Quality::Low, 8, 1, false},
                 {Quality::Medium, 16, 1, false},
                 {Quality::High, 8, 4, true},
                 {Quality::Epic, 12, 12, true}};
    for (const auto& item : cases) {
        const render::ScreenSpaceReflectionSettings settings =
            render::ScreenSpaceReflectionSettingsOf(item.quality);
        CHECK(settings.steps == item.steps);
        CHECK(settings.rays == item.rays);
        CHECK(settings.glossy == item.glossy);
    }
}

// 세기는 saturate(% × 0.01), roughness fade 배율은 −2 ÷ MaxRoughness(범위 [0.01, 1]로 자름 — High
// 미만은 × 2), 이전 UV 배율·HZB UV 배율은 history·장면 사각형에서, 셰이더 상수는 같은 값이다.
TEST(ScreenSpaceReflections_SetupValues) {
    using Quality = render::ScreenSpaceReflectionQuality;
    render::PostSettings post;
    post.screenSpaceReflectionIntensity = 50.0f;
    const Mat4d clipToPrevClip = Mat4d::Identity();
    const render::ScreenSpaceReflectionSetup medium = render::ComputeScreenSpaceReflectionSetup(
        Quality::Medium, post, clipToPrevClip, IntVec2(0, 0), IntVec2(200, 100), IntVec2(128, 64),
        IntVec2(256, 128), IntVec2(16, 8), IntVec2(128, 64), 0.5f, false);
    CHECK(Near(medium.intensity, 0.5f));
    CHECK(Near(medium.roughnessMaskScale, -2.0f / 0.6f * 2.0f, 1e-4f));
    CHECK(Near(medium.prevScaleBias.x, 0.25f));
    CHECK(Near(medium.prevScaleBias.y, -0.25f));
    CHECK(Near(medium.prevScaleBias.z, 0.3125f));
    CHECK(Near(medium.prevScaleBias.w, 0.3125f));
    CHECK(Near(medium.hzbUvFactorAndInverse.x, 0.78125f));
    CHECK(Near(medium.hzbUvFactorAndInverse.y, 0.78125f));
    CHECK(Near(medium.hzbUvFactorAndInverse.z, 1.28f));
    CHECK(Near(medium.hzbUvFactorAndInverse.w, 1.28f));
    CHECK(Near(medium.preExposureCorrection, 0.5f));
    CHECK(!medium.velocityMissing);
    CHECK(medium.rectSize == IntVec2(200, 100));

    const render::ScreenSpaceReflectionConstants constants = render::ToShader(medium);
    CHECK(Near(constants.parameters.x, 0.5f));
    CHECK(Near(constants.parameters.y, medium.roughnessMaskScale));
    CHECK(Near(constants.parameters.z, 0.5f));
    CHECK(Near(constants.parameters.w, 0.0f));
    CHECK(Near(constants.prevScaleBias.z, 0.3125f));
    CHECK(Near(constants.hzbUvFactor.z, 1.28f));
    CHECK(constants.rect.z == 200 && constants.rect.w == 100);
    CHECK(Near(constants.clipToPrevClip.m[3][3], 1.0f) &&
          Near(constants.clipToPrevClip.m[0][1], 0.0f));

    post.screenSpaceReflectionIntensity = 250.0f;
    post.screenSpaceReflectionMaxRoughness = 0.0f;
    const render::ScreenSpaceReflectionSetup high = render::ComputeScreenSpaceReflectionSetup(
        Quality::High, post, clipToPrevClip, IntVec2(0, 0), IntVec2(64, 64), IntVec2(32, 32),
        IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64), 1.0f, true);
    CHECK(Near(high.intensity, 1.0f));
    CHECK(
        Near(high.roughnessMaskScale, -2.0f / render::ScreenSpaceReflectionMinMaxRoughness, 1e-3f));
    CHECK(Near(high.prevScaleBias.x, 0.5f) && Near(high.prevScaleBias.y, -0.5f) &&
          Near(high.prevScaleBias.z, 0.5f) && Near(high.prevScaleBias.w, 0.5f));
    CHECK(Near(render::ToShader(high).parameters.w, 1.0f));
}

// 상수의 비트는 velocity 없음(1)과 물 픽셀만(2 — 수면 pass)이다. 불투명 pass의 값은 0과 1 그대로고
// 나머지 상수는 수면 pass도 같다.
TEST(ScreenSpaceReflections_WaterFlag) {
    const render::PostSettings post;
    const bool velocityStates[] = {false, true};
    for (const bool velocityMissing : velocityStates) {
        render::ScreenSpaceReflectionSetup setup = render::ComputeScreenSpaceReflectionSetup(
            render::ScreenSpaceReflectionQuality::Medium, post, Mat4d::Identity(), IntVec2(0, 0),
            IntVec2(64, 64), IntVec2(32, 32), IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64), 0.5f,
            velocityMissing);
        CHECK(!setup.waterOnly);
        const render::ScreenSpaceReflectionConstants opaque = render::ToShader(setup);
        CHECK(opaque.parameters.w == (velocityMissing ? 1.0f : 0.0f));
        setup.waterOnly = true;
        const render::ScreenSpaceReflectionConstants water = render::ToShader(setup);
        CHECK(water.parameters.w == (velocityMissing ? 3.0f : 2.0f));
        CHECK(water.parameters.x == opaque.parameters.x &&
              water.parameters.y == opaque.parameters.y &&
              water.parameters.z == opaque.parameters.z);
        CHECK(water.prevScaleBias.x == opaque.prevScaleBias.x &&
              water.hzbUvFactor.x == opaque.hzbUvFactor.x && water.rect.z == opaque.rect.z);
    }
}

// 크기가 맞지 않는 입력(깊이·표면·history·velocity·HZB mip)과 빈 HZB·history는 거부다.
TEST(ScreenSpaceReflections_ReferenceRejectsBadInputs) {
    SystemAllocator allocator;
    SsrTestInputs data(allocator);
    const render::ScreenSpaceReflectionSetup setup =
        SetupFor(render::ScreenSpaceReflectionQuality::Low);
    CHECK(render::ComputeScreenSpaceReflectionReference(setup, data.Inputs(), data.out.View(),
                                                        data.ambiguous.View()));

    render::ScreenSpaceReflectionReferenceInputs inputs = data.Inputs();
    inputs.deviceZ = Span<const float>(data.deviceZ.Data(), 15);
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    inputs = data.Inputs();
    inputs.surfaces = Span<const render::ScreenSpaceReflectionSurface>(data.surfaces.Data(), 3);
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    inputs = data.Inputs();
    inputs.history = Span<const Vec3d>();
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    inputs = data.Inputs();
    inputs.historySize = IntVec2(0, 0);
    inputs.history = Span<const Vec3d>();
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    inputs = data.Inputs();
    const Vec2 velocity[3] = {};
    inputs.velocity = Span<const Vec2>(velocity, 3);
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    inputs = data.Inputs();
    inputs.hzb = Span<const render::ScreenSpaceReflectionHzbMip>();
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    inputs = data.Inputs();
    const render::ScreenSpaceReflectionHzbMip badMip{IntVec2(3, 3), data.hzbValues.View()};
    inputs.hzb = Span<const render::ScreenSpaceReflectionHzbMip>(&badMip, 1);
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, inputs, data.out.View(),
                                                         data.ambiguous.View()));
    CHECK(!render::ComputeScreenSpaceReflectionReference(
        setup, data.Inputs(), Span<Vec4>(data.out.Data(), 15), data.ambiguous.View()));
    CHECK(!render::ComputeScreenSpaceReflectionReference(setup, data.Inputs(), data.out.View(),
                                                         Span<uint8>(data.ambiguous.Data(), 15)));
}

// 추적하지 않는 픽셀은 0이고 경계 표지도 0이다: 하늘(device Z 0), Unlit(valid 거짓), fade가 0
// 이하인 거친 표면(Medium에서 MaxRoughness 0.6의 절반 0.3 이상), Off 등급(step 0), 장면 사각형 밖.
TEST(ScreenSpaceReflections_ReferenceSkipsUntracedPixels) {
    SystemAllocator allocator;
    SsrTestInputs data(allocator);
    data.deviceZ[0] = 0.0f;
    data.surfaces[1].valid = false;
    data.surfaces[2].roughness = 0.3;
    data.surfaces[3].roughness = 1.0;
    render::ScreenSpaceReflectionSetup setup =
        SetupFor(render::ScreenSpaceReflectionQuality::Medium);
    CHECK(render::ComputeScreenSpaceReflectionReference(setup, data.Inputs(), data.out.View(),
                                                        data.ambiguous.View()));
    for (usize index = 0; index < 4; ++index) {
        CHECK(data.out[index].x == 0.0f && data.out[index].w == 0.0f);
        CHECK(data.ambiguous[index] == 0);
    }

    setup = SetupFor(render::ScreenSpaceReflectionQuality::Off);
    CHECK(render::ComputeScreenSpaceReflectionReference(setup, data.Inputs(), data.out.View(),
                                                        data.ambiguous.View()));
    for (usize index = 0; index < 16; ++index) {
        CHECK(data.out[index].x == 0.0f && data.out[index].w == 0.0f);
        CHECK(data.ambiguous[index] == 0);
    }

    // 장면 사각형(오른쪽 아래 2 × 2) 밖은 등급과 상관없이 0이다.
    setup = render::ComputeScreenSpaceReflectionSetup(
        render::ScreenSpaceReflectionQuality::Off, render::PostSettings{}, Mat4d::Identity(),
        IntVec2(2, 2), IntVec2(2, 2), IntVec2(2, 2), IntVec2(4, 4), IntVec2(0, 0), IntVec2(4, 4),
        1.0f, true);
    for (Vec4& value : data.out) {
        value = Vec4(7.0f, 7.0f, 7.0f, 7.0f);
    }

    CHECK(render::ComputeScreenSpaceReflectionReference(setup, data.Inputs(), data.out.View(),
                                                        data.ambiguous.View()));
    CHECK(data.out[0].x == 0.0f && data.out[5].w == 0.0f && data.out[15].x == 0.0f);
}

// Forward+ SSR 세기(34.2절 RS10d — UE MobileSSR.cpp:107–138): 품질 Off·런타임 0이면 0, 후처리 세기
// × 런타임(음수면 1)을 [0, 1]로, 시간 AA가 아니고 런타임 < 0이면 0.4 이하다.
TEST(ScreenSpaceReflections_ForwardIntensity) {
    using render::ScreenSpaceReflectionQuality;
    const render::PostSettings full = PostWith(50.0f, 100.0f);
    const render::PostSettings half = PostWith(50.0f, 50.0f);
    const auto of = [](ScreenSpaceReflectionQuality quality, const render::PostSettings& post,
                       float runtime, bool temporal) noexcept {
        return render::ForwardScreenSpaceReflectionIntensityOf(quality, post, runtime, temporal);
    };
    CHECK(of(ScreenSpaceReflectionQuality::Off, full, -1.0f, true) == 0.0f);
    CHECK(of(ScreenSpaceReflectionQuality::Medium, full, 0.0f, true) == 0.0f);
    CHECK(Near(of(ScreenSpaceReflectionQuality::Medium, full, -1.0f, true), 1.0f));
    CHECK(Near(of(ScreenSpaceReflectionQuality::Medium, full, -1.0f, false), 0.4f));
    CHECK(Near(of(ScreenSpaceReflectionQuality::Medium, full, 0.5f, false), 0.5f));
    CHECK(Near(of(ScreenSpaceReflectionQuality::Medium, half, -1.0f, true), 0.5f));
    CHECK(Near(of(ScreenSpaceReflectionQuality::Low, full, 3.0f, true), 1.0f));
}

// Forward+ SSR 상수(UE MobileSSR.cpp:78–138): 이전 화면 UV 배율·bilinear min·max·HZB 배율·1/이전
// preExposure·roughness 한계 0.5 × clamp(MaxRoughness, 0.01, 0.6)·fade 배율 2/한계·noise 번호(시간
// AA면 프레임 mod 32). 크기·preExposure가 없으면 세기 0이다.
TEST(ScreenSpaceReflections_ForwardSetup) {
    render::PostSettings post = PostWith(50.0f);
    render::ForwardScreenSpaceReflectionSetupInputs inputs;
    inputs.intensity = 0.75f;
    inputs.post = &post;
    inputs.temporalAA = true;
    inputs.frameIndex = 45;
    inputs.hzbViewSize = IntVec2(64, 32);
    inputs.hzbSize = IntVec2(32, 16);
    inputs.historyExtent = IntVec2(100, 60);
    inputs.historyRectMin = IntVec2(4, 2);
    inputs.historyRectSize = IntVec2(80, 50);
    inputs.historyPreExposure = 2.0f;
    render::ForwardScreenSpaceReflectionSetup setup =
        render::ComputeForwardScreenSpaceReflectionSetup(inputs);
    CHECK(Near(setup.intensity, 0.75f));
    CHECK(Near(setup.inversePrevPreExposure, 0.5f));
    CHECK(Near(setup.roughnessCutoff, 0.3f));
    CHECK(Near(setup.fadeScale, 2.0f / 0.3f, 1e-4f));
    CHECK(setup.noiseIndex == 13);
    CHECK(Near(setup.prevScaleBias.x, 0.4f) && Near(setup.prevScaleBias.y, -25.0f / 60.0f) &&
          Near(setup.prevScaleBias.z, 0.44f) && Near(setup.prevScaleBias.w, 27.0f / 60.0f));
    CHECK(Near(setup.prevUvMinMax.x, 4.5f / 100.0f) && Near(setup.prevUvMinMax.y, 2.5f / 60.0f) &&
          Near(setup.prevUvMinMax.z, 83.5f / 100.0f) && Near(setup.prevUvMinMax.w, 51.5f / 60.0f));
    CHECK(Near(setup.hzbUvFactorAndInverse.x, 1.0f) && Near(setup.hzbUvFactorAndInverse.w, 1.0f));

    post.screenSpaceReflectionMaxRoughness = 0.9f;
    inputs.temporalAA = false;
    setup = render::ComputeForwardScreenSpaceReflectionSetup(inputs);
    CHECK(Near(setup.roughnessCutoff, 0.3f));
    CHECK(setup.noiseIndex == 0);
    post.screenSpaceReflectionMaxRoughness = 0.001f;
    setup = render::ComputeForwardScreenSpaceReflectionSetup(inputs);
    CHECK(Near(setup.roughnessCutoff, 0.005f));

    inputs.historyPreExposure = 0.0f;
    CHECK(render::ComputeForwardScreenSpaceReflectionSetup(inputs).intensity == 0.0f);
    inputs.historyPreExposure = 2.0f;
    inputs.hzbSize = IntVec2(0, 16);
    CHECK(render::ComputeForwardScreenSpaceReflectionSetup(inputs).intensity == 0.0f);
}

} // namespace screen_space_reflections_tests_file
