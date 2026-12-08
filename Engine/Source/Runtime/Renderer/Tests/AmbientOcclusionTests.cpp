#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/AmbientOcclusion.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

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

    return true;
}

render::AmbientOcclusionPassParameters FinalParameters(const render::PostSettings& post,
                                                       bool depthBounds) noexcept {
    render::AmbientOcclusionViewInputs view;
    view.renderSize = IntVec2(SceneSide, SceneSide);
    view.unscaledSize = IntVec2(SceneSide, SceneSide);
    view.invTanHalfFov = 1.0;
    view.viewToClip = ReversedPerspective(1.0);
    view.hzbSize = IntVec2(8, 8);
    render::AmbientOcclusionViewport scene;
    scene.extent = IntVec2(SceneSide, SceneSide);
    scene.rectMax = IntVec2(SceneSide, SceneSide);
    const render::AmbientOcclusionConfig config = render::ComputeAmbientOcclusionConfig(post);
    return render::ComputeAmbientOcclusionPassParameters(post, view, config.shaderQuality, scene,
                                                         scene, nullptr, false, depthBounds);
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
    CHECK(
        !render::PlanAmbientOcclusion(post, IntVec2(64, 64), IntVec2(0, 0), IntVec2(64, 64), plan));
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
                                         IntVec2(1280, 720), plan));
    CHECK(plan.config.levels == 2 && !plan.depthBounds);
    CHECK(plan.setup[0].extent.x == 640 && plan.setup[0].extent.y == 360);
    CHECK(plan.setup[1].extent.x == 0);
    render::PostSettings post;
    post.ambientOcclusionLevels = 3;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), plan));
    CHECK(plan.setup[1].extent.x == 320 && plan.setup[1].extent.y == 180);
    post.ambientOcclusionLevels = 1;
    REQUIRE(render::PlanAmbientOcclusion(post, IntVec2(1280, 720), IntVec2(0, 0),
                                         IntVec2(1280, 720), plan));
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
                                                                    nullptr, true, false);
    CHECK(Near(step.scaleToFullRes, 2.0f));
    CHECK(Near(step.radius, 0.5f * 1.7f / 4.0f, 1.0e-5f));
    CHECK(Near(step.uvToRandom.x, 10.0f) && Near(step.uvToRandom.y, 360.0f / 64.0f));
    CHECK(Near(step.lerpFactor, 0.0f) && !step.upsample && step.setupAsInput);
    CHECK(step.rectSize.x == 640 && step.rectSize.y == 360);

    // final: 반경 0.125, bias 3 ÷ 1000, fade (1/5000, −0.6), 비율은 unscaled(1600 ÷ 900).
    const auto final = render::ComputeAmbientOcclusionPassParameters(post, view, 2, scene, scene,
                                                                     &half, false, false);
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
                                                                       nullptr, true, false);
    CHECK(Near(oddStep.scaleToFullRes, 1.0f) && Near(oddStep.radius, 0.125f));

    // 월드 공간 반경: ÷ 400 없음, 반경 200 × 1.7 ÷ 4.
    post.ambientOcclusionRadiusInWorldSpace = true;
    const auto world = render::ComputeAmbientOcclusionPassParameters(post, view, 2, half, scene,
                                                                     nullptr, true, false);
    CHECK(Near(world.radius, 85.0f, 1.0e-5f) && Near(world.scaleRadiusInWorldSpace, 1.0f));

    // setup: ThresholdInverse = 0.01 × 640 ÷ 1280, 끝 UV = (1280 − 0.5) ÷ 1280.
    const auto setup = render::ComputeAmbientOcclusionSetupParameters(post, scene, half, scene);
    CHECK(Near(setup.thresholdInverse, 0.005f) && Near(setup.inputExtentInverse.x, 1.0f / 1280.0f));
    CHECK(Near(setup.bufferUvMax.x, 1279.5f / 1280.0f) &&
          Near(setup.bufferUvMax.y, 719.5f / 720.0f));
    CHECK(setup.outputRectSize.x == 640 && setup.inputRectSize.x == 1280);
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
}

} // namespace ambient_occlusion_tests_file
