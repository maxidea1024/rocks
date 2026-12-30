#include "FrameGenerationScreenTest.h"

#include "CookedSelfTestShaders.h"
#include "EngineHostChild.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace FrameGenerationScreenTest_cpp {

namespace {

// 장면이 준비된 뒤 찍을 때까지의 프레임 수다. 앞 프레임은 이보다 하나 적다.
constexpr uint32 SettleFrames = 58;
constexpr uint32 FrameLimit = 3600;
// 켠 창은 장면과 UI를 층에 그린 뒤 합친다. 부호화한 값을 한 번 더 반올림하므로 1까지 다를 수 있다.
constexpr int32 SameTolerance = 1;
constexpr double SameMaxRatio = 0.0001;
// 멈춘 장면의 생성 프레임은 그린 프레임과 같은 그림이다(월드 화면 시험의 backend 비교와 같은 기준).
constexpr int32 StillTolerance = 8;
constexpr double StillMaxRatio = 0.02;

constexpr const char* TurnOn = "--set=render.frame_generation=1";
constexpr const char* TurnOff = "--set=render.frame_generation=0";
// 표시 색의 dither는 자리와 프레임마다 다르다. 8 bit로 반올림하면 보이지 않을 만큼 줄인다.
constexpr const char* NoDither = "--set=render.post_processing.quantization_dither_bits=16";

enum ShotIndex : usize {
    StillOff,
    StillOn,
    StillValidated,
    ResizedOff,
    ResizedOn,
    TurningBefore,
    TurningOff,
    TurningOn,
    ShotCount
};

struct Shot {
    const char* name;
    bool generates = false;
    bool turns = false;
    bool resizes = false;
    bool validates = false;
    // 앞 그린 프레임을 찍는다.
    bool isBefore = false;
};

constexpr Shot Shots[ShotCount] = {
    {.name = "still-off"},
    {.name = "still-on", .generates = true},
    {.name = "still-validated", .generates = true, .validates = true},
    {.name = "resized-off", .resizes = true},
    {.name = "resized-on", .generates = true, .resizes = true},
    {.name = "turning-before", .turns = true, .isBefore = true},
    {.name = "turning-off", .turns = true},
    {.name = "turning-on", .generates = true, .turns = true}};

struct Difference {
    // 어느 채널이든 허용보다 크게 다른 픽셀의 비율이다.
    double ratio = 1.0;
    // 채널 차이의 평균이다.
    double mean = 255.0;
};

Difference Compare(const raster::RasterImage& left, const raster::RasterImage& right,
                   int32 tolerance) noexcept {
    Difference result;
    if (left.width != right.width || left.height != right.height || left.width == 0) {
        return result;
    }

    const usize pixels = usize{left.width} * left.height;
    usize different = 0;
    uint64 sum = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        int32 worst = 0;
        for (usize channel = 0; channel < 3; ++channel) {
            const int32 difference =
                math::Abs(static_cast<int32>(left.pixels[pixel * 4 + channel]) -
                          static_cast<int32>(right.pixels[pixel * 4 + channel]));
            worst = math::Max(worst, difference);
            sum += static_cast<uint64>(difference);
        }

        different += worst > tolerance ? 1u : 0u;
    }

    result.ratio = static_cast<double>(different) / static_cast<double>(pixels);
    result.mean = static_cast<double>(sum) / static_cast<double>(pixels * 3);
    return result;
}

bool Report(bool passed, const char* what, double value) noexcept {
    printf("  [%s] engine host: frame generation %s (%.5f)\n", passed ? "PASS" : "FAIL", what,
           value);
    return passed;
}

class ScreenCheck {
public:
    ScreenCheck(Allocator& allocator, StringView root) noexcept
        : allocator_(allocator), root_(root), rendered_(allocator), generated_(allocator) {
    }

    uint32 Run() noexcept {
        for (usize index = 0; index < ShotCount; ++index) {
            if (!rendered_.TryEmplaceBack(allocator_) || !generated_.TryEmplaceBack(allocator_)) {
                return 1;
            }
        }

        bool passed = true;
        for (usize index = 0; index < ShotCount; ++index) {
            passed = RunShot(index) && passed;
            if (isUnsupported_) {
                printf("  [NOT RUN] engine host: frame generation (the device does not support "
                       "it)\n");
                return 2;
            }
        }

        // 그림이 없으면 비교가 크기에서 실패하므로 실행이 실패한 까닭만 남긴다.
        return passed && CheckImages() ? 0u : 1u;
    }

private:
    bool CheckImages() const noexcept {
        bool passed = true;
        const auto same = [&](usize on, usize off, const char* what) noexcept {
            const double ratio =
                Compare(rendered_[on].image, rendered_[off].image, SameTolerance).ratio;
            passed = Report(ratio <= SameMaxRatio, what, ratio) && passed;
        };
        same(StillOn, StillOff, "keeps the rendered frame of a still view");
        same(StillValidated, StillOff, "keeps the rendered frame under graphics validation");
        same(ResizedOn, ResizedOff, "keeps the rendered frame after a resize");
        same(TurningOn, TurningOff, "keeps the rendered frame of a turning view");
        for (const usize index : {StillOn, StillValidated, ResizedOn}) {
            const double ratio =
                Compare(generated_[index].image, rendered_[index].image, StillTolerance).ratio;
            passed = Report(ratio <= StillMaxRatio, "generates the same picture of a still view",
                            ratio) &&
                     passed;
        }

        // 도는 카메라의 생성 프레임은 앞뒤 어느 그린 프레임과도 두 프레임의 차이보다 가깝다. 한쪽의
        // 복사본이면 다른 쪽과의 차이가 두 프레임의 차이와 같다.
        const raster::RasterImage& before = rendered_[TurningBefore].image;
        const raster::RasterImage& after = rendered_[TurningOn].image;
        const raster::RasterImage& between = generated_[TurningOn].image;
        const double step = Compare(before, after, SameTolerance).mean;
        const double toBefore = Compare(between, before, SameTolerance).mean;
        const double toAfter = Compare(between, after, SameTolerance).mean;
        printf("    turning view: mean difference %.4f between rendered frames, %.4f and %.4f to "
               "the generated one\n",
               step, toBefore, toAfter);
        passed = Report(step > 0.0 && toBefore > 0.0 && toAfter > 0.0 && toBefore < step &&
                            toAfter < step,
                        "generates a picture between two rendered frames",
                        step > 0.0 ? math::Max(toBefore, toAfter) / step : 0.0) &&
                 passed;
        return passed;
    }

    bool RunShot(usize index) noexcept {
        const Shot& shot = Shots[index];
        StringBuilder<> cooked(allocator_);
        StringBuilder<> image(allocator_);
        StringBuilder<> between(allocator_);
        StringBuilder<> frames(allocator_);
        StringBuilder<> limit(allocator_);
        if (!cooked.TryAppendFormat("--set=asset.cooked_root={}", root_) ||
            !image.TryAppendFormat("{}/../../FrameGeneration-{}.png", root_,
                                   StringView(shot.name)) ||
            !between.TryAppendFormat("{}/../../FrameGeneration-{}-generated.png", root_,
                                     StringView(shot.name)) ||
            !frames.TryAppendFormat("{}", shot.isBefore ? SettleFrames - 1 : SettleFrames) ||
            !limit.TryAppendFormat("{}", FrameLimit)) {
            return false;
        }

        platform::ProcessArgument arguments[MaxChildArguments] = {};
        usize count = 0;
        const auto add = [&](StringView text) noexcept {
            arguments[count++] = {text.Data(), text.ByteCount()};
        };
        for (const StringView text :
             {StringView("--engine"), StringView("--window"), StringView("--fixed-frame-delta"),
              StringView("--no-splash"), StringView("--ignore-input"),
              StringView("--graphics=d3d12"), cooked.View(), StringView("--frames"), limit.View(),
              StringView("--capture"), image.View(), StringView("--capture-after-scene-ready"),
              frames.View(), StringView(NoDither), StringView(shot.generates ? TurnOn : TurnOff)}) {
            add(text);
        }

        if (shot.generates) {
            add("--capture-generated");
            add(between.View());
        }

        if (shot.turns) {
            add("--camera-path");
            add("rotate");
        }

        if (shot.resizes) {
            add("--resize-at-frame");
            add("1");
        }

        if (shot.validates) {
            add("--graphics-validation");
        }

        // 앞 실행이 남긴 파일을 이번 결과로 읽지 않는다.
        (void)platform::PhysicalFileSystem().Delete(image.CString(), image.ByteCount());
        (void)platform::PhysicalFileSystem().Delete(between.CString(), between.ByteCount());
        static char errorText[SelfTestOutputBytes];
        const ChildRun child = RunChild(Span<const platform::ProcessArgument>(arguments, count),
                                        errorText, sizeof(errorText));
        const auto logged = [&](const char* text) noexcept {
            return child.stderrText.Contains(StringView(text), StringComparison::CaseSensitive);
        };
        isUnsupported_ =
            shot.generates && (logged("Frame generation is not available: NoPresentQueue") ||
                               logged("Frame generation is not available: UnsupportedDevice"));
        if (isUnsupported_) {
            return false;
        }

        const bool ran = child.exited && child.code == 0 && !child.isTruncated &&
                         !logged("[Error]") && !logged("[Fatal]") &&
                         !logged("[Warning][Graphics.D3D12.Validation]") &&
                         !logged("Frame generation") && !logged("cannot use paced presentation");
        if (!ran) {
            printf("  [FAIL] engine host: frame generation %s: the run (exit %u%s)\n%.*s\n",
                   shot.name, child.code, child.isTruncated ? ", log truncated" : "",
                   static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
            return false;
        }

        if (!LoadPng(allocator_, image.CString(), rendered_[index]) ||
            (shot.generates && !LoadPng(allocator_, between.CString(), generated_[index]))) {
            printf("  [FAIL] engine host: frame generation %s: a capture is missing\n", shot.name);
            return false;
        }

        return true;
    }

    Allocator& allocator_;
    StringView root_;
    bool isUnsupported_ = false;
    Array<raster::DecodeResult> rendered_;
    Array<raster::DecodeResult> generated_;
};

} // namespace

} // namespace FrameGenerationScreenTest_cpp

uint32 CheckFrameGenerationScreen() noexcept {
    using namespace FrameGenerationScreenTest_cpp;
    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: frame generation (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    return ScreenCheck(allocator, root.View()).Run();
}

} // namespace sandbox
