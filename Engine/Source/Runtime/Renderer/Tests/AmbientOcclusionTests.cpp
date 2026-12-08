#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/AmbientOcclusion.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// RS7c1 화면 AO(SSAO) 계획·상수·CPU 참조 시험이다(Docs/Design/Renderer 30.4절 — UE FSSAOHelper·
// GetSSAOShaderParameters·GetHZBParametersForAO·SystemTextures SSAORandomization). 기대값은 UE
// 기본값에서 손으로 계산한다.
using namespace rocks;

namespace ambient_occlusion_tests_file {

namespace {

constexpr float Tolerance = 1.0e-6f;
// 합성 장면의 근평면(cm — reversed-Z 무한 원근: device Z = near / 깊이)과 크기다.
constexpr double NearPlane = 10.0;
constexpr int32 SceneSide = 16;

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0f, math::Abs(expected));
}

render::PostSettings Quality(float quality) noexcept {
    render::PostSettings post;
    post.ambientOcclusionQuality = quality;
    return post;
}

// reversed-Z 무한 원근(UE FReversedZPerspectiveMatrix — M22 0, M23 1, M32 near, M33 0)이다.
Mat4d ReversedPerspective(double invTanHalfFov) noexcept {
    Mat4d matrix;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            matrix.At(row, column) = 0.0;
        }
    }

    matrix.At(0, 0) = invTanHalfFov;
    matrix.At(1, 1) = invTanHalfFov;
    matrix.At(2, 3) = 1.0;
    matrix.At(3, 2) = NearPlane;
    return matrix;
}

// ReversedPerspective(invTanHalfFov)의 역(view = translated world)과 view 크기 값이다: h = (ndc.x ÷
// a, ndc.y ÷ a, 1, d ÷ near)라 h.xyz ÷ h.w = (ndc.x z ÷ a, ndc.y z ÷ a, z), z = near ÷ d.
void FillClipToTranslatedWorld(render::AmbientOcclusionReferenceInputs& inputs,
                               double invTanHalfFov) noexcept {
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            inputs.clipToTranslatedWorld[row][column] = 0.0f;
        }
    }

    inputs.clipToTranslatedWorld[0][0] = static_cast<float>(1.0 / invTanHalfFov);
    inputs.clipToTranslatedWorld[1][1] = static_cast<float>(1.0 / invTanHalfFov);
    inputs.clipToTranslatedWorld[3][2] = 1.0f;
    inputs.clipToTranslatedWorld[2][3] = static_cast<float>(1.0 / NearPlane);
    inputs.invRenderSize =
        Vec2(1.0f / static_cast<float>(SceneSide), 1.0f / static_cast<float>(SceneSide));
    inputs.viewRectMin = Vec2(0.0f, 0.0f);
}

// 깊이가 고른 합성 장면이다(법선은 world (0, 0, −1) — view 단위 행렬이라 카메라 쪽).
struct SyntheticScene {
    explicit SyntheticScene(Allocator& allocator) noexcept
        : depth(allocator), gbuffer(allocator), random(allocator), hzb0(allocator), hzb1(allocator),
          hzb2(allocator) {
    }

    Array<float> depth;
    Array<float> gbuffer;
    Array<float> random;
    Array<float> hzb0;
    Array<float> hzb1;
    Array<float> hzb2;
    render::AmbientOcclusionImage hzbImages[3];
    render::AmbientOcclusionReferenceInputs inputs;
};

bool Fill(Array<float>& values, usize count, float value) noexcept {
    if (!values.TryResize(count)) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        values[index] = value;
    }

    return true;
}

// surfaceDepth는 장면 깊이, occluderDepth는 HZB 깊이(같으면 가림 없음)다.
bool BuildScene(SyntheticScene& scene, float surfaceDepth, float occluderDepth) noexcept {
    const usize texels = static_cast<usize>(SceneSide) * SceneSide;
    const float deviceZ = static_cast<float>(NearPlane) / surfaceDepth;
    const float occluderZ = static_cast<float>(NearPlane) / occluderDepth;
    if (!Fill(scene.depth, texels, deviceZ) || !scene.gbuffer.TryResize(texels * 4) ||
        !Fill(scene.hzb0, 64, occluderZ) || !Fill(scene.hzb1, 16, occluderZ) ||
        !Fill(scene.hzb2, 4, occluderZ)) {
        return false;
    }

    for (usize texel = 0; texel < texels; ++texel) {
        scene.gbuffer[texel * 4 + 0] = 0.5f;
        scene.gbuffer[texel * 4 + 1] = 0.5f;
        scene.gbuffer[texel * 4 + 2] = 0.0f;
        scene.gbuffer[texel * 4 + 3] = 1.0f;
    }

    uint8 bytes[render::AmbientOcclusionRandomSize * render::AmbientOcclusionRandomSize * 2] = {};
    if (!render::FillAmbientOcclusionRandomTexture(Span<uint8>(bytes)) ||
        !scene.random.TryResize(sizeof(bytes))) {
        return false;
    }

    for (usize index = 0; index < sizeof(bytes); ++index) {
        scene.random[index] = static_cast<float>(bytes[index]) / 255.0f;
    }

    scene.hzbImages[0] = {scene.hzb0.Data(), IntVec2(8, 8), 1};
    scene.hzbImages[1] = {scene.hzb1.Data(), IntVec2(4, 4), 1};
    scene.hzbImages[2] = {scene.hzb2.Data(), IntVec2(2, 2), 1};
    scene.inputs.sceneDepth = {scene.depth.Data(), IntVec2(SceneSide, SceneSide), 1};
    scene.inputs.gbufferA = {scene.gbuffer.Data(), IntVec2(SceneSide, SceneSide), 4};
    scene.inputs.hzb = Span<const render::AmbientOcclusionImage>(scene.hzbImages);
    scene.inputs.random = {
        scene.random.Data(),
        IntVec2(render::AmbientOcclusionRandomSize, render::AmbientOcclusionRandomSize), 2};
    scene.inputs.invDeviceZToWorldZ =
        render::ComputeInvDeviceZToWorldZTransform(ReversedPerspective(1.0));
    for (int32 row = 0; row < 3; ++row) {
        for (int32 column = 0; column < 3; ++column) {
            scene.inputs.translatedWorldToView[row][column] = row == column ? 1.0f : 0.0f;
        }
    }

    FillClipToTranslatedWorld(scene.inputs, 1.0);
    return true;
}

render::AmbientOcclusionViewInputs SyntheticView() noexcept {
    render::AmbientOcclusionViewInputs view;
    view.renderSize = IntVec2(SceneSide, SceneSide);
    view.unscaledSize = IntVec2(SceneSide, SceneSide);
    view.invTanHalfFov = 1.0;
    view.viewToClip = ReversedPerspective(1.0);
    view.hzbSize = IntVec2(8, 8);
    return view;
}

render::AmbientOcclusionViewport SyntheticViewport() noexcept {
    render::AmbientOcclusionViewport scene;
    scene.extent = IntVec2(SceneSide, SceneSide);
    scene.rectMax = IntVec2(SceneSide, SceneSide);
    return scene;
}

render::AmbientOcclusionPassParameters FinalParameters(const render::PostSettings& post,
                                                       bool depthBounds) noexcept {
    const render::AmbientOcclusionViewport scene = SyntheticViewport();
    const render::AmbientOcclusionConfig config = render::ComputeAmbientOcclusionConfig(post);
    return render::ComputeAmbientOcclusionPassParameters(post, SyntheticView(),
                                                         config.shaderQuality, scene, scene,
                                                         nullptr, false, depthBounds, false);
}

// golden 값(30.4절 개정 121)이다: UE PostProcessAmbientOcclusion.usf MainPSandCS·Common.ush 식을
// CPU 참조 코드와 따로 double로 세운다. 장면은 BuildScene과 같다(표면 깊이 1000, HZB 가림 깊이 950
// — wedge가 표본 위치에 민감한 거리라 표본 offset 0.01 차이가 약 1e-4 오차를 낸다, float 참조
// 오차는 약 1e-7. 법선 (0, 0, −1), 단위 view, FOV 90°, 기본 PostSettings — Power 2, Intensity 0.5,
// Bias 3, Radius 200 화면 공간, fade는 깊이 1000에서 0).
constexpr double GoldenSurfaceDepth = 1000.0;
constexpr double GoldenOccluderDepth = 950.0;
constexpr double GoldenTolerance = 1.0e-6;
// UE PAOS:118–143 표본 집합과 품질마다 단계 수다(CPU 참조의 표를 쓰지 않는다).
constexpr double GoldenSmallSamples[3][2] = {
    {0.0, -0.43}, {0.58 * 0.7, 0.814 * 0.7}, {-0.58, 0.814}};
constexpr double GoldenLargeSamples[6][2] = {{0.0, 0.2},       {0.325, 0.101},  {0.272, -0.396},
                                             {-0.385, -0.488}, {-0.711, 0.274}, {0.06, 0.9}};
constexpr uint32 GoldenSteps[5] = {1, 1, 2, 3, 3};

struct GoldenCase {
    uint32 quality = 0;
    // upsample이면 앞 level AO(고른 값)이고 아니면 음수다.
    double downsampledAo = -1.0;
};

// UE SystemTextures.cpp:797–849 기저 byte(Quantize8SignedByte)를 다시 계산해 ÷ 255 한다. UE처럼
// float 다: 기저 9(w = 8)의 cos(π/2)는 double이면 정확히 128.0 경계라 float(−4.4e-8 → 127)와
// 갈린다.
double GoldenRandom(uint32 base, uint32 channel) noexcept {
    const float w = render::AmbientOcclusionRandomReorder[base];
    const float ww = w / 16.0f * math::Pi<float>;
    const float length = 1.0f - (platform::PlatformMath::Sin(1.98f * w) * 0.5f + 0.5f) * 0.23f;
    const float value =
        (channel == 0 ? platform::PlatformMath::Cos(ww) : platform::PlatformMath::Sin(ww)) * length;
    return static_cast<double>(static_cast<int32>((value * 0.5f + 0.5f) * 255.0f + 0.5f)) / 255.0;
}

double GoldenClamp(double value) noexcept {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

// blur 앞 final 값(UE MainPSandCS — upsample lerp, fade, 1 − (1 − AO^Power) × Intensity)이다.
double GoldenCenter(const GoldenCase& golden, int32 x, int32 y) noexcept {
    const double depth = GoldenSurfaceDepth;
    const double occluder = GoldenOccluderDepth;
    const double side = static_cast<double>(SceneSide);
    const double screen[2] = {(x + 0.5) / side * 2.0 - 1.0, 1.0 - (y + 0.5) / side * 2.0};
    // bias: 0.003 × 깊이 × ScaleToFullRes 1 × (법선 × FovFix) — 법선 (0, 0, −1).
    const double position[3] = {screen[0] * depth, screen[1] * depth, depth - 0.003 * depth};
    // 반경: 200 ÷ 400 × 1.7^0 ÷ 4 × 깊이(화면 공간).
    const double radius = 200.0 / 400.0 / 4.0 * depth;
    // 무작위 texel = floor(uv × 0.25 × 64) = 픽셀, 기저 (x mod 4) + 4 (y mod 4).
    const uint32 base = static_cast<uint32>(x % 4 + 4 * (y % 4));
    const double randomVec[2] = {(GoldenRandom(base, 0) * 2.0 - 1.0) * radius,
                                 (GoldenRandom(base, 1) * 2.0 - 1.0) * radius};
    const double randomBase[4] = {randomVec[0] / position[2], randomVec[1] / position[2],
                                  -randomVec[1] / position[2], randomVec[0] / position[2]};
    const double center[2] = {position[0] / position[2], position[1] / position[2]};
    const double scaledNormalZ = -0.08 * depth;
    const bool large = golden.quality == 4;
    const uint32 samples = large ? 6 : 3;
    const uint32 steps = GoldenSteps[golden.quality];
    double weights[2] = {1.0e-4, 1.0e-4};
    for (uint32 sample = 0; sample < samples; ++sample) {
        const double* offset = large ? GoldenLargeSamples[sample] : GoldenSmallSamples[sample];
        const double local[2] = {offset[0] * randomBase[0] + offset[1] * randomBase[2],
                                 offset[0] * randomBase[1] + offset[1] * randomBase[3]};
        double horizon[2] = {0.0, 0.0};
        for (uint32 step = 0; step < steps; ++step) {
            const double scale = static_cast<double>(step + 1) / static_cast<double>(steps);
            for (int32 sideIndex = 0; sideIndex < 2; ++sideIndex) {
                const double sign = sideIndex == 0 ? 1.0 : -1.0;
                const double sampleX = center[0] + sign * scale * local[0];
                const double sampleY = center[1] + sign * scale * local[1];
                const double delta[3] = {sampleX * occluder - position[0],
                                         sampleY * occluder - position[1], occluder - position[2]};
                const double lengthSquared =
                    delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2];
                const double wedge = GoldenClamp(delta[2] * scaledNormalZ / lengthSquared);
                horizon[sideIndex] = horizon[sideIndex] > wedge ? horizon[sideIndex] : wedge;
            }
        }

        weights[0] +=
            (1.0 - horizon[0]) * (1.0 - horizon[0]) + (1.0 - horizon[1]) * (1.0 - horizon[1]);
        weights[1] += 2.0;
    }

    double ao = weights[0] / weights[1];
    if (golden.downsampledAo >= 0.0) {
        // final 4점 모두 깊이·법선 가중 1: (ε + 4c) ÷ (ε + 4), MipBlend 0.6.
        const double filtered = (1.0e-4 + 4.0 * golden.downsampledAo) / (1.0e-4 + 4.0);
        ao += 0.6 * (filtered - ao);
    }

    const double fade = GoldenClamp(depth / 5000.0 - (8000.0 - 5000.0) / 5000.0);
    ao += fade * (1.0 - ao);
    return 1.0 - (1.0 - ao * ao) * 0.5;
}

// quad blur(품질 1·2 — 법선이 같아 가중이 고르다: 가운데·가로 짝·세로 짝 ⅓씩)까지 한 final이다.
double GoldenFinal(const GoldenCase& golden, int32 x, int32 y) noexcept {
    const double center = GoldenCenter(golden, x, y);
    if (golden.quality != 1 && golden.quality != 2) {
        return center;
    }

    return (center + GoldenCenter(golden, x ^ 1, y) + GoldenCenter(golden, x, y ^ 1)) / 3.0;
}

} // namespace

// level·셰이더 품질 경계(UE 1 + (q > 70) + (q > 35), (q > 75) + (q > 55) + (q > 25) + (q > 5))다.
TEST(Renderer_AmbientOcclusionConfigBoundaries) {
    const auto at = [](float quality) noexcept {
        return render::ComputeAmbientOcclusionConfig(Quality(quality));
    };
    CHECK(at(50.0f).levels == 2 && at(50.0f).shaderQuality == 2);
    CHECK(at(35.0f).levels == 1 && at(35.1f).levels == 2);
    CHECK(at(70.0f).levels == 2 && at(70.1f).levels == 3);
    CHECK(at(5.0f).shaderQuality == 0 && at(5.1f).shaderQuality == 1);
    CHECK(at(25.0f).shaderQuality == 1 && at(25.1f).shaderQuality == 2);
    CHECK(at(55.0f).shaderQuality == 2 && at(55.1f).shaderQuality == 3);
    CHECK(at(75.0f).shaderQuality == 3 && at(75.1f).shaderQuality == 4);
    // 품질은 100으로 자른다(r.AmbientOcclusionMaxQuality), 0도 level 1(UE "don't expose 0").
    CHECK(at(150.0f).levels == 3 && at(150.0f).shaderQuality == 4);
    CHECK(at(0.0f).levels == 1 && at(0.0f).shaderQuality == 0);
    // level 칸(CVar)은 품질을 덮고 3으로 자른다.
    render::PostSettings post;
    post.ambientOcclusionLevels = 1;
    CHECK(render::ComputeAmbientOcclusionConfig(post).levels == 1);
    post.ambientOcclusionLevels = 7;
    CHECK(render::ComputeAmbientOcclusionConfig(post).levels == 3);
}

// 켜짐(UE ShouldRenderScreenSpaceAmbientOcclusion)과 기본값(UE FPostProcessSettings)이다.
TEST(Renderer_AmbientOcclusionEnabled) {
    render::PostSettings post;
    CHECK(Near(post.ambientOcclusionIntensity, 0.5f) && Near(post.ambientOcclusionRadius, 200.0f));
    CHECK(post.ambientOcclusionLevels == -1 &&
          post.ambientOcclusionMethod == render::AmbientOcclusionMethod::Ssao);
    CHECK(render::IsAmbientOcclusionEnabled(post));
    post.ambientOcclusionIntensity = 0.0f;
    CHECK(!render::IsAmbientOcclusionEnabled(post));
    post = render::PostSettings{};
    post.ambientOcclusionRadius = 0.09f;
    CHECK(!render::IsAmbientOcclusionEnabled(post));
    post.ambientOcclusionRadius = 0.1f;
    CHECK(render::IsAmbientOcclusionEnabled(post));
    post.ambientOcclusionLevels = 0;
    CHECK(!render::IsAmbientOcclusionEnabled(post));
    render::AmbientOcclusionPlan plan;
    CHECK(!render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                        render::RenderPath::Deferred, plan));
}

// 품질 기능(UE PAOS:52–77 — setup 입력이면 6점)이다.
TEST(Renderer_AmbientOcclusionQualityFeatures) {
    const auto final2 = render::AmbientOcclusionQualityFeatures(2, false);
    CHECK(final2.sampleCount == 3 && final2.steps == 2 && final2.quadBlur);
    const auto final4 = render::AmbientOcclusionQualityFeatures(4, false);
    CHECK(final4.sampleCount == 6 && final4.steps == 3 && !final4.quadBlur);
    const auto step0 = render::AmbientOcclusionQualityFeatures(0, true);
    CHECK(step0.sampleCount == 6 && step0.steps == 1 && !step0.quadBlur);
    const auto step1 = render::AmbientOcclusionQualityFeatures(1, true);
    CHECK(step1.sampleCount == 6 && step1.steps == 1 && step1.quadBlur);
    CHECK(render::AmbientOcclusionSampleOffsets(3).Size() == 3);
    CHECK(render::AmbientOcclusionSampleOffsets(6).Size() == 6);
    CHECK(render::AmbientOcclusionSampleOffsets(5).IsEmpty());
}

// GetDownscaledViewport(올림 나눗셈, min은 내림)와 계획이다.
TEST(Renderer_AmbientOcclusionPlan) {
    render::AmbientOcclusionViewport viewport;
    viewport.extent = IntVec2(1281, 721);
    viewport.rectMin = IntVec2(1, 3);
    viewport.rectMax = IntVec2(1281, 721);
    const auto half = render::DownscaleAmbientOcclusionViewport(viewport, 2);
    CHECK(half.extent.x == 641 && half.extent.y == 361);
    CHECK(half.rectMin.x == 0 && half.rectMin.y == 1);
    CHECK(half.rectMax.x == 641 && half.rectMax.y == 361);
    render::AmbientOcclusionViewport one;
    one.extent = IntVec2(1, 1);
    one.rectMax = IntVec2(1, 1);
    const auto tiny = render::DownscaleAmbientOcclusionViewport(one, 2);
    CHECK(tiny.extent.x == 1 && tiny.extent.y == 1 && tiny.rectMax.x == 1);

    render::AmbientOcclusionPlan plan;
    REQUIRE(render::PlanAmbientOcclusion(render::PostSettings{}, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), render::RenderPath::Deferred, plan));
    CHECK(plan.config.levels == 2 && !plan.depthBounds && !plan.normalFromDepth);
    CHECK(plan.setup[0].extent.x == 640 && plan.setup[0].extent.y == 360);
    CHECK(plan.setup[1].extent.x == 0);
    render::PostSettings post;
    post.ambientOcclusionLevels = 3;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), render::RenderPath::Deferred, plan));
    CHECK(plan.setup[1].extent.x == 320 && plan.setup[1].extent.y == 180);
    post.ambientOcclusionLevels = 1;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), render::RenderPath::Deferred, plan));
    CHECK(plan.depthBounds);
}

// 패스 상수(UE GetSSAOShaderParameters·GetHZBParametersForAO)다.
TEST(Renderer_AmbientOcclusionPassParameters) {
    render::PostSettings post;
    render::AmbientOcclusionViewInputs view;
    view.renderSize = IntVec2(1280, 720);
    view.unscaledSize = IntVec2(1600, 900);
    view.invTanHalfFov = 1.25;
    view.temporalSampleIndex = 11;
    view.viewToClip = ReversedPerspective(1.25);
    view.hzbSize = IntVec2(1024, 512);
    render::AmbientOcclusionViewport scene;
    scene.extent = IntVec2(1280, 720);
    scene.rectMax = IntVec2(1280, 720);
    const auto half = render::DownscaleAmbientOcclusionViewport(scene, 2);

    // step(½): ScaleToFullRes 2, 반경 200 ÷ 400 × 1.7 ÷ 4, ViewportUVToRandomUV = 640 ÷ 64.
    const auto step = render::ComputeAmbientOcclusionPassParameters(post, view, 2, half, scene,
                                                                    nullptr, true, false, false);
    CHECK(Near(step.scaleToFullRes, 2.0f));
    CHECK(Near(step.radius, 0.5f * 1.7f / 4.0f, 1.0e-5f));
    CHECK(Near(step.uvToRandom.x, 10.0f) && Near(step.uvToRandom.y, 360.0f / 64.0f));
    CHECK(Near(step.lerpFactor, 0.0f) && !step.upsample && step.setupAsInput);
    CHECK(step.rectSize.x == 640 && step.rectSize.y == 360);
    // 1 / extent는 CPU가 넘긴다(개정 121).
    CHECK(step.extentInverse.x == 1.0f / 640.0f && step.extentInverse.y == 1.0f / 360.0f);

    // final: 반경 0.125, bias 3 ÷ 1000, fade (1/5000, −0.6), 비율은 unscaled(1600 ÷ 900).
    const auto final = render::ComputeAmbientOcclusionPassParameters(post, view, 2, scene, scene,
                                                                     &half, false, false, false);
    CHECK(Near(final.scaleToFullRes, 1.0f) && Near(final.radius, 0.125f));
    CHECK(Near(final.bias, 0.003f) && Near(final.power, 2.0f) && Near(final.intensity, 0.5f));
    CHECK(Near(final.fadeMul, 1.0f / 5000.0f) && Near(final.fadeAdd, -0.6f));
    CHECK(Near(final.ratio, 1600.0f / 900.0f) && Near(final.invTanHalfFov, 1.25f));
    CHECK(final.upsample && Near(final.lerpFactor, 0.6f));
    CHECK(final.downsampledMax.x == 640 && final.downsampledMax.y == 360);
    // TAA 번호 11 mod 8 = 3 → 3 × (2.48, 7.52) ÷ 64.
    CHECK(Near(final.temporalOffset.x, 3.0f * 2.48f / 64.0f, 1.0e-5f));
    CHECK(Near(final.temporalOffset.y, 3.0f * 7.52f / 64.0f, 1.0e-5f));
    // HZB: s = (1280 ÷ 2048, 720 ÷ 1024), scale (½ s.x, −½ s.y), bias (½ s.x, ½ s.y).
    CHECK(Near(final.hzbScale.x, 0.3125f) && Near(final.hzbScale.y, -0.3515625f));
    CHECK(Near(final.hzbBias.x, 0.3125f) && Near(final.hzbBias.y, 0.3515625f));
    // DepthFar = near ÷ FadeDistance(reversed-Z 무한 원근).
    CHECK(Near(final.depthFar, 10.0f / 8000.0f));

    // ScaleToFullRes는 UE처럼 정수 나눗셈이다(1281 ÷ 641 = 1).
    render::AmbientOcclusionViewport odd;
    odd.extent = IntVec2(1281, 721);
    odd.rectMax = IntVec2(1281, 721);
    const auto oddHalf = render::DownscaleAmbientOcclusionViewport(odd, 2);
    const auto oddStep = render::ComputeAmbientOcclusionPassParameters(post, view, 2, oddHalf, odd,
                                                                       nullptr, true, false, false);
    CHECK(Near(oddStep.scaleToFullRes, 1.0f) && Near(oddStep.radius, 0.125f));

    // 월드 공간 반경: ÷ 400 없음, 반경 200 × 1.7 ÷ 4.
    post.ambientOcclusionRadiusInWorldSpace = true;
    const auto world = render::ComputeAmbientOcclusionPassParameters(post, view, 2, half, scene,
                                                                     nullptr, true, false, false);
    CHECK(Near(world.radius, 85.0f, 1.0e-5f) && Near(world.scaleRadiusInWorldSpace, 1.0f));

    // setup: ThresholdInverse = 0.01 × 640 ÷ 1280, 끝 UV = (1280 − 0.5) ÷ 1280.
    const auto setup = render::ComputeAmbientOcclusionSetupParameters(post, scene, half, scene);
    CHECK(Near(setup.thresholdInverse, 0.005f) && Near(setup.inputExtentInverse.x, 1.0f / 1280.0f));
    CHECK(Near(setup.bufferUvMax.x, 1279.5f / 1280.0f) &&
          Near(setup.bufferUvMax.y, 719.5f / 720.0f));
    CHECK(setup.outputRectSize.x == 640 && setup.inputRectSize.x == 1280);
    CHECK(setup.ratio.x == 2.0f && setup.ratio.y == 2.0f);
}

// 무작위 기저(UE SystemTextures.cpp:797–849 식을 double로 다시 계산해 ±1 byte)와 4×4 반복이다.
TEST(Renderer_AmbientOcclusionRandomBases) {
    uint8 bases[render::AmbientOcclusionRandomBaseCount][2] = {};
    render::ComputeAmbientOcclusionRandomBases(bases);
    // 기저 0: w = 0 → (0.885, 0) → (240, 128).
    CHECK(bases[0][0] == 240 && bases[0][1] == 128);
    for (uint32 position = 0; position < render::AmbientOcclusionRandomBaseCount; ++position) {
        const double w = render::AmbientOcclusionRandomReorder[position];
        const double ww = w / 16.0 * math::Pi<double>;
        const double length = 1.0 - (platform::PlatformMath::Sin(1.98 * w) * 0.5 + 0.5) * 0.23;
        const int32 c = static_cast<int32>(
            (platform::PlatformMath::Cos(ww) * length * 0.5 + 0.5) * 255.0 + 0.5);
        const int32 s = static_cast<int32>(
            (platform::PlatformMath::Sin(ww) * length * 0.5 + 0.5) * 255.0 + 0.5);
        const int32 deltaC = static_cast<int32>(bases[position][0]) - c;
        const int32 deltaS = static_cast<int32>(bases[position][1]) - s;
        CHECK(deltaC >= -1 && deltaC <= 1);
        CHECK(deltaS >= -1 && deltaS <= 1);
    }

    uint8 texture[render::AmbientOcclusionRandomSize * render::AmbientOcclusionRandomSize * 2] = {};
    CHECK(!render::FillAmbientOcclusionRandomTexture(Span<uint8>(texture, 16)));
    REQUIRE(render::FillAmbientOcclusionRandomTexture(Span<uint8>(texture)));
    // texel (5, 6) → 기저 (5 mod 4) + 4 (6 mod 4) = 9, texel (61, 2) → 1 + 8 = 9.
    const auto at = [&](int32 x, int32 y, int32 channel) noexcept {
        return texture[(static_cast<usize>(y) * render::AmbientOcclusionRandomSize +
                        static_cast<usize>(x)) *
                           2 +
                       static_cast<usize>(channel)];
    };
    CHECK(at(5, 6, 0) == bases[9][0] && at(5, 6, 1) == bases[9][1]);
    CHECK(at(61, 2, 0) == bases[9][0] && at(0, 0, 1) == bases[0][1]);
}

// device Z 변환(UE CreateInvDeviceZToWorldZTransform)이다.
TEST(Renderer_AmbientOcclusionDeviceZ) {
    const Vec4 perspective = render::ComputeInvDeviceZToWorldZTransform(ReversedPerspective(1.0));
    CHECK(Near(perspective.x, 0.0f) && Near(perspective.y, 0.0f) && Near(perspective.z, 0.1f));
    CHECK(Near(render::ConvertFromDeviceZ(0.01f, perspective), 1000.0f, 1.0e-5f));
    // 직교(M33 1): 깊이 = z / M22 − M32 / M22(+1 − 1).
    Mat4d ortho;
    ortho.At(2, 2) = 0.5;
    ortho.At(3, 2) = 0.25;
    ortho.At(3, 3) = 1.0;
    const Vec4 orthographic = render::ComputeInvDeviceZToWorldZTransform(ortho);
    CHECK(Near(orthographic.x, 2.0f) && Near(orthographic.y, 0.5f) && Near(orthographic.w, 1.0f));
    CHECK(Near(render::ConvertFromDeviceZ(1.0f, orthographic), 1.5f));
}

// 가림 없는 평면(HZB = 표면 깊이)은 AO 1이고 앞에 가리개가 있으면 어두워진다(final, 품질 2 —
// quad blur 포함). 하늘(device Z 0)은 fade로 1이다.
TEST(Renderer_AmbientOcclusionReferencePixels) {
    SystemAllocator allocator;
    SyntheticScene open(allocator);
    REQUIRE(BuildScene(open, 1000.0f, 1000.0f));
    const render::PostSettings post;
    const auto parameters = FinalParameters(post, false);
    float values[SceneSide * SceneSide] = {};
    uint8 uncertain[SceneSide * SceneSide] = {};
    REQUIRE(render::ComputeAmbientOcclusionPassReference(
        open.inputs, parameters, render::AmbientOcclusionPassImages{},
        IntVec2(SceneSide, SceneSide), Span<float>(values), Span<uint8>(uncertain)));
    for (const float value : values) {
        CHECK(Near(value, 1.0f, 1.0e-5f));
    }

    SyntheticScene occluded(allocator);
    REQUIRE(BuildScene(occluded, 1000.0f, 500.0f));
    REQUIRE(render::ComputeAmbientOcclusionPassReference(
        occluded.inputs, parameters, render::AmbientOcclusionPassImages{},
        IntVec2(SceneSide, SceneSide), Span<float>(values), Span<uint8>(uncertain)));
    for (const float value : values) {
        CHECK(value < 0.95f && value >= 0.5f);
    }

    // 하늘: 깊이가 아주 커서 fade가 1이다.
    SyntheticScene sky(allocator);
    REQUIRE(BuildScene(sky, 1000.0f, 500.0f));
    for (float& depth : sky.depth) {
        depth = 0.0f;
    }

    REQUIRE(render::ComputeAmbientOcclusionPassReference(
        sky.inputs, parameters, render::AmbientOcclusionPassImages{}, IntVec2(SceneSide, SceneSide),
        Span<float>(values), Span<uint8>(uncertain)));
    for (const float value : values) {
        CHECK(Near(value, 1.0f, 1.0e-5f));
    }

    // 깊이 경계 시험(level 1): FadeDistance보다 먼(device Z < near ÷ 8000) 픽셀은 1, 가까운 픽셀은
    // 그대로 계산한다.
    SyntheticScene far(allocator);
    REQUIRE(BuildScene(far, 1000.0f, 500.0f));
    for (int32 x = 0; x < SceneSide; ++x) {
        far.depth[static_cast<usize>(x)] = static_cast<float>(NearPlane) / 9000.0f;
    }

    const auto bounded = FinalParameters(post, true);
    REQUIRE(render::ComputeAmbientOcclusionPassReference(
        far.inputs, bounded, render::AmbientOcclusionPassImages{}, IntVec2(SceneSide, SceneSide),
        Span<float>(values), Span<uint8>(uncertain)));
    CHECK(Near(values[0], 1.0f) && Near(values[SceneSide - 1], 1.0f));
    CHECK(values[SceneSide * (SceneSide / 2)] < 0.95f);
}

// CPU 참조 final을 UE 식 golden(double, 따로 세움)과 ±1e-6로 대조한다: 셰이더 품질 2(3점·2단계·
// quad blur), 3(3점·3단계), 4(6점·3단계)와 품질 2 upsample(앞 level AO 0.3)이다(30.4절 개정 121).
TEST(Renderer_AmbientOcclusionGolden) {
    uint8 bases[render::AmbientOcclusionRandomBaseCount][2] = {};
    render::ComputeAmbientOcclusionRandomBases(bases);
    for (uint32 base = 0; base < render::AmbientOcclusionRandomBaseCount; ++base) {
        CHECK(Near(static_cast<float>(bases[base][0]) / 255.0f,
                   static_cast<float>(GoldenRandom(base, 0))));
        CHECK(Near(static_cast<float>(bases[base][1]) / 255.0f,
                   static_cast<float>(GoldenRandom(base, 1))));
    }

    SystemAllocator allocator;
    SyntheticScene scene(allocator);
    REQUIRE(BuildScene(scene, static_cast<float>(GoldenSurfaceDepth),
                       static_cast<float>(GoldenOccluderDepth)));
    const render::PostSettings post;
    const render::AmbientOcclusionViewport viewport = SyntheticViewport();
    const render::AmbientOcclusionViewport half =
        render::DownscaleAmbientOcclusionViewport(viewport, 2);
    constexpr usize HalfTexels = static_cast<usize>(SceneSide / 2) * (SceneSide / 2);
    // upsample 입력: 앞 level setup(법선 (0, 0, −1) × 0.5 + 0.5, 깊이 ÷ 131072)과 고른 AO다.
    constexpr double DownsampledAo = 0.3;
    float normals[HalfTexels * 4] = {};
    float downsampled[HalfTexels] = {};
    for (usize texel = 0; texel < HalfTexels; ++texel) {
        normals[texel * 4 + 0] = 0.5f;
        normals[texel * 4 + 1] = 0.5f;
        normals[texel * 4 + 2] = 0.0f;
        normals[texel * 4 + 3] =
            static_cast<float>(GoldenSurfaceDepth) / render::AmbientOcclusionDepthScale;
        downsampled[texel] = static_cast<float>(DownsampledAo);
    }

    const GoldenCase cases[] = {{2, -1.0}, {3, -1.0}, {4, -1.0}, {2, DownsampledAo}};
    float previous[SceneSide * SceneSide] = {};
    for (const GoldenCase& golden : cases) {
        const bool upsample = golden.downsampledAo >= 0.0;
        const auto parameters = render::ComputeAmbientOcclusionPassParameters(
            post, SyntheticView(), golden.quality, viewport, viewport, upsample ? &half : nullptr,
            false, false, false);
        render::AmbientOcclusionPassImages images;
        if (upsample) {
            images.normals = {normals, half.extent, 4};
            images.downsampledAo = {downsampled, half.extent, 1};
        }

        float values[SceneSide * SceneSide] = {};
        uint8 uncertain[SceneSide * SceneSide] = {};
        REQUIRE(render::ComputeAmbientOcclusionPassReference(scene.inputs, parameters, images,
                                                             viewport.extent, Span<float>(values),
                                                             Span<uint8>(uncertain)));
        double largestError = 0.0;
        uint32 occluded = 0;
        uint32 changed = 0;
        for (int32 y = 0; y < SceneSide; ++y) {
            for (int32 x = 0; x < SceneSide; ++x) {
                const usize index = static_cast<usize>(y) * SceneSide + static_cast<usize>(x);
                const double expected = GoldenFinal(golden, x, y);
                const double error = math::Abs(static_cast<double>(values[index]) - expected);
                largestError = error > largestError ? error : largestError;
                occluded += expected < 0.95 ? 1u : 0u;
                changed += math::Abs(values[index] - previous[index]) > 1.0e-3f ? 1u : 0u;
                previous[index] = values[index];
            }
        }

        if (largestError > GoldenTolerance || changed == 0) {
            printf("    golden quality %u upsample %d: largest error %.3g, changed %u\n",
                   golden.quality, upsample ? 1 : 0, largestError, changed);
        }

        CHECK(largestError <= GoldenTolerance);
        // 공허한 통과 방지: 가리개 앞이라 모두 어둡고, 품질·upsample마다 결과가 다르다.
        CHECK(occluded == static_cast<uint32>(SceneSide * SceneSide));
        CHECK(changed > 0);
    }
}

// setup: 깊이가 고르면 법선 평균은 그 법선, a = 깊이 ÷ 131072다.
TEST(Renderer_AmbientOcclusionSetupReference) {
    SystemAllocator allocator;
    SyntheticScene scene(allocator);
    REQUIRE(BuildScene(scene, 1000.0f, 1000.0f));
    render::AmbientOcclusionViewport full;
    full.extent = IntVec2(SceneSide, SceneSide);
    full.rectMax = IntVec2(SceneSide, SceneSide);
    const auto half = render::DownscaleAmbientOcclusionViewport(full, 2);
    const auto parameters =
        render::ComputeAmbientOcclusionSetupParameters(render::PostSettings{}, full, half, full);
    Vec4 out[(SceneSide / 2) * (SceneSide / 2)];
    uint8 uncertain[(SceneSide / 2) * (SceneSide / 2)] = {};
    CHECK(!render::ComputeAmbientOcclusionSetupReference(
        scene.inputs, parameters, half.extent, Span<Vec4>(out, 4), Span<uint8>(uncertain)));
    REQUIRE(render::ComputeAmbientOcclusionSetupReference(scene.inputs, parameters, half.extent,
                                                          Span<Vec4>(out), Span<uint8>(uncertain)));
    // 가중 평균의 합·가중치는 UE처럼 0.0001에서 시작한다: (4v + ε) ÷ (4 + ε).
    const float epsilon = render::AmbientOcclusionWeightEpsilon;
    const float averaged = (4.0f * 0.5f + epsilon) / (4.0f + epsilon);
    const float zero = epsilon / (4.0f + epsilon);
    for (const Vec4& texel : out) {
        CHECK(Near(texel.x, averaged, 1.0e-6f) && Near(texel.y, averaged, 1.0e-6f) &&
              Near(texel.z, zero, 1.0e-6f));
        CHECK(Near(texel.w, 1000.0f / render::AmbientOcclusionDepthScale, 1.0e-4f));
    }

    // 2:1 축소의 tap은 texel 가운데라 불확실 픽셀이 없다.
    for (const uint8 flag : uncertain) {
        CHECK(flag == 0);
    }

    // 하늘(device Z 0 — 깊이 약 10¹³)은 half 최대 유한값으로 자른다(Rocks 차이, 개정 121).
    for (float& depth : scene.depth) {
        depth = 0.0f;
    }

    REQUIRE(render::ComputeAmbientOcclusionSetupReference(scene.inputs, parameters, half.extent,
                                                          Span<Vec4>(out), Span<uint8>(uncertain)));
    for (const Vec4& texel : out) {
        CHECK(texel.w == render::AmbientOcclusionSetupDepthMax);
    }
}

// Forward+ 계획(UE ComputeAmbientOcclusionPassCount — forward 1 level, GTAO 없음, 30.4절
// RS7c2)이다.
TEST(Renderer_AmbientOcclusionForwardPlan) {
    render::AmbientOcclusionPlan plan;
    REQUIRE(render::PlanAmbientOcclusion(render::PostSettings{}, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), render::RenderPath::ForwardPlus,
                                         plan));
    CHECK(plan.config.levels == 1 && plan.config.shaderQuality == 2);
    CHECK(plan.depthBounds && plan.normalFromDepth);
    CHECK(plan.setup[0].extent.x == 0 && plan.setup[1].extent.x == 0);
    CHECK(plan.scene.extent.x == 1280 && plan.scene.rectMax.y == 720);

    render::PostSettings post;
    post.ambientOcclusionLevels = 3;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                         render::RenderPath::ForwardPlus, plan));
    CHECK(plan.config.levels == 1);
    post.ambientOcclusionLevels = 0;
    CHECK(!render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                        render::RenderPath::ForwardPlus, plan));
    // 셰이더 품질은 Deferred와 같은 식이고 GTAO 요청은 보지 않는다.
    post = Quality(100.0f);
    post.ambientOcclusionMethod = render::AmbientOcclusionMethod::Gtao;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64),
                                         render::RenderPath::ForwardPlus, plan));
    CHECK(plan.config.levels == 1 && plan.config.shaderQuality == 4 && plan.normalFromDepth);
    REQUIRE(render::PlanAmbientOcclusion(Quality(10.0f), IntVec2(64, 64), IntVec2(0, 0),
                                         IntVec2(64, 64), render::RenderPath::ForwardPlus, plan));
    CHECK(plan.config.levels == 1 && plan.config.shaderQuality == 1);
}

// 법선 재구성(UE ReconstructNormalFromDepthBuffer)이다: 기운 평면은 평면 법선(카메라 쪽) 방향,
// 단차 경계는 TakeSmallerAbsDelta가 가운데와 같은 면의 차분을 고른다.
TEST(Renderer_AmbientOcclusionReconstructNormal) {
    SystemAllocator allocator;
    Array<float> depth(allocator);
    const usize texels = static_cast<usize>(SceneSide) * SceneSide;
    REQUIRE(depth.TryResize(texels));
    render::AmbientOcclusionReferenceInputs inputs;
    FillClipToTranslatedWorld(inputs, 1.0);
    inputs.sceneDepth = {depth.Data(), IntVec2(SceneSide, SceneSide), 1};

    // 평면 n·p = c(view 공간, n은 카메라 쪽): 픽셀 광선 r = (ndc.x, ndc.y, 1)에서 z = c ÷ n·r.
    const double length = platform::PlatformMath::Sqrt(0.3 * 0.3 + 0.2 * 0.2 + 1.0);
    const double normal[3] = {0.3 / length, -0.2 / length, -1.0 / length};
    const double offset = -800.0 / length;
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const double ndcX = (x + 0.5) / SceneSide * 2.0 - 1.0;
            const double ndcY = 1.0 - (y + 0.5) / SceneSide * 2.0;
            const double z = offset / (normal[0] * ndcX + normal[1] * ndcY + normal[2]);
            depth[static_cast<usize>(y) * SceneSide + static_cast<usize>(x)] =
                static_cast<float>(NearPlane / z);
        }
    }

    for (const IntVec2 pixel : {IntVec2(3, 4), IntVec2(8, 8), IntVec2(12, 10)}) {
        float reconstructed[3] = {};
        render::ReconstructAmbientOcclusionNormal(inputs, pixel, reconstructed);
        const float size = platform::PlatformMath::Sqrt(reconstructed[0] * reconstructed[0] +
                                                        reconstructed[1] * reconstructed[1] +
                                                        reconstructed[2] * reconstructed[2]);
        REQUIRE(size > 0.0f);
        for (int32 axis = 0; axis < 3; ++axis) {
            CHECK(math::Abs(reconstructed[axis] / size - static_cast<float>(normal[axis])) <=
                  1.0e-4f);
        }
    }

    // view 사각형이 extent 안쪽(min (4, 4), 크기 8)이어도 ndc는 사각형 기준이다(sv − viewRectMin).
    // viewRectMin을 빼먹거나 크기를 extent로 잡으면 위치가 선형으로 어긋나 법선이 기운다.
    constexpr int32 OffsetRectMin = 4;
    constexpr int32 OffsetRectSize = 8;
    inputs.invRenderSize =
        Vec2(1.0f / static_cast<float>(OffsetRectSize), 1.0f / static_cast<float>(OffsetRectSize));
    inputs.viewRectMin = Vec2(static_cast<float>(OffsetRectMin), static_cast<float>(OffsetRectMin));
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            const double ndcX = (x - OffsetRectMin + 0.5) / OffsetRectSize * 2.0 - 1.0;
            const double ndcY = 1.0 - (y - OffsetRectMin + 0.5) / OffsetRectSize * 2.0;
            const double z = offset / (normal[0] * ndcX + normal[1] * ndcY + normal[2]);
            depth[static_cast<usize>(y) * SceneSide + static_cast<usize>(x)] =
                static_cast<float>(NearPlane / z);
        }
    }

    for (const IntVec2 pixel : {IntVec2(5, 6), IntVec2(8, 8), IntVec2(10, 10)}) {
        float reconstructed[3] = {};
        render::ReconstructAmbientOcclusionNormal(inputs, pixel, reconstructed);
        const float size = platform::PlatformMath::Sqrt(reconstructed[0] * reconstructed[0] +
                                                        reconstructed[1] * reconstructed[1] +
                                                        reconstructed[2] * reconstructed[2]);
        REQUIRE(size > 0.0f);
        for (int32 axis = 0; axis < 3; ++axis) {
            CHECK(math::Abs(reconstructed[axis] / size - static_cast<float>(normal[axis])) <=
                  1.0e-4f);
        }
    }

    FillClipToTranslatedWorld(inputs, 1.0);

    // 단차: 왼쪽 절반 깊이 500, 오른쪽 1000(둘 다 카메라를 마주 본다). 경계 양쪽 픽셀은 같은 면
    // 이웃의 차분(0)을 골라 (0, 0, −1)이다.
    for (int32 y = 0; y < SceneSide; ++y) {
        for (int32 x = 0; x < SceneSide; ++x) {
            depth[static_cast<usize>(y) * SceneSide + static_cast<usize>(x)] =
                static_cast<float>(NearPlane / (x < SceneSide / 2 ? 500.0 : 1000.0));
        }
    }

    for (const IntVec2 pixel : {IntVec2(SceneSide / 2 - 1, 5), IntVec2(SceneSide / 2, 5),
                                IntVec2(0, 0), IntVec2(SceneSide - 1, SceneSide - 1)}) {
        float reconstructed[3] = {};
        render::ReconstructAmbientOcclusionNormal(inputs, pixel, reconstructed);
        const float size = platform::PlatformMath::Sqrt(reconstructed[0] * reconstructed[0] +
                                                        reconstructed[1] * reconstructed[1] +
                                                        reconstructed[2] * reconstructed[2]);
        REQUIRE(size > 0.0f);
        CHECK(math::Abs(reconstructed[0] / size) <= 1.0e-5f);
        CHECK(math::Abs(reconstructed[1] / size) <= 1.0e-5f);
        CHECK(math::Abs(reconstructed[2] / size + 1.0f) <= 1.0e-5f);
    }
}

// 고른 깊이 장면(카메라를 마주 본 면)에서 깊이 재구성 법선 final은 GBuffer 법선 (0, 0, −1) final과
// 같다(30.4절 RS7c2 — 두 경로 식의 차이는 법선 출처뿐).
TEST(Renderer_AmbientOcclusionForwardReference) {
    SystemAllocator allocator;
    SyntheticScene scene(allocator);
    REQUIRE(BuildScene(scene, 1000.0f, 950.0f));
    render::PostSettings post;
    const render::AmbientOcclusionViewport viewport = SyntheticViewport();
    for (const uint32 quality : {1u, 2u, 4u}) {
        const auto deferred = render::ComputeAmbientOcclusionPassParameters(
            post, SyntheticView(), quality, viewport, viewport, nullptr, false, true, false);
        const auto forward = render::ComputeAmbientOcclusionPassParameters(
            post, SyntheticView(), quality, viewport, viewport, nullptr, false, true, true);
        CHECK(forward.normalFromDepth && !deferred.normalFromDepth);
        float gbufferResult[SceneSide * SceneSide] = {};
        float depthResult[SceneSide * SceneSide] = {};
        uint8 uncertainA[SceneSide * SceneSide] = {};
        uint8 uncertainB[SceneSide * SceneSide] = {};
        const render::AmbientOcclusionPassImages images{};
        REQUIRE(render::ComputeAmbientOcclusionPassReference(
            scene.inputs, deferred, images, IntVec2(SceneSide, SceneSide),
            Span<float>(gbufferResult), Span<uint8>(uncertainA)));
        // 재구성 법선 경로는 GBuffer A를 읽지 않는다.
        render::AmbientOcclusionReferenceInputs depthOnly = scene.inputs;
        depthOnly.gbufferA = render::AmbientOcclusionImage{};
        REQUIRE(render::ComputeAmbientOcclusionPassReference(
            depthOnly, forward, images, IntVec2(SceneSide, SceneSide), Span<float>(depthResult),
            Span<uint8>(uncertainB)));
        bool occluded = false;
        for (usize texel = 0; texel < static_cast<usize>(SceneSide) * SceneSide; ++texel) {
            CHECK(math::Abs(depthResult[texel] - gbufferResult[texel]) <= 1.0e-5f);
            occluded = occluded || gbufferResult[texel] < 0.95f;
        }

        CHECK(occluded);
    }
}

} // namespace ambient_occlusion_tests_file
