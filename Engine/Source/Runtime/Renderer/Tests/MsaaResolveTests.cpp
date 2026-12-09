#include <Core/Math/MathUtility.h>
#include <Graphics/DeviceCaps.h>
#include <Renderer/MsaaResolve.h>
#include <TestSupport/Test.h>

// RS8a MSAA 표본 수 판정과 resolve CPU 참조 시험이다(Docs/Design/Renderer 31장). 기대값은 손
// 계산이다: 흰색 (1, 1, 1)의 휘도는 0.299 + 0.587 + 0.114 = 1이라 c / (1 + luma) = 0.5다.
using namespace rocks;

namespace msaa_resolve_tests_file {

namespace {

using graphics::PixelFormat;

constexpr double Tolerance = 1.0e-6;

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance * (1.0 + math::Abs(expected));
}

bool NearColor(const LinearColor& actual, double r, double g, double b, double a) noexcept {
    return Near(actual.r, r) && Near(actual.g, g) && Near(actual.b, b) && Near(actual.a, a);
}

// 표본 수 집합 비트다(비트 n = 2^n 표본).
constexpr uint32 Up(uint32 samples) noexcept {
    uint32 mask = 0;
    for (uint32 count = 1; count <= samples; count *= 2) {
        mask |= graphics::SampleCountBit(count);
    }

    return mask;
}

} // namespace

// view 표본 수(31.9절 RS8b2): 머티리얼 pass를 그리는 Forward+ 주 view만 렌더러 수다.
TEST(MsaaResolve_ViewSampleCount) {
    const uint32 counts[] = {1, 2, 4};
    for (const uint32 samples : counts) {
        CHECK(render::RendererViewMsaaSampleCount(samples, false, false, true) == samples);
        // Deferred view, capture face view, 머티리얼 pass 없는 view는 1이다(하나라도 해당하면).
        CHECK(render::RendererViewMsaaSampleCount(samples, true, false, true) == 1);
        CHECK(render::RendererViewMsaaSampleCount(samples, false, true, true) == 1);
        CHECK(render::RendererViewMsaaSampleCount(samples, false, false, false) == 1);
        CHECK(render::RendererViewMsaaSampleCount(samples, true, true, false) == 1);
    }
}

// 표본 수 판정: 형식 교집합의 가장 큰 수, 요청 수를 받지 못한 첫 형식, 표본 빈도 shading 없음.
TEST(MsaaResolve_SampleCountChoice) {
    CHECK(render::IsRendererMsaaSampleCount(1) && render::IsRendererMsaaSampleCount(2) &&
          render::IsRendererMsaaSampleCount(4));
    CHECK(!render::IsRendererMsaaSampleCount(0) && !render::IsRendererMsaaSampleCount(3) &&
          !render::IsRendererMsaaSampleCount(8));

    const render::MsaaFormatSampleCounts formats[] = {{PixelFormat::RGBA16Float, Up(8)},
                                                      {PixelFormat::D32FloatS8Uint, Up(4)},
                                                      {PixelFormat::RG16Float, Up(2)},
                                                      {PixelFormat::RGBA16Float, Up(4)}};
    render::MsaaSampleCountChoice choice = render::ChooseMsaaSampleCount(4, formats, true);
    CHECK(choice.sampleCount == 2);
    CHECK(choice.limitingFormat == PixelFormat::RG16Float);
    CHECK(!choice.sampleRateShadingMissing);

    choice = render::ChooseMsaaSampleCount(2, formats, true);
    CHECK(choice.sampleCount == 2 && choice.limitingFormat == PixelFormat::Unknown);

    choice = render::ChooseMsaaSampleCount(1, formats, false);
    CHECK(choice.sampleCount == 1 && !choice.sampleRateShadingMissing);

    // 표본 빈도 shading이 없으면 형식과 무관하게 1이다.
    choice = render::ChooseMsaaSampleCount(4, formats, false);
    CHECK(choice.sampleCount == 1 && choice.sampleRateShadingMissing &&
          choice.limitingFormat == PixelFormat::Unknown);

    // 렌더러 수가 아니면 1이다.
    CHECK(render::ChooseMsaaSampleCount(3, formats, true).sampleCount == 1);
    CHECK(render::ChooseMsaaSampleCount(8, formats, true).sampleCount == 1);

    // 1표본만 받는 형식이 있으면 1이고 그 형식이 막은 형식이다.
    const render::MsaaFormatSampleCounts single[] = {{PixelFormat::RGBA16Float, Up(4)},
                                                     {PixelFormat::D24UnormS8Uint, Up(1)}};
    choice = render::ChooseMsaaSampleCount(4, single, true);
    CHECK(choice.sampleCount == 1 && choice.limitingFormat == PixelFormat::D24UnormS8Uint);

    // 모두 받으면 요청 수 그대로다.
    const render::MsaaFormatSampleCounts all[] = {{PixelFormat::RGBA16Float, Up(8)},
                                                  {PixelFormat::D32FloatS8Uint, Up(4)}};
    choice = render::ChooseMsaaSampleCount(4, all, true);
    CHECK(choice.sampleCount == 4 && choice.limitingFormat == PixelFormat::Unknown);
}

// 휘도 가중 색 resolve(UE HdrCustomResolve Encode·Decode): 밝은 가장자리는 박스 평균보다
// 어둡고, 같은 표본은 그 값, alpha는 단순 평균이다.
TEST(MsaaResolve_ColorIsLuminanceWeighted) {
    CHECK(Near(render::MsaaResolveLuma(LinearColor(1.0f, 1.0f, 1.0f)), 1.0));
    CHECK(Near(render::MsaaResolveLuma(LinearColor(1.0f, 0.0f, 0.0f)), 0.299));

    // 흰색·투명 검정 2표본: 줄인 값 0.5 × 0.5 = 0.25, 휘도 0.25, 되돌림 0.25 / 0.75 = 1/3.
    const LinearColor edge[] = {LinearColor(1.0f, 1.0f, 1.0f, 1.0f),
                                LinearColor(0.0f, 0.0f, 0.0f, 0.0f)};
    CHECK(NearColor(render::ResolveMsaaColor(edge), 1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0, 0.5));

    // 회색 3과 1: 줄인 값 0.75·0.5, 평균 0.625, 되돌림 0.625 / 0.375 = 5/3.
    const LinearColor bright[] = {LinearColor(3.0f, 3.0f, 3.0f, 1.0f),
                                  LinearColor(1.0f, 1.0f, 1.0f, 1.0f)};
    CHECK(NearColor(render::ResolveMsaaColor(bright), 5.0 / 3.0, 5.0 / 3.0, 5.0 / 3.0, 1.0));

    // 4표본 중 빨강 4 하나: 줄인 r = 4 / 2.196, 1/4을 곱하고 휘도 0.299·r로 되돌린다.
    const LinearColor red[] = {
        LinearColor(4.0f, 0.0f, 0.0f, 1.0f), LinearColor(0.0f, 0.0f, 0.0f, 1.0f),
        LinearColor(0.0f, 0.0f, 0.0f, 1.0f), LinearColor(0.0f, 0.0f, 0.0f, 1.0f)};
    const double reduced = 4.0 / (1.0 + 4.0 * 0.299) * 0.25;
    CHECK(
        NearColor(render::ResolveMsaaColor(red), reduced / (1.0 - 0.299 * reduced), 0.0, 0.0, 1.0));

    // 같은 표본 넷은 그 값이다(float 반올림 안).
    const LinearColor same[] = {
        LinearColor(2.0f, 0.5f, 0.25f, 0.75f), LinearColor(2.0f, 0.5f, 0.25f, 0.75f),
        LinearColor(2.0f, 0.5f, 0.25f, 0.75f), LinearColor(2.0f, 0.5f, 0.25f, 0.75f)};
    CHECK(NearColor(render::ResolveMsaaColor(same), 2.0, 0.5, 0.25, 0.75));

    // 표본 하나는 그 값, 없거나 넷보다 많으면 0이다.
    const LinearColor one[] = {LinearColor(0.5f, 0.25f, 8.0f, 1.0f)};
    CHECK(NearColor(render::ResolveMsaaColor(one), 0.5, 0.25, 8.0, 1.0));
    CHECK(render::ResolveMsaaColor(Span<const LinearColor>()) == LinearColor());
    const LinearColor five[5] = {};
    CHECK(render::ResolveMsaaColor(five) == LinearColor());
}

// 깊이·velocity resolve: 가장 큰 reversed-Z 깊이, 같으면 번호가 작은 표본, velocity는 그 표본.
TEST(MsaaResolve_DepthVelocityTakesTheNearestLowestSample) {
    const float depths[] = {0.2f, 0.5f, 0.5f, 0.1f};
    const render::MsaaVelocity velocities[] = {
        {0.01f, 0.02f}, {0.03f, 0.04f}, {0.05f, 0.06f}, {0.07f, 0.08f}};
    render::MsaaDepthVelocity result = render::ResolveMsaaDepthVelocity(depths, velocities);
    CHECK(result.sample == 1 && result.depth == 0.5f);
    CHECK(result.velocity.x == 0.03f && result.velocity.y == 0.04f);

    // 마지막 표본이 가장 가까우면 그 표본이다.
    const float last[] = {0.2f, 0.25f, 0.3f, 0.9f};
    result = render::ResolveMsaaDepthVelocity(last, velocities);
    CHECK(result.sample == 3 && result.depth == 0.9f && result.velocity.x == 0.07f);

    // 모두 같으면 표본 0이다(clear 깊이 0 — 배경).
    const float cleared[] = {0.0f, 0.0f};
    result = render::ResolveMsaaDepthVelocity(cleared, Span<const render::MsaaVelocity>());
    CHECK(result.sample == 0 && result.depth == 0.0f);
    CHECK(result.velocity.x == 0.0f && result.velocity.y == 0.0f);

    // velocity 수가 다르면 velocity는 0이고 깊이 규칙은 같다.
    const render::MsaaVelocity two[] = {{1.0f, 1.0f}, {2.0f, 2.0f}};
    result = render::ResolveMsaaDepthVelocity(depths, two);
    CHECK(result.sample == 1 && result.velocity.x == 0.0f && result.velocity.y == 0.0f);

    // 없거나 넷보다 많으면 기본값이다.
    result = render::ResolveMsaaDepthVelocity(Span<const float>(), velocities);
    CHECK(result.sample == 0 && result.depth == 0.0f);
    const float five[] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f};
    result = render::ResolveMsaaDepthVelocity(five, Span<const render::MsaaVelocity>());
    CHECK(result.sample == 0 && result.depth == 0.0f);
}

// masked coverage 표(31.10절 RS8c1, UE GetDerivativeCoverageFromMask): 경계 값은 아래 칸, 바로 위는
// 그 칸이다.
TEST(MsaaResolve_MaskedCoverageTable) {
    CHECK(render::MaskedCoverageFromMask(0.0f) == 0);
    CHECK(render::MaskedCoverageFromMask(-1.0f) == 0);
    uint32 below = 0;
    for (uint32 step = 0; step < render::MaskedCoverageStepCount; ++step) {
        const float edge = render::MaskedCoverageThresholds[step];
        CHECK(render::MaskedCoverageFromMask(edge) == below);
        CHECK(render::MaskedCoverageFromMask(edge + 1.0e-4f) == render::MaskedCoverageBits[step]);
        below = render::MaskedCoverageBits[step];
    }

    CHECK(render::MaskedCoverageFromMask(1.0f) == 0xFF);
    CHECK(render::MaskedCoverageFromMask(2.0f) == 0xFF);
}

// 표본 수마다 보이는 bit: 2x {0, 1, 3}, 4x {0, 0x8, 0x9, 0xD, 0xF}, 1x는 clip.
TEST(MsaaResolve_MaskedCoverageVisibleSamples) {
    const struct {
        float adjusted;
        uint32 two;
        uint32 four;
    } rows[] = {{0.005f, 0, 0},  {0.05f, 0, 0x8}, {0.2f, 0, 0x8}, {0.3f, 1, 0x9}, {0.4f, 1, 0x9},
                {0.55f, 1, 0xD}, {0.7f, 1, 0xD},  {0.8f, 3, 0xF}, {0.9f, 3, 0xF}, {1.0f, 3, 0xF}};
    for (const auto& row : rows) {
        CHECK(render::MaskedCoverage(row.adjusted, 0.0f, 2) == row.two);
        CHECK(render::MaskedCoverage(row.adjusted, 0.0f, 4) == row.four);
    }

    // clip으로 고친다: clip 0.5에서 mask 0.75는 고친 값 0.5(경계 — 0x39 칸), 0.76은 0x3D 칸이다.
    CHECK(render::MaskedCoverage(0.75f, 0.5f, 4) == (0x39u & 0xFu));
    CHECK(render::MaskedCoverage(0.76f, 0.5f, 4) == (0x3Du & 0xFu));
    // 1표본은 보통 clip이다(같으면 남는다 — HLSL clip은 음수만 버린다).
    CHECK(render::MaskedCoverage(0.3332f, 0.3333f, 1) == 0);
    CHECK(render::MaskedCoverage(0.3333f, 0.3333f, 1) == 1);
    CHECK(render::MaskedCoverage(0.9f, 0.3333f, 1) == 1);
    // 렌더러 표본 수가 아니면 0이다.
    CHECK(render::MaskedCoverage(0.9f, 0.0f, 3) == 0);
    CHECK(render::MaskedCoverage(0.9f, 0.0f, 8) == 0);
}

} // namespace msaa_resolve_tests_file
