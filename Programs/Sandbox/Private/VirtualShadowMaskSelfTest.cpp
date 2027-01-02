#include "VirtualShadowMaskSelfTest.h"

#include "SandboxShaders.h"
#include "VirtualShadowLocalMaskExpectation.h"
#include "VirtualShadowLocalMaskScene.h"
#include "VirtualShadowMaskBench.h"
#include "VirtualShadowMaskExpectation.h"
#include "VirtualShadowMaskScene.h"
#include "VirtualShadowVisualizeSelfTest.h"

#include <Core/Containers/Array.h>
#include <Renderer/PolyteGpu.h>
#include <stdio.h>

namespace rocks::virtual_shadow_mask_self_test {

using ::sandbox::VirtualShadowLocalMaskExpectation;
using ::sandbox::VirtualShadowLocalMaskScene;
using ::sandbox::VirtualShadowMaskBench;
using ::sandbox::VirtualShadowMaskExpectation;
using ::sandbox::VirtualShadowMaskScene;
using ::sandbox::VirtualShadowMaskWorld;

constexpr uint32 Rounds = 20;
constexpr uint32 LocalRounds = 16;
constexpr uint32 LightCount = VirtualShadowMaskScene::LightCount;
// 마스크의 층 차례다. 광원 번호와 다르다.
constexpr uint32 LayerLights[LightCount] = {1, 0};
// 그림 하나와 모든 그림에서 기대와 달라도 되는 화소의 비율이다. CPU에서 float의 반올림만큼 흔들면
// 0.0015와 0.0002이고, 난수나 표본 수, 광원의 크기를 틀리면 모든 그림에서 0.007을 넘는다.
constexpr double ImageShare = 0.01;
constexpr double TotalShare = 0.003;
// 그림의 평균이 달라도 되는 폭이다. 반올림으로 갈리는 화소는 두 답 사이면 맞으므로 거의 남지
// 않는다. 3070 Ti에서 가장 큰 값이 0.001이다.
constexpr double MeanLimit = 0.01;
// 그렇게 봐주는 화소의 비율과, 봐주지 않은 평균의 한도다. 화면 광선의 길이가 0인 판에서는 광선이
// 표면의 경계에서 바로 시작해 거의 모든 화소가 갈리므로 재지 않는다. 나머지 판에서는 0.27과
// 0.0045까지 나온다.
constexpr double AmbiguousShare = 0.4;
constexpr double RawMeanLimit = 0.01;
// 지역 광원의 한도다. CPU에서 float의 반올림만큼 흔들면 다른 값이 없다. 표본 수를 틀리면 모든
// 판에서 0.0044, 광선 수는 0.015, 난수는 0.044이고, 자리를 하나 밀면 0.42다. 화면의 깊이를 따라가지
// 않으면 평균이 0.021 다르다.
constexpr double LocalImageShare = 0.005;
constexpr double LocalTotalShare = 0.0015;
constexpr double LocalMeanLimit = 0.012;

// 판마다의 광선 수와 화면 광선의 길이다. 광선 하나는 일찍 끝낼 수 없다.
render::VirtualShadowRayCounts CountsOf(uint32 round) noexcept {
    return round % 4 == 1 ? render::VirtualShadowRayCounts{1, 5} : render::VirtualShadowRayCounts{};
}

double ScreenRayLengthOf(uint32 round) noexcept {
    return round % 7 == 3 ? 0.0 : 0.015;
}

// 방향광의 마스크를 본다.
class DirectionalTest {
public:
    DirectionalTest(VirtualShadowMaskBench& bench, Allocator& allocator) noexcept
        : bench_(bench), scene_(allocator), expected_(allocator, scene_), values_(allocator) {
    }

    void RunRound(uint32 round) noexcept;
    void Close() noexcept;

private:
    // lights는 층의 차례다.
    void Compare(VirtualShadowMaskExpectation::Settings settings,
                 Span<const render::VirtualShadowMaskLight> lights) noexcept;

    VirtualShadowMaskBench& bench_;
    VirtualShadowMaskScene scene_;
    VirtualShadowMaskExpectation expected_;
    // 층마다 ViewPixels개다.
    Array<float> values_;
    // 모든 판의 합이다. 시험이 빈 채로 통과하지 않게 한다.
    uint32 pixels_ = 0;
    uint32 different_ = 0;
    uint32 partial_ = 0;
};

void DirectionalTest::RunRound(uint32 round) noexcept {
    if (!bench_.Check(scene_.Build(round), "the scene is built")) {
        return;
    }

    VirtualShadowMaskExpectation::Settings settings;
    settings.counts = CountsOf(round);
    // 배율은 광원마다 다르다.
    const render::VirtualShadowMaskLight lights[LightCount] = {
        {LayerLights[0], round % 4 == 2 ? 1.5f : 1.0f},
        {LayerLights[1], round % 4 == 1 ? 1.5f : 1.0f}};
    settings.screenRayLength = ScreenRayLengthOf(round);
    settings.noiseFrame = round * 3;
    VirtualShadowMaskBench::Frame frame;
    frame.world = &scene_.World();
    frame.pages = &scene_.Pages();
    frame.lightData = scene_.LightData();
    frame.directionalCount = LightCount;
    frame.directionalLights = lights;
    frame.counts = settings.counts;
    frame.screenRayLength = settings.screenRayLength;
    frame.noiseFrame = settings.noiseFrame;
    if (bench_.Run(frame) && bench_.ReadDirectional(LightCount, values_)) {
        Compare(settings, lights);
    }
}

void DirectionalTest::Compare(VirtualShadowMaskExpectation::Settings settings,
                              Span<const render::VirtualShadowMaskLight> lights) noexcept {
    constexpr usize ViewPixels = VirtualShadowMaskWorld::ViewPixels;
    for (uint32 layer = 0; layer < LightCount; ++layer) {
        settings.sourceAngleScale = lights[layer].sourceAngleScale;
        if (!bench_.Check(expected_.Compute(lights[layer].light, layer, settings),
                          "the expected mask allocates")) {
            return;
        }

        const VirtualShadowMaskExpectation::Difference difference =
            expected_.Compare(values_.View().Slice(layer * ViewPixels, ViewPixels));
        pixels_ += difference.pixels;
        different_ += difference.different;
        partial_ += difference.partial;
        const bool same = difference.unreceived == 0 &&
                          difference.different <= difference.pixels * ImageShare &&
                          difference.meanDifference <= MeanLimit;
        const bool exact = settings.screenRayLength == 0.0 ||
                           (difference.ambiguous <= difference.pixels * AmbiguousShare &&
                            difference.rawMeanDifference <= RawMeanLimit);
        printf(
            "    layer %u: mean %.4f, %.4f against the exact values, %u of %u pixels ambiguous\n",
            layer, difference.meanDifference, difference.rawMeanDifference, difference.ambiguous,
            difference.pixels);
        if (!same) {
            printf("    layer %u: %u of %u pixels differ (%u unlit), mean %.4f, worst (%d, %d) is "
                   "%.4f instead of %.4f\n",
                   layer, difference.different, difference.pixels, difference.unreceived,
                   difference.meanDifference, difference.worst.x, difference.worst.y,
                   difference.worstActual, difference.worstExpected);
        }

        (void)bench_.Check(same, "the mask matches the traced rays");
        (void)bench_.Check(exact, "few pixels of the mask depend on rounding");
    }
}

void DirectionalTest::Close() noexcept {
    (void)bench_.Check(pixels_ > Rounds * 1000 && partial_ > Rounds * 50,
                       "the scenes have enough soft shadows");
    (void)bench_.Check(different_ <= pixels_ * TotalShare, "the masks match in all rounds");
    printf("    directional: %u of %u pixels differ, %u are partly shadowed\n", different_, pixels_,
           partial_);
}

// 지역 광원의 마스크를 본다.
class LocalTest {
public:
    using Packed = VirtualShadowLocalMaskExpectation::Packed;

    LocalTest(VirtualShadowMaskBench& bench, Allocator& allocator) noexcept
        : bench_(bench), scene_(allocator), expected_(allocator, scene_), channels_(allocator),
          texels_(allocator) {
    }

    void RunRound(uint32 round) noexcept;
    void Close() noexcept;

private:
    void Compare(const VirtualShadowLocalMaskExpectation::Settings& settings) noexcept;

    VirtualShadowMaskBench& bench_;
    VirtualShadowLocalMaskScene scene_;
    VirtualShadowLocalMaskExpectation expected_;
    Array<uint16> channels_;
    Array<Packed> texels_;
    uint32 values_ = 0;
    uint32 different_ = 0;
    uint32 partial_ = 0;
    uint32 crowded_ = 0;
};

void LocalTest::RunRound(uint32 round) noexcept {
    if (!bench_.Check(scene_.Build(round), "the local scene is built")) {
        return;
    }

    VirtualShadowLocalMaskExpectation::Settings settings;
    settings.counts = CountsOf(round);
    settings.screenRayLength = ScreenRayLengthOf(round);
    settings.noiseFrame = round * 3;
    VirtualShadowMaskBench::Frame frame;
    frame.world = &scene_.World();
    frame.pages = &scene_.Pages();
    frame.lightData = scene_.LightData();
    frame.directionalCount = VirtualShadowLocalMaskScene::DirectionalCount;
    frame.localCount = VirtualShadowLocalMaskScene::LocalCount;
    frame.layout = &scene_.Layout();
    frame.grid = scene_.Grid();
    frame.counts = settings.counts;
    frame.screenRayLength = settings.screenRayLength;
    frame.noiseFrame = settings.noiseFrame;
    if (bench_.Run(frame) && bench_.ReadLocal(channels_)) {
        Compare(settings);
    }
}

void LocalTest::Compare(const VirtualShadowLocalMaskExpectation::Settings& settings) noexcept {
    if (!bench_.Check(texels_.TryResize(VirtualShadowMaskWorld::ViewPixels).IsOk() &&
                          expected_.Compute(settings),
                      "the expected local mask allocates")) {
        return;
    }

    for (usize index = 0; index < channels_.Size(); ++index) {
        texels_[index / 4].channels[index % 4] = channels_[index];
    }

    const VirtualShadowLocalMaskExpectation::Difference difference =
        expected_.Compare(texels_.View());
    values_ += difference.values;
    different_ += difference.different;
    partial_ += difference.partial;
    crowded_ += difference.crowded;
    const bool same = difference.unreceived == 0 &&
                      difference.different <= difference.values * LocalImageShare &&
                      difference.meanDifference <= LocalMeanLimit;
    if (!same) {
        printf("    local: %u of %u values differ (%u unlit), mean %.4f, pixel (%d, %d) slot %u is "
               "%u instead of %u\n",
               difference.different, difference.values, difference.unreceived,
               difference.meanDifference, difference.pixel.x, difference.pixel.y, difference.slot,
               difference.actual, difference.expected);
    }

    (void)bench_.Check(same, "the local mask matches the traced rays");
}

void LocalTest::Close() noexcept {
    (void)bench_.Check(values_ > LocalRounds * 4000 && partial_ > LocalRounds * 100 &&
                           crowded_ > LocalRounds * 50,
                       "the scenes have enough soft shadows and crowded pixels");
    (void)bench_.Check(different_ <= values_ * LocalTotalShare,
                       "the local masks match in all rounds");
    printf("    local: %u of %u values differ, %u are partly shadowed, %u pixels are crowded\n",
           different_, values_, partial_, crowded_);
}

// 판들을 돌린다. 판의 번호는 1부터다.
template <typename Test>
void RunRounds(VirtualShadowMaskBench& bench, Allocator& allocator, uint32 rounds) noexcept {
    Test test(bench, allocator);
    for (uint32 round = 1; round <= rounds; ++round) {
        bench.BeginRound(round);
        test.RunRound(round);
        bench.EndRound();
    }

    test.Close();
}

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s virtual shadow mask: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = ::sandbox::shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s virtual shadow mask: the engine shader set is not ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    VirtualShadowMaskBench bench(name, device, allocator, *set);
    if (bench.Open()) {
        RunRounds<DirectionalTest>(bench, allocator, Rounds);
        RunRounds<LocalTest>(bench, allocator, LocalRounds);
        ::sandbox::RunVirtualShadowVisualizeRounds(bench, allocator);
        bench.Close();
    }

    (void)bench.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return bench.Failures();
}

} // namespace rocks::virtual_shadow_mask_self_test

namespace sandbox {

rocks::uint32 RunVirtualShadowMaskChecks(const char* name, rocks::graphics::Device& device,
                                         rocks::Allocator& allocator) noexcept {
    return rocks::virtual_shadow_mask_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
