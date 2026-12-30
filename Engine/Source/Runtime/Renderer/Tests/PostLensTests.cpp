#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostLensFlareGpu.h>
#include <Renderer/PostLensGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/TextureReportSet.h>
#include <TestSupport/Test.h>

// 렌즈·필름 효과의 설정 규칙과 tone map 상수 시험이다(Docs/Design/Renderer 51.7절 PP4 — UE
// PostProcessTonemap.cpp·SceneView.cpp).
using namespace rocks;

namespace post_lens_tests_file {

namespace {

bool Near(double actual, double expected, double tolerance = 1.0e-5) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

render::ViewDesc LensView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(960, 540);
    desc.bufferSize = IntVec2(960, 540);
    desc.outputSize = IntVec2(960, 540);
    desc.post.vignetteIntensity = 0.5f;
    desc.post.lens.fringeIntensity = 4.0f;
    desc.post.lens.filmGrainIntensity = 0.5f;
    desc.post.lens.lensFlareIntensity = 0.25f;
    desc.post.lens.sceneColorTint[0] = 0.5f;
    return desc;
}

render::PostSettings Resolved(const render::ViewDesc& desc) noexcept {
    return render::MakeRenderView(desc).Value().post;
}

// 크기만 있는 텍스처다(상수 계산은 handle이 null이 아닌 것만 본다).
render::PostLensTexture TextureOf(IntVec2 size, uint32 mips = 1) noexcept {
    render::PostLensTexture texture;
    texture.texture = render::GraphTexture{1, 1};
    texture.size = size;
    texture.mips = mips;
    return texture;
}

bool Equal(const shader::ShaderFloat4& value, float x, float y, float z, float w) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z) && Near(value.w, w);
}

} // namespace

// 기본 설정은 vignette 말고는 아무 효과도 없다.
TEST(Renderer_PostLensDefaultsAreOff) {
    const render::PostSettings settings;
    CHECK(settings.lens.vignetteType == render::VignetteType::CosineFourthLaw);
    CHECK(settings.lens.lensFlareIntensity == 0.0f && settings.lens.filmGrainIntensity == 0.0f);
    render::PostLensPlan plan;
    plan.viewSize = IntVec2(640, 360);
    plan.hasBloom = true;
    const render::PostLensConstants constants = render::MakePostLensConstants(settings, plan);
    CHECK(Equal(constants.lensTint, 1.0f, 1.0f, 1.0f, 0.0f));
    CHECK(constants.lensFringe.w == 0.0f && constants.lensDirtTint.w == 0.0f);
    CHECK(Equal(constants.lensVignetteShape, 0.0f, 0.0f, 1.0f, 1.0f));
}

// show flag와 품질이 세기를 0으로 만든다. 후처리를 끈 view는 모두 끄고 tint도 1이다.
TEST(Renderer_PostLensResolvesFlagsAndQuality) {
    render::PostSettings post = Resolved(LensView());
    CHECK(post.vignetteIntensity == 0.5f && post.lens.fringeIntensity == 4.0f);
    CHECK(post.lens.filmGrainIntensity == 0.5f && post.lens.lensFlareIntensity == 0.25f);
    CHECK(post.lens.sceneColorTint[0] == 0.5f);

    render::ViewDesc desc = LensView();
    desc.vignette = false;
    desc.sceneColorFringe = false;
    desc.filmGrain = false;
    desc.lensFlares = false;
    post = Resolved(desc);
    CHECK(post.vignetteIntensity == 0.0f && post.lens.fringeIntensity == 0.0f);
    CHECK(post.lens.filmGrainIntensity == 0.0f && post.lens.lensFlareIntensity == 0.0f);
    CHECK(post.lens.sceneColorTint[0] == 0.5f);

    desc = LensView();
    desc.lensSettings.fringeQuality = 0;
    desc.lensSettings.filmGrain = false;
    desc.lensSettings.lensFlareQuality = 0;
    post = Resolved(desc);
    CHECK(post.vignetteIntensity == 0.5f && post.lens.fringeIntensity == 0.0f);
    CHECK(post.lens.filmGrainIntensity == 0.0f && post.lens.lensFlareIntensity == 0.0f);

    desc = LensView();
    desc.lensSettings.fringeMax = 1.5f;
    CHECK(Resolved(desc).lens.fringeIntensity == 1.5f);
    desc.lensSettings.fringeMax = 0.0f;
    CHECK(Resolved(desc).lens.fringeIntensity == 0.0f);
    desc.lensSettings.fringeMax = 9.0f;
    CHECK(Resolved(desc).lens.fringeIntensity == 4.0f);

    desc = LensView();
    desc.viewMode = render::RenderViewMode::Unlit;
    post = Resolved(desc);
    CHECK(post.vignetteIntensity == 0.0f && post.lens.fringeIntensity == 0.0f);
    CHECK(post.lens.filmGrainIntensity == 0.0f && post.lens.lensFlareIntensity == 0.0f);
    CHECK(post.lens.sceneColorTint[0] == 1.0f);
}

// 범위 밖 설정과 유한하지 않은 값은 view를 만들지 못한다.
TEST(Renderer_PostLensRejectsInvalidSettings) {
    CHECK(render::ValidateViewDesc(LensView()) == nullptr);
    void (*const breaks[])(render::ViewDesc&) noexcept = {
        [](render::ViewDesc& d) noexcept { d.lensSettings.fringeQuality = 2; },
        [](render::ViewDesc& d) noexcept { d.lensSettings.fringeMax = -2.0f; },
        [](render::ViewDesc& d) noexcept { d.lensSettings.filmGrainSequenceLength = 0; },
        [](render::ViewDesc& d) noexcept { d.lensSettings.lensFlareQuality = 4; },
        [](render::ViewDesc& d) noexcept { d.lensSettings.distortionLutPercentage = 0.0f; },
        [](render::ViewDesc& d) noexcept {
            d.lensSettings.distortionAffectsScreenPercentage = 1.5f;
        },
        [](render::ViewDesc& d) noexcept { d.lensSettings.paniniDistance = -1.0f; },
        [](render::ViewDesc& d) noexcept { d.lensSettings.paniniVerticalCompression = 11.0f; },
        [](render::ViewDesc& d) noexcept { d.lensSettings.paniniScreenFit = 2.0f; },
        [](render::ViewDesc& d) noexcept {
            d.post.lens.vignetteType = static_cast<render::VignetteType>(3);
        },
        [](render::ViewDesc& d) noexcept { d.post.lens.fringeIntensity = -1.0f; },
        [](render::ViewDesc& d) noexcept { d.post.lens.filmGrainScale[1] = -1.0f; },
        [](render::ViewDesc& d) noexcept { d.post.lens.sceneColorTint[2] = -0.5f; },
        [](render::ViewDesc& d) noexcept { d.post.lens.lensFlareThreshold = nanf(""); },
        [](render::ViewDesc& d) noexcept { d.post.lens.vignetteColor[1] = nanf(""); },
        [](render::ViewDesc& d) noexcept { d.post.lens.lensFlareTints[7].position = nanf(""); }};
    for (const auto& mutate : breaks) {
        render::ViewDesc desc = LensView();
        mutate(desc);
        CHECK(render::ValidateViewDesc(desc) != nullptr);
        CHECK(!render::MakeRenderView(desc));
    }
}

// 색수차 배율은 파장 차이에 비례하고 시작 거리가 늘면 커진다. 아주 약하거나 시작이 화면 끝이면
// 0이다.
TEST(Renderer_PostLensFringeScales) {
    render::PostLensSettings lens;
    CHECK(render::ComputeFringeScales(lens).red == 0.0f);
    lens.fringeIntensity = 0.01f;
    CHECK(render::ComputeFringeScales(lens).red == 0.0f);
    lens.fringeIntensity = 2.0f;
    render::FringeScales scales = render::ComputeFringeScales(lens);
    CHECK(Near(scales.red, 0.02 * 0.007 * 147.0) && Near(scales.green, 0.02 * 0.007 * 84.8));
    lens.fringeStartOffset = 0.5f;
    CHECK(Near(render::ComputeFringeScales(lens).red, 2.0 * scales.red));
    lens.fringeStartOffset = 1.0f;
    CHECK(render::ComputeFringeScales(lens).red == 0.0f);
}

TEST(Renderer_PostLensTintLuminance) {
    render::PostLensSettings lens;
    CHECK(Near(render::SceneColorTintLuminance(lens), 1.0));
    lens.sceneColorTint[0] = 2.0f;
    lens.sceneColorTint[1] = 0.0f;
    lens.sceneColorTint[2] = 0.0f;
    CHECK(Near(render::SceneColorTintLuminance(lens), 2.0 * 0.2126390059));
}

// 화면 픽셀 하나가 덮는 texel 수에 가장 가까운 밉이다.
TEST(Renderer_PostLensNearestMip) {
    const IntVec2 screen(512, 256);
    CHECK(render::NearestScreenMip(IntVec2(512, 256), 10, screen) == 0u);
    CHECK(render::NearestScreenMip(IntVec2(64, 32), 7, screen) == 0u);
    CHECK(render::NearestScreenMip(IntVec2(1024, 256), 10, screen) == 1u);
    CHECK(render::NearestScreenMip(IntVec2(2048, 1024), 10, screen) == 2u);
    CHECK(render::NearestScreenMip(IntVec2(700, 256), 10, screen) == 0u);
    CHECK(render::NearestScreenMip(IntVec2(2048, 1024), 2, screen) == 1u);
    CHECK(render::NearestScreenMip(IntVec2(2048, 1024), 1, screen) == 0u);
    CHECK(render::NearestScreenMip(IntVec2(2048, 1024), 4, IntVec2(0, 0)) == 0u);
}

// 내장 grain은 늘 같고, 평균이 가운데 근처이며 채널마다 다르다. 이웃과 이어져 있다.
TEST(Renderer_PostLensBuiltinGrain) {
    static uint8 first[render::BuiltinFilmGrainBytes];
    static uint8 second[render::BuiltinFilmGrainBytes];
    REQUIRE(render::MakeBuiltinFilmGrain(Span<uint8>(first, sizeof(first))));
    REQUIRE(render::MakeBuiltinFilmGrain(Span<uint8>(second, sizeof(second))));
    CHECK(!render::MakeBuiltinFilmGrain(Span<uint8>(second, sizeof(second) - 1)));
    bool same = true;
    bool channelsDiffer = false;
    double sum[3] = {};
    double variance = 0.0;
    double edge = 0.0;
    constexpr usize Side = static_cast<usize>(render::BuiltinFilmGrainSize);
    for (usize texel = 0; texel < Side * Side; ++texel) {
        for (usize channel = 0; channel < 4; ++channel) {
            same = same && first[texel * 4 + channel] == second[texel * 4 + channel];
        }

        for (usize channel = 0; channel < 3; ++channel) {
            sum[channel] += first[texel * 4 + channel];
        }

        const double offset = first[texel * 4] - 127.5;
        variance += offset * offset;
        channelsDiffer = channelsDiffer || first[texel * 4] != first[texel * 4 + 1];
    }

    for (usize row = 0; row < Side; ++row) {
        const double left = first[row * Side * 4];
        const double right = first[(row * Side + Side - 1) * 4];
        edge += (left - right) * (left - right);
    }

    CHECK(same && channelsDiffer);
    for (const double channel : sum) {
        CHECK(math::Abs(channel / static_cast<double>(Side * Side) - 127.5) < 3.0);
    }

    // 1-2-1 흐리기가 분산을 9/64로 줄이고, 이웃(가장자리 너머 포함)의 차이는 독립일 때(분산 × 2)
    // 보다 작다.
    variance /= static_cast<double>(Side * Side);
    CHECK(variance > 400.0 && variance < 1100.0);
    CHECK(edge / static_cast<double>(Side) < 1.4 * variance);
}

// 원·타원 자리는 화면 비율과 상관없이 모서리가 반지름 √2이고, 텍스처 자리는 긴 변을 채운다.
TEST(Renderer_PostLensVignetteSpace) {
    render::VignetteSpace space =
        render::ComputeVignetteSpace(render::VignetteType::Oval, IntVec2(1920, 1080));
    CHECK(Near(space.scaleX * space.scaleX + space.scaleY * space.scaleY, 2.0));
    CHECK(Near(space.scaleY / space.scaleX, -1080.0 / 1920.0));
    space = render::ComputeVignetteSpace(render::VignetteType::Texture, IntVec2(1920, 1080));
    CHECK(Near(space.scaleX, 1.0) && Near(space.scaleY, -0.5625));
    space = render::ComputeVignetteSpace(render::VignetteType::Texture, IntVec2(500, 1000));
    CHECK(Near(space.scaleX, 0.5) && Near(space.scaleY, -1.0));
}

// 먼지 mask는 bloom이 있을 때만 켜지고, bloom 세기로 나눈 값과 화면에 맞는 밉을 쓴다.
TEST(Renderer_PostLensDirtConstants) {
    render::PostSettings settings;
    settings.bloomIntensity = 0.5f;
    settings.lens.bloomDirtMaskIntensity = 2.0f;
    settings.lens.bloomDirtMaskTint[1] = 1.0f;
    render::PostLensPlan plan;
    plan.viewSize = IntVec2(640, 360);
    plan.hasBloom = true;
    CHECK(render::MakePostLensConstants(settings, plan).lensDirtTint.w == 0.0f);
    plan.bloomDirtMask = TextureOf(IntVec2(1280, 720), 11);
    const render::PostLensConstants constants = render::MakePostLensConstants(settings, plan);
    CHECK(Equal(constants.lensDirtTint, 2.0f, 4.0f, 2.0f, 1.0f));
    CHECK(Equal(constants.lensDirtSize, 640.0f, 360.0f, 1.0f, 0.0f));
    plan.hasBloom = false;
    CHECK(render::MakePostLensConstants(settings, plan).lensDirtTint.w == 0.0f);
    plan.hasBloom = true;
    settings.bloomIntensity = 0.0f;
    CHECK(render::MakePostLensConstants(settings, plan).lensDirtTint.w == 0.0f);
}

// grain UV는 화면 폭 1920에 texel 하나가 픽셀 하나이고, 이동은 순환 길이마다 되풀이된다.
TEST(Renderer_PostLensGrainConstants) {
    render::PostSettings settings;
    settings.lens.filmGrainIntensity = 0.5f;
    settings.lens.filmGrainIntensityShadows = 0.5f;
    settings.lens.filmGrainIntensityHighlights = 2.0f;
    settings.lens.filmGrainScale[1] = 2.0f;
    render::PostLensPlan plan;
    plan.viewSize = IntVec2(640, 360);
    plan.filmGrainSequenceLength = 4;
    plan.frameIndex = 1;
    CHECK(render::MakePostLensConstants(settings, plan).lensTint.w == 0.0f);
    plan.filmGrain = TextureOf(IntVec2(240, 120));
    const render::PostLensConstants constants = render::MakePostLensConstants(settings, plan);
    CHECK(constants.lensTint.w == 1.0f);
    CHECK(Equal(constants.lensGrainIntensity, 0.25f, 0.5f, 1.0f, 0.0f));
    CHECK(Equal(constants.lensGrainRange, 0.09f, 0.5f, 1.0f, 0.0f));
    // Halton₂(2) = 1/4, Halton₃(2) = 2/3이다.
    CHECK(Equal(constants.lensGrainUv, 8.0f, 4.5f, 0.25f, 2.0f / 3.0f));
    CHECK(Equal(constants.lensGrainSize, 240.0f, 120.0f, 28800.0f, 0.0f));
    plan.frameIndex = 5;
    const render::PostLensConstants repeated = render::MakePostLensConstants(settings, plan);
    CHECK(repeated.lensGrainUv.z == constants.lensGrainUv.z &&
          repeated.lensGrainUv.w == constants.lensGrainUv.w);
}

// 세기·크기·tint·bloom·품질 가운데 하나라도 꺼지면 lens flare가 없다.
TEST(Renderer_LensFlareEnabled) {
    render::PostSettings post;
    render::ViewLensSettings settings;
    CHECK(!render::LensFlareEnabled(post, settings));
    post.lens.lensFlareIntensity = 1.0f;
    CHECK(render::LensFlareEnabled(post, settings));
    settings.lensFlareQuality = 0;
    CHECK(!render::LensFlareEnabled(post, settings));
    settings.lensFlareQuality = 1;
    post.lens.lensFlareBokehSize = 0.0f;
    CHECK(!render::LensFlareEnabled(post, settings));
    post.lens.lensFlareBokehSize = 3.0f;
    post.lens.lensFlareTint[0] = 0.001f;
    post.lens.lensFlareTint[1] = 0.001f;
    post.lens.lensFlareTint[2] = 0.001f;
    CHECK(!render::LensFlareEnabled(post, settings));
    post.lens.lensFlareTint[2] = 0.01f;
    CHECK(render::LensFlareEnabled(post, settings));
    post.bloomIntensity = 0.0f;
    CHECK(!render::LensFlareEnabled(post, settings));
    CHECK(render::LensFlareSourceStage(3) == 0u && render::LensFlareSourceStage(2) == 1u);
    CHECK(render::LensFlareSourceStage(1) == 2u);
}

// 내장 보케는 좌우·위아래가 같고, 테두리가 가운데보다 밝고, 모서리는 0이고, 밉마다 평균이 같다.
TEST(Renderer_LensFlareBuiltinBokeh) {
    static uint8 pixels[render::BuiltinBokehBytes];
    REQUIRE(render::MakeBuiltinLensFlareBokeh(Span<uint8>(pixels, sizeof(pixels))));
    CHECK(!render::MakeBuiltinLensFlareBokeh(Span<uint8>(pixels, sizeof(pixels) - 1)));
    constexpr usize Side = static_cast<usize>(render::BuiltinBokehSize);
    const auto at = [](usize x, usize y) noexcept { return pixels[(y * Side + x) * 4]; };
    bool symmetric = true;
    for (usize y = 0; y < Side; ++y) {
        for (usize x = 0; x < Side; ++x) {
            symmetric = symmetric && at(x, y) == at(Side - 1 - x, y) && at(x, y) == at(y, x);
        }
    }

    CHECK(symmetric);
    CHECK(at(0, 0) == 0 && at(Side / 2, Side / 2) > 170 && at(Side / 2, Side / 2) < 190);
    CHECK(at(Side / 2, 3) > at(Side / 2, Side / 2));
    double first = 0.0;
    usize offset = 0;
    uint32 mips = 0;
    for (usize side = Side; side > 0; side /= 2) {
        double sum = 0.0;
        for (usize texel = 0; texel < side * side; ++texel) {
            sum += pixels[offset + texel * 4];
        }

        const double mean = sum / static_cast<double>(side * side);
        first = mips == 0 ? mean : first;
        CHECK(math::Abs(mean - first) < 1.0);
        offset += side * side * 4;
        ++mips;
    }

    CHECK(mips == render::BuiltinBokehMips && offset == render::BuiltinBokehBytes);
}

// 보케 폭은 화면 폭의 비율이고, 색은 넓이로 나눈다. 폭이 한 픽셀보다 작으면 나누지 않는다.
TEST(Renderer_LensFlareBlurConstants) {
    render::PostLensSettings lens;
    lens.lensFlareBokehSize = 4.0f;
    lens.lensFlareThreshold = 2.0f;
    const render::PostLensTexture bokeh = TextureOf(IntVec2(64, 64), 7);
    render::LensFlareBlurConstants constants =
        render::MakeLensFlareBlurConstants(lens, IntVec2(400, 200), bokeh);
    CHECK(constants.flareBlurSize.x == 400 && constants.flareBlurSize.y == 200);
    CHECK(Equal(constants.flareBlurShape, 16.0f, 2.0f, 0.25f / 256.0f, 2.0f));
    constants = render::MakeLensFlareBlurConstants(lens, IntVec2(10, 10), bokeh);
    CHECK(Equal(constants.flareBlurShape, 0.4f, 2.0f, 0.25f, 6.0f));
    CHECK(constants.flareBlurSize.z == 1 && constants.flareBlurSize.w == 10);
}

// 보케가 크면 texel을 칸으로 묶는다. 묶지 않는 폭의 경계, 나누어떨어지지 않는 크기, 0과 음수 폭을
// 본다.
TEST(Renderer_LensFlareCells) {
    CHECK(render::LensFlareCellSize(0.0f) == 1);
    CHECK(render::LensFlareCellSize(-5.0f) == 1);
    CHECK(render::LensFlareCellSize(23.9f) == 1);
    CHECK(render::LensFlareCellSize(24.0f) == 2);
    CHECK(render::LensFlareCellSize(137.6f) == 11);
    CHECK(render::LensFlareCellCount(IntVec2(1720, 720), 1) == IntVec2(1720, 720));
    CHECK(render::LensFlareCellCount(IntVec2(1720, 720), 11) == IntVec2(157, 66));
    CHECK(render::LensFlareCellCount(IntVec2(3, 2), 11) == IntVec2(1, 1));

    render::PostLensSettings lens;
    lens.lensFlareBokehSize = 8.0f;
    const render::PostLensTexture bokeh = TextureOf(IntVec2(64, 64), 7);
    const render::LensFlareBlurConstants constants =
        render::MakeLensFlareBlurConstants(lens, IntVec2(1720, 720), bokeh);
    CHECK(constants.flareBlurSize.z == 11 && constants.flareBlurSize.w == 157);
}

// 화면 전체가 문턱을 넘어도 그리는 픽셀(칸 수 × 보케 넓이)은 입력 넓이의 정해진 배수 안이다.
// 해상도가 커져도 배수가 늘지 않아야 한다(터널을 나오는 프레임이 멈추던 결함, 개정 838).
TEST(Renderer_LensFlareFillIsBounded) {
    constexpr IntVec2 Sizes[] = {IntVec2(320, 180),  IntVec2(640, 360),   IntVec2(960, 540),
                                 IntVec2(1720, 720), IntVec2(1920, 1080), IntVec2(3840, 2160)};
    for (const IntVec2 size : Sizes) {
        for (float percent = 1.0f; percent <= 32.0f; percent += 1.0f) {
            const double width = percent * 0.01 * size.x;
            const IntVec2 cells = render::LensFlareCellCount(
                size, render::LensFlareCellSize(static_cast<float>(width)));
            const double fill = static_cast<double>(cells.x) * cells.y * width * width;
            const double area = static_cast<double>(size.x) * size.y;
            // 묶기 직전(폭 24)이 24² = 576배로 가장 크다. 끝 칸의 몫으로 조금 더 준다.
            CHECK(fill <= area * 640.0);
        }
    }
}

// 상의 크기는 자리 0.5에서 0이고 양쪽으로 커진다. 0.5보다 작으면 뒤집히고, 0.5면 그리지 않는다.
TEST(Renderer_LensFlareCompositeConstants) {
    render::PostLensSettings lens;
    lens.lensFlareIntensity = 2.0f;
    lens.lensFlareTint[1] = 0.5f;
    lens.lensFlareTints[0] = render::LensFlareTint{{1.0f, 0.5f, 0.25f}, 1.0f};
    lens.lensFlareTints[1] = render::LensFlareTint{{2.0f, 0.0f, 1.0f}, 0.0f};
    lens.lensFlareTints[2] = render::LensFlareTint{{1.0f, 1.0f, 1.0f}, 0.5f};
    const render::LensFlareCompositeConstants constants =
        render::MakeLensFlareCompositeConstants(lens, 0.5f, IntVec2(320, 180), true);
    CHECK(constants.flareCompositeSize.x == 320 && constants.flareCompositeSize.y == 180);
    CHECK(constants.flareCompositeSize.z == 1);
    CHECK(Equal(constants.flareColor, 0.25f, 0.125f, 0.25f, 0.0f));
    CHECK(Near(constants.flareInverseScales0.x, 1.0 / 7.0));
    CHECK(Near(constants.flareInverseScales0.y, -1.0 / 7.0));
    // half의 1.0은 0x3C00, 0.5는 0x3800, 0.25는 0x3400, 2.0은 0x4000이다.
    CHECK(constants.flareTintsRg0.x == 0x38003C00u && constants.flareTintsRg0.y == 0x00004000u);
    CHECK(constants.flareTintsB.x == 0x3C003400u);
    CHECK(constants.flareTintsRg0.z == 0u && (constants.flareTintsB.y & 0xFFFFu) == 0u);
    CHECK(render::MakeLensFlareCompositeConstants(lens, 0.5f, IntVec2(320, 180), false)
              .flareCompositeSize.z == 0);
}

// 두 view가 서로 다른 못 쓰는 텍스처를 번갈아 써도 텍스처마다 한 번만 알린다.
TEST(Renderer_TextureReportSetReportsOnce) {
    const auto texture = [](uint32 index) noexcept {
        render::RenderTextureRef ref;
        ref.slot = SlotHandle{index, 1};
        return ref;
    };
    render::TextureReportSet reports;
    CHECK(!reports.Report(render::RenderTextureRef{}));
    CHECK(reports.Report(texture(1)));
    CHECK(reports.Report(texture(2)));
    CHECK(!reports.Report(texture(1)));
    CHECK(!reports.Report(texture(2)));
    // 다시 쓸 수 있게 됐다가 또 못 쓰면 새로 알린다.
    reports.Forget(texture(1));
    CHECK(!reports.Contains(texture(1)));
    CHECK(reports.Report(texture(1)));
    // 자리를 넘으면 가장 오래된 것부터 잊는다.
    for (uint32 index = 0; index < render::TextureReportSet::Capacity; ++index) {
        CHECK(reports.Report(texture(100 + index)));
    }

    CHECK(!reports.Contains(texture(2)));
}

} // namespace post_lens_tests_file
