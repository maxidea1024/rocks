#include "TextureStreamingScreenTest.h"

#include "CookedSelfTestShaders.h"
#include "EngineHostChild.h"
#include "ScreenHost.h"
#include "TextureStreamingPanels.h"
#include "TextureStreamingReport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace TextureStreamingScreenTest_cpp {

namespace {

// 판의 자리를 정한 화면 크기다. 수평 화각은 90도다(make_streaming.py).
constexpr int32 ScreenWidth = 1280;
constexpr int32 ScreenHeight = 720;
// 바뀌는 동안을 찍는 작은 화면이다. 모든 프레임을 압축하지 않고 쓴다.
constexpr int32 VideoWidth = 320;
constexpr int32 VideoHeight = 180;
// 장면이 준비된 뒤 찍을 때까지의 프레임 수다. TSR은 더 쌓여야 한다.
constexpr uint32 SettleFrames = 8;
constexpr uint32 TemporalSettleFrames = 90;
constexpr uint32 FrameLimit = 3600;
// 엔진이 늘 상주시키는 mip 수다(3.1절).
constexpr uint64 TailMips = 7;
// `boost` 2의 "충분함"에서 낮추는 mip 수와, 바뀌는 동안을 찍을 때 내렸다 올리는 mip 수다.
constexpr uint64 LoweredBias = 2;
constexpr uint32 VideoLoweredMips = 3;
// 같은 그림의 채널 차이다. 바이트로 반올림할 때 갈리는 만큼만 봐준다.
constexpr int32 SameTolerance = 1;
// BC7 판의 색을 압축하지 않은 판의 색과 견줄 때다. 한 가지 색인 블록의 오차(1–2)에 여유를 둔다.
constexpr int32 CompressedTolerance = 4;
constexpr uint64 Mebibyte = 1024ull * 1024;

// 충분함: 요구가 실제보다 적지 않도록 배율을 2로 올리고 예산을 넉넉히 준다.
constexpr const char* Enable = "--set=render.texture_streaming.enable=true";
constexpr const char* Disable = "--set=render.texture_streaming.enable=false";
constexpr const char* AmpleBoost = "--set=render.texture_streaming.boost=2";
constexpr const char* AmplePool = "--set=render.texture_streaming.pool_size_mb=4096";
// 풀을 장치 메모리에 맞추면 장치마다 예산이 달라 견줄 수 없다.
constexpr const char* FixedPool = "--set=render.texture_streaming.vram_percent=0";
constexpr const char* LowerMips = "--set=render.texture_streaming.mip_bias=2";
// 1024 텍스처 하나를 바꿀 만큼이다. 기본값은 이 장면의 텍스처를 모두 합친 것의 절반이라 상한에 닿지
// 않는다.
constexpr const char* SmallTemporary = "--set=render.texture_streaming.temporary_mb=8";
// 표시 색의 dither는 자리와 프레임마다 다르다. 8 bit로 반올림하면 보이지 않을 만큼 줄인다.
constexpr const char* NoDither = "--set=render.post_processing.quantization_dither_bits=16";
constexpr const char* NoAntiAliasing = "--set=render.anti_aliasing.method=0";
constexpr const char* HalfScreen = "--set=render.screen_percentage=50";
constexpr const char* DeferredPath = "--set=render.path=1";

// 실행이 보여야 하는 mip 수다.
enum class Expect : uint8 {
    // 짝 텍스처의 장면이다. 스트리머에 등록한 판이 없다.
    Whole,
    // 끔: 모두 전체 상주다.
    Everything,
    // 표의 boostedMips다.
    Ample,
    // 표의 defaultMips다.
    Default,
    // 충분함에서 LoweredBias만큼 낮다.
    Lowered,
    // 예산이 모자란다.
    Short,
    // 충분함과 같고, 올림과 내림이 모두 있었다.
    Restored
};

struct Shot {
    const char* name;
    Expect expect;
    const char* settings[4] = {};
    // 견줄 그림의 이름이다. null이면 기준이다.
    const char* reference = nullptr;
    // 안티앨리어싱을 기본값(TSR)으로 둔다.
    bool isTemporal = false;
    bool validatesGraphics = false;
    // D3D11에서도 돈다.
    bool runsOnD3D11 = false;
    // 찍기 전에 카메라를 왕복시킨다.
    bool sweeps = false;
    // null이 아니면 이 판의 텍스처에 pin을 걸었다가 철회시킨다.
    const char* pinnedPanel = nullptr;
};

constexpr Shot Shots[] = {
    {.name = "whole", .expect = Expect::Whole, .runsOnD3D11 = true},
    {.name = "off", .expect = Expect::Everything, .settings = {Disable}, .reference = "whole"},
    {.name = "ample",
     .expect = Expect::Ample,
     .settings = {Enable, AmpleBoost, AmplePool},
     .reference = "whole",
     .runsOnD3D11 = true},
    {.name = "ample-validated",
     .expect = Expect::Ample,
     .settings = {Enable, AmpleBoost, AmplePool},
     .reference = "whole",
     .validatesGraphics = true},
    {.name = "default", .expect = Expect::Default, .settings = {Enable}, .reference = "whole"},
    {.name = "lowered",
     .expect = Expect::Lowered,
     .settings = {Enable, AmpleBoost, AmplePool, LowerMips},
     .reference = "whole",
     .runsOnD3D11 = true},
    // 예산은 충분함의 보고로 정한다.
    {.name = "short",
     .expect = Expect::Short,
     .settings = {Enable, AmpleBoost},
     .reference = "whole"},
    {.name = "restored",
     .expect = Expect::Restored,
     .settings = {Enable, AmpleBoost, AmplePool},
     .reference = "whole"},
    // 남는 예산으로 지킨 mip은 실행마다 달라도 그림을 바꾸지 않는다.
    {.name = "sweep",
     .expect = Expect::Short,
     .settings = {Enable, AmpleBoost, SmallTemporary},
     .reference = "short",
     .sweeps = true},
    // 멀어서 꼬리만 필요한 판이다. pin이 없으면 큰 mip을 올릴 까닭이 없다.
    {.name = "pin",
     .expect = Expect::Restored,
     .settings = {Enable, AmpleBoost, AmplePool},
     .reference = "whole",
     .pinnedPanel = "Far"},
    {.name = "deferred-whole", .expect = Expect::Whole, .settings = {DeferredPath}},
    {.name = "deferred",
     .expect = Expect::Ample,
     .settings = {Enable, AmpleBoost, AmplePool, DeferredPath},
     .reference = "deferred-whole"},
    {.name = "tsr-whole", .expect = Expect::Whole, .settings = {HalfScreen}, .isTemporal = true},
    {.name = "tsr",
     .expect = Expect::Ample,
     .settings = {Enable, AmpleBoost, AmplePool, HalfScreen},
     .reference = "tsr-whole",
     .isTemporal = true},
};
constexpr usize ShotCount = sizeof(Shots) / sizeof(Shots[0]);

// 자식의 인자다. 넣은 글은 실행할 때까지 살아 있어야 한다.
struct Arguments {
    void Add(StringView text) noexcept {
        if (count < MaxChildArguments) {
            items[count] = {text.Data(), text.ByteCount()};
        }

        ++count;
    }

    // 모두 들어가지 않으면 빈 목록이다. 그러면 자식이 사용법을 쓰고 실패한다.
    Span<const platform::ProcessArgument> View() const noexcept {
        return Span<const platform::ProcessArgument>(items, count <= MaxChildArguments ? count : 0);
    }

    platform::ProcessArgument items[MaxChildArguments] = {};
    usize count = 0;
};

// 화면의 사각형 하나다(픽셀).
struct PixelRect {
    int32 x = 0;
    int32 y = 0;
    int32 width = 0;
    int32 height = 0;
};

constexpr PixelRect FullScreen{0, 0, ScreenWidth, ScreenHeight};

const TextureStreamingPanel* FindPanel(StringView name) noexcept {
    for (const TextureStreamingPanel& panel : TextureStreamingPanels) {
        if (name == StringView(panel.name)) {
            return &panel;
        }
    }

    return nullptr;
}

// 판 위의 점이 화면에서 놓이는 자리다(픽셀, 정수가 픽셀의 경계). right와 up은 판의 가운데에서 잰
// 비율이고, ±0.5가 가장자리다. 눕힌 판은 원근 때문에 화면의 가운데와 판의 가운데가 다르다.
Vector2<double> ProjectPanel(const TextureStreamingPanel& panel, double right, double up,
                             int32 screenWidth, int32 screenHeight) noexcept {
    // 눕히면 위가 멀어진다(TextureStreamingShowcase.cpp의 PlaceOf).
    const double angle = math::DegreesToRadians(panel.tilt);
    const double depth = panel.x + up * panel.size * math::Sin(angle);
    const double height = panel.z + up * panel.size * math::Cos(angle);
    const double scale = screenWidth * 0.5 / depth;
    return Vector2<double>(screenWidth * 0.5 + (panel.y + right * panel.size) * scale,
                           screenHeight * 0.5 - height * scale);
}

// 폭이 screenWidth인 화면에서 판이 덮는 픽셀을 모두 담는 가장 작은 사각형이다. 픽셀은 가운데가 판
// 안에 있으면 덮인다.
PixelRect RectOf(const TextureStreamingPanel& panel, int32 screenWidth,
                 int32 screenHeight) noexcept {
    Vector2<double> low(screenWidth, screenHeight);
    Vector2<double> high(0.0, 0.0);
    for (const double right : {-0.5, 0.5}) {
        for (const double up : {-0.5, 0.5}) {
            const Vector2<double> corner =
                ProjectPanel(panel, right, up, screenWidth, screenHeight);
            low.x = math::Min(low.x, corner.x);
            low.y = math::Min(low.y, corner.y);
            high.x = math::Max(high.x, corner.x);
            high.y = math::Max(high.y, corner.y);
        }
    }

    const auto edge = [](double position) noexcept {
        return static_cast<int32>(math::Ceil(position - 0.5));
    };
    const int32 x = edge(low.x);
    const int32 y = edge(low.y);
    return PixelRect{x, y, edge(high.x) - x, edge(high.y) - y};
}

const uint8* PixelAt(const raster::RasterImage& image, int32 x, int32 y) noexcept {
    return image.pixels.Data() + (static_cast<usize>(y) * image.width + static_cast<usize>(x)) * 4;
}

// 무늬의 네 칸 가운데 하나에서 색을 읽는 자리다. right와 up은 -1이나 1이다. 칸의 경계가 섞이지 않게
// 판의 가운데에서 한 변의 3/16만큼 떨어진 곳을 읽는다. 이 간격이면 가장 작은 상주 꼬리의 mip에서도
// 경계까지 반 texel이 넘고, UV를 두 번 되풀이하는 판에서도 한 칸 안이다.
const uint8* QuadrantAt(const raster::RasterImage& image, const TextureStreamingPanel& panel,
                        double right, double up) noexcept {
    constexpr double Offset = 3.0 / 16.0;
    const Vector2<double> at =
        ProjectPanel(panel, right * Offset, up * Offset, ScreenWidth, ScreenHeight);
    return PixelAt(image, static_cast<int32>(math::Floor(at.x)),
                   static_cast<int32>(math::Floor(at.y)));
}

bool IsSamePixel(const uint8* left, const uint8* right, int32 tolerance) noexcept {
    for (usize channel = 0; channel < 3; ++channel) {
        if (math::Abs(int32{left[channel]} - int32{right[channel]}) > tolerance) {
            return false;
        }
    }

    return true;
}

// 채널 차이가 SameTolerance를 넘는 픽셀 수다. 두 사각형의 크기는 같다.
uint32 CountDifferent(const raster::RasterImage& left, PixelRect leftRect,
                      const raster::RasterImage& right, PixelRect rightRect) noexcept {
    uint32 count = 0;
    for (int32 y = 0; y < leftRect.height; ++y) {
        for (int32 x = 0; x < leftRect.width; ++x) {
            const uint8* a = PixelAt(left, leftRect.x + x, leftRect.y + y);
            const uint8* b = PixelAt(right, rightRect.x + x, rightRect.y + y);
            count += IsSamePixel(a, b, SameTolerance) ? 0u : 1u;
        }
    }

    return count;
}

// texture의 가장 큰 상주 mip이 mip번일 때 그 색을 기준 그림에서 보여 주는 판의 이름이다. 없으면
// null이다. 배열과 3D는 면과 깊이마다 밝기가 달라 저마다의 판이 있다.
const char* LookOf(const TextureStreamingPanel& panel, uint32 mip) noexcept {
    constexpr const char* Looks[] = {"Mip0", "Mip1", "Mip2", "Mip3", "Mip4", "Mip5"};
    const StringView name(panel.name);
    if (name == StringView("Array") || name == StringView("ArrayMip1") ||
        name == StringView("ArrayMip2")) {
        return mip == 1 ? "ArrayMip1" : mip == 2 ? "ArrayMip2" : nullptr;
    }

    if (name == StringView("Volume") || name == StringView("VolumeMip1")) {
        return mip == 1 ? "VolumeMip1" : nullptr;
    }

    return mip < sizeof(Looks) / sizeof(Looks[0]) ? Looks[mip] : nullptr;
}

bool HasScreenSize(const raster::RasterImage& image) noexcept {
    return image.width == static_cast<uint32>(ScreenWidth) &&
           image.height == static_cast<uint32>(ScreenHeight);
}

// 장치 하나에서 도는 시험이다. 뒤의 실행이 앞의 그림과 보고를 쓴다.
class DeviceCheck {
public:
    DeviceCheck(Allocator& allocator, StringView cookedRoot, const char* device) noexcept
        : allocator_(allocator), root_(cookedRoot), device_(device), images_(allocator),
          reports_(allocator), frame_(allocator) {
    }

    // 실패한 실행 수다.
    uint32 Run(bool isD3D11) noexcept {
        if (!images_.TryReserve(ShotCount) || !reports_.TryReserve(ShotCount)) {
            return 1;
        }

        uint32 failures = 0;
        for (const Shot& shot : Shots) {
            (void)images_.TryEmplaceBack(allocator_);
            (void)reports_.TryEmplaceBack(allocator_);
            if (!isD3D11 || shot.runsOnD3D11) {
                failures += RunShot(shot) ? 0u : 1u;
            }

            if (isMissing_) {
                printf("  [NOT RUN] engine host: texture streaming %s (the backend did not run)\n",
                       device_);
                return 0;
            }
        }

        return failures + (isD3D11 || CheckTransition() ? 0u : 1u);
    }

private:
    static usize IndexOf(const char* name) noexcept {
        usize index = 0;
        while (index < ShotCount && StringView(Shots[index].name) != StringView(name)) {
            ++index;
        }

        return index;
    }

    bool Report(bool passed, const char* shot, const char* what) const noexcept {
        printf("  [%s] engine host: texture streaming %s %s: %s\n", passed ? "PASS" : "FAIL",
               device_, shot, what);
        return passed;
    }

    // `<쿠킹 폴더>/../../TextureStreaming-<장치>-<실행>.<확장자>`다.
    bool MakePath(StringBuilderBase& out, const char* shot, const char* extension) const noexcept {
        return out
            .TryAppendFormat("{}/../../TextureStreaming-{}-{}.{}", root_, StringView(device_),
                             StringView(shot), StringView(extension))
            .IsOk();
    }

    // 모든 실행에 같은 인자다. text는 자식이 끝날 때까지 산다.
    void AddCommon(Arguments& arguments, StringBuilderBase& graphics,
                   StringBuilderBase& cooked) const noexcept {
        (void)graphics.TryAppendFormat("--graphics={}", StringView(device_));
        (void)cooked.TryAppendFormat("--set=asset.cooked_root={}", root_);
        for (const char* text : {"--engine", "--window", "--fixed-frame-delta", "--no-splash",
                                 "--ignore-input", NoDither, FixedPool, "--showcase"}) {
            arguments.Add(StringView(text));
        }
    }

    // 자식을 띄우고 로그를 본다. 스트리밍과 텍스처의 경고, 그래픽 검증 메시지, 그리기를 버린 경고,
    // 모든 오류가 실패다. 렌더 lane의 "느린 프레임"처럼 기계의 속도나 설치 상태에 달린 경고는 보지
    // 않는다.
    bool RunChecked(const Arguments& arguments, const char* shot) noexcept {
        static char errorText[SelfTestOutputBytes];
        const ChildRun child = RunChild(arguments.View(), errorText, sizeof(errorText));
        bool passed = child.exited && child.code == 0 && !child.isTruncated;
        for (const char* unwanted :
             {"[Error]", "[Fatal]", "[Warning][WorldIntegration.Texture",
              "[Warning][WorldIntegration.Materials]", "[Warning][StreamedBulk]",
              "[Warning][Graphics.D3D12.Validation]", "[Warning][Graphics.D3D11.Validation]",
              "[Warning][Graphics.Vulkan.Validation]", "exhausted; further"}) {
            passed = passed && !child.stderrText.Contains(StringView(unwanted),
                                                          StringComparison::CaseSensitive);
        }

        // backend가 없다고 보는 것은 아직 어느 실행도 장치를 만들지 못했을 때뿐이다. 한 번이라도
        // 만들었으면 뒤의 실행이 장치 전에 끝나도 실패다.
        hasCreatedDevice_ =
            hasCreatedDevice_ || child.code == 0 ||
            child.stderrText.Contains("Created Vulkan device on", StringComparison::CaseSensitive);
        isMissing_ = !hasCreatedDevice_ && StringView(device_) == StringView("vulkan");
        // 장치를 만들 때 남기는 줄이다. D3D12는 true, Vulkan은 on이라고 적는다.
        isValidated_ =
            child.stderrText.Contains("(validation true", StringComparison::CaseSensitive) ||
            child.stderrText.Contains("(validation on)", StringComparison::CaseSensitive);
        if (!passed) {
            printf("  [%s] engine host: texture streaming %s %s: the run (exit %u%s)\n%.*s\n",
                   isMissing_ ? "INFO" : "FAIL", device_, shot, child.code,
                   child.isTruncated ? ", log truncated" : "",
                   static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
        }

        return passed;
    }

    bool RunShot(const Shot& shot) noexcept {
        const usize index = IndexOf(shot.name);
        StringBuilder<> graphics(allocator_);
        StringBuilder<> cooked(allocator_);
        StringBuilder<> size(allocator_);
        StringBuilder<> image(allocator_);
        StringBuilder<> report(allocator_);
        StringBuilder<> frames(allocator_);
        StringBuilder<> limit(allocator_);
        StringBuilder<> pool(allocator_);
        const uint32 settle = shot.isTemporal ? TemporalSettleFrames : SettleFrames;
        if (!MakePath(image, shot.name, "png") || !MakePath(report, shot.name, "txt") ||
            !size.TryAppendFormat("{}x{}", ScreenWidth, ScreenHeight) ||
            !frames.TryAppendFormat("{}", settle) || !limit.TryAppendFormat("{}", FrameLimit)) {
            return Report(false, shot.name, "the arguments could not be made");
        }

        Arguments arguments;
        AddCommon(arguments, graphics, cooked);
        arguments.Add(StringView(shot.expect == Expect::Whole ? "texture-streaming-whole"
                                                              : "texture-streaming"));
        for (const StringView text :
             {graphics.View(), cooked.View(), StringView("--window-size"), size.View(),
              StringView("--frames"), limit.View(), StringView("--capture"), image.View(),
              StringView("--capture-after-scene-ready"), frames.View(),
              StringView("--texture-streaming-report"), report.View()}) {
            arguments.Add(text);
        }

        for (const char* setting : shot.settings) {
            if (setting != nullptr) {
                arguments.Add(StringView(setting));
            }
        }

        if (!shot.isTemporal) {
            arguments.Add(StringView(NoAntiAliasing));
        }

        if (shot.validatesGraphics) {
            arguments.Add("--graphics-validation");
        }

        if (shot.sweeps) {
            arguments.Add("--texture-streaming-sweep");
        } else if (shot.pinnedPanel != nullptr) {
            const TextureStreamingPanel* panel = FindPanel(StringView(shot.pinnedPanel));
            if (panel == nullptr) {
                return Report(false, shot.name, "the panel to pin is not in the table");
            }

            arguments.Add("--texture-streaming-pin");
            arguments.Add(StringView(panel->texture));
        } else if (shot.expect == Expect::Restored) {
            arguments.Add("--texture-streaming-lower");
            arguments.Add("3");
        }

        if (shot.expect == Expect::Short) {
            const uint64 bytes = ShortPoolBytes();
            if (bytes == 0 ||
                !pool.TryAppendFormat("--set=render.texture_streaming.pool_size_mb={}",
                                      (bytes + Mebibyte - 1) / Mebibyte)) {
                return Report(false, shot.name, "the ample run left no report to size the pool");
            }

            arguments.Add(pool.View());
        }

        // 앞 실행이 남긴 파일을 이번 결과로 읽지 않는다.
        (void)platform::PhysicalFileSystem().Delete(image.CString(), image.ByteCount());
        (void)platform::PhysicalFileSystem().Delete(report.CString(), report.ByteCount());
        if (!RunChecked(arguments, shot.name)) {
            return false;
        }

        if (shot.validatesGraphics && !isValidated_) {
            printf("  [NOT RUN] engine host: texture streaming %s %s (graphics validation is not "
                   "installed)\n",
                   device_, shot.name);
            return true;
        }

        raster::DecodeResult& drawn = images_[index];
        if (!LoadPng(allocator_, image.CString(), drawn) || !HasScreenSize(drawn.image)) {
            return Report(false, shot.name, "the capture is missing or has another size");
        }

        if (auto read = reports_[index].Read(report.CString()); !read) {
            return Report(false, shot.name, "the report could not be read");
        }

        const bool hasMips = CheckMips(shot, reports_[index]);
        const bool isSwept = !shot.sweeps || CheckSweep(shot, reports_[index]);
        return CheckImage(shot, drawn.image, reports_[index]) && hasMips && isSwept;
    }

    // 왕복하는 동안 텍스처가 오르내렸고 장치 메모리가 상한을 지켰는가다. 잰 값도 적는다
    // (Docs/Design/TextureStreaming 5.10.7절).
    bool CheckSweep(const Shot& shot, const TextureStreamingReport& report) const noexcept {
        const auto total = [&report](TextureStreamingTotal value) noexcept {
            return static_cast<unsigned long long>(report.Total(value));
        };
        printf("  [INFO] texture streaming %s %s: %llu frames, %llu grown, %llu shrunk, %llu bytes "
               "uploaded (per frame: average %llu, highest percent %llu, most %llu)\n",
               device_, shot.name, total(TextureStreamingTotal::SweepFrames),
               total(TextureStreamingTotal::SweepGrown), total(TextureStreamingTotal::SweepShrunk),
               total(TextureStreamingTotal::SweepUploadedBytes),
               total(TextureStreamingTotal::SweepAverageUploadBytes),
               total(TextureStreamingTotal::SweepHighUploadBytes),
               total(TextureStreamingTotal::SweepPeakUploadBytes));
        printf("  [INFO] texture streaming %s %s: at most %llu bytes of device memory with a "
               "ceiling of %llu (%llu frames above it, %llu above the limit), cache update %llu ns "
               "on average, %llu ns at most\n",
               device_, shot.name, total(TextureStreamingTotal::SweepPeakBytes),
               total(TextureStreamingTotal::SweepCeilingBytes),
               total(TextureStreamingTotal::SweepFramesOverCeiling),
               total(TextureStreamingTotal::SweepFramesOverLimit),
               total(TextureStreamingTotal::SweepAverageUpdateNanoseconds),
               total(TextureStreamingTotal::SweepPeakUpdateNanoseconds));
        const bool passed =
            report.Total(TextureStreamingTotal::SweepFrames) == screen::ScreenPathSweepFrames &&
            report.Total(TextureStreamingTotal::SweepGrown) != 0 &&
            report.Total(TextureStreamingTotal::SweepShrunk) != 0 &&
            report.Total(TextureStreamingTotal::SweepPeakBytes) != 0 &&
            report.Total(TextureStreamingTotal::SweepFramesOverLimit) == 0;
        return Report(passed, shot.name, "the device memory stays within the limit");
    }

    // 충분함이 쓴 양의 절반만 주는 예산이다. 앞 실행이 실패했으면 0이다.
    uint64 ShortPoolBytes() const noexcept {
        const TextureStreamingReport& ample = reports_[IndexOf("ample")];
        const uint64 required = ample.Total(TextureStreamingTotal::RequiredBytes);
        // 계획이 예산에서 빼는 여유다(4.4절).
        constexpr uint64 Margin = 5 * Mebibyte;
        return required == 0
                   ? 0
                   : ample.Total(TextureStreamingTotal::NonStreamingBytes) +
                         ample.Total(TextureStreamingTotal::FixedBytes) + Margin + required / 2;
    }

    // 표에 값이 있는 판이 계획으로 가져야 하는 mip 수다.
    static uint64 ExpectedMips(const TextureStreamingPanel& panel, Expect expect) noexcept {
        const uint64 tail = math::Min<uint64>(TailMips, panel.mips);
        switch (expect) {
        case Expect::Default:
            return panel.defaultMips;
        case Expect::Lowered:
            return math::Clamp<uint64>(panel.mips - LoweredBias, tail, panel.boostedMips);
        default:
            return panel.boostedMips;
        }
    }

    bool CheckMips(const Shot& shot, const TextureStreamingReport& report) const noexcept {
        bool passed = report.Total(TextureStreamingTotal::Settled) == 1 &&
                      report.Total(TextureStreamingTotal::Failed) == 0;
        uint32 partial = 0;
        for (const TextureStreamingPanel& panel : TextureStreamingPanels) {
            const TextureStreamingReport::Row* row = report.Find(StringView(panel.texture));
            const StringView name(panel.name);
            // 기준 장면의 짝 텍스처가 스트리밍하면 전송의 흠이 두 그림에 똑같이 나타난다.
            // 스트리밍하는 텍스처의 줄은 있어도 된다. 짝 머티리얼은 인스턴스라 부모의 텍스처도 함께
            // 읽는다.
            if (shot.expect == Expect::Whole) {
                const TextureStreamingReport::Row* whole =
                    report.Find(StringView(panel.wholeTexture));
                passed = ReportMips(shot, panel, whole, whole == nullptr, 0) && passed;
                continue;
            }

            // 2의 거듭제곱이 아닌 텍스처는 스트리밍하지 않는다.
            if (name == StringView("Uneven")) {
                passed = ReportMips(shot, panel, row, row == nullptr, 0) && passed;
                continue;
            }

            if (row == nullptr) {
                passed = ReportMips(shot, panel, row, false, panel.mips);
                continue;
            }

            const bool isWhole = name == StringView("Gather") || name == StringView("Load");
            if (shot.expect == Expect::Everything || isWhole) {
                const bool same = row->residentMips == panel.mips && row->fixedMips == panel.mips;
                passed = ReportMips(shot, panel, row, same, panel.mips) && passed;
                continue;
            }

            if (shot.expect == Expect::Short) {
                partial +=
                    row->residentMips > TailMips && row->residentMips < panel.boostedMips ? 1u : 0u;
                continue;
            }

            if (panel.boostedMips != 0) {
                const uint64 expected = ExpectedMips(panel, shot.expect);
                const bool same = row->mipCount == panel.mips && row->residentMips == expected;
                passed = ReportMips(shot, panel, row, same, expected) && passed;
            } else if (panel.place == TextureStreamingPlace::Hidden) {
                // 보이는 같은 크기의 판보다 적게 요구한다.
                const uint64 visible = ExpectedMips(TextureStreamingPanels[0], shot.expect);
                const bool isLess = row->residentMips < visible || shot.expect == Expect::Lowered;
                passed = ReportMips(shot, panel, row, isLess, visible) && passed;
            }
        }

        if (shot.expect == Expect::Short) {
            passed = passed && partial != 0 &&
                     report.Total(TextureStreamingTotal::ResidentBytes) <=
                         report.Total(TextureStreamingTotal::EffectiveBudgetBytes);
        } else {
            passed = passed && report.Total(TextureStreamingTotal::KeptMips) == 0;
        }

        if (shot.expect == Expect::Restored) {
            passed = passed && report.Total(TextureStreamingTotal::Grown) != 0 &&
                     report.Total(TextureStreamingTotal::Shrunk) != 0;
        }

        return Report(passed, shot.name, "each texture holds the mips it should");
    }

    // 틀린 판만 적는다.
    bool ReportMips(const Shot& shot, const TextureStreamingPanel& panel,
                    const TextureStreamingReport::Row* row, bool passed,
                    uint64 expected) const noexcept {
        if (!passed) {
            printf("  [INFO] texture streaming %s %s: %s holds %llu of %u mips (ideal %llu, budget "
                   "%llu, fixed %llu), expected %llu\n",
                   device_, shot.name, panel.name,
                   static_cast<unsigned long long>(row != nullptr ? row->residentMips : 0),
                   panel.mips, static_cast<unsigned long long>(row != nullptr ? row->idealMips : 0),
                   static_cast<unsigned long long>(row != nullptr ? row->budgetedMips : 0),
                   static_cast<unsigned long long>(row != nullptr ? row->fixedMips : 0),
                   static_cast<unsigned long long>(expected));
        }

        return passed;
    }

    // panel의 사각형이 기준 그림에서 other의 사각형과 같은가다.
    bool IsPanelSame(const char* panel, const char* other, const raster::RasterImage& image,
                     const raster::RasterImage& reference) const noexcept {
        const TextureStreamingPanel* drawn = FindPanel(StringView(panel));
        const TextureStreamingPanel* expected = FindPanel(StringView(other));
        if (drawn == nullptr || expected == nullptr) {
            return false;
        }

        const uint32 different =
            CountDifferent(image, RectOf(*drawn, ScreenWidth, ScreenHeight), reference,
                           RectOf(*expected, ScreenWidth, ScreenHeight));
        if (different != 0) {
            printf("  [INFO] texture streaming %s: panel %s differs from %s in %u pixels\n",
                   device_, panel, other, different);
        }

        return different == 0;
    }

    // panel의 네 칸이 기준 그림에서 other의 네 칸과 같은 색인가다. 칸의 안쪽만 보므로 필터가 칸의
    // 경계를 섞는 폭이 달라도 된다.
    bool AreQuadrantsSame(const TextureStreamingPanel& panel, const char* other,
                          const raster::RasterImage& image,
                          const raster::RasterImage& reference) const noexcept {
        const TextureStreamingPanel* look = FindPanel(StringView(other));
        if (look == nullptr) {
            return false;
        }

        const bool isCompressed = StringView(panel.name) == StringView("Compressed");
        const int32 tolerance = isCompressed ? CompressedTolerance : SameTolerance;
        for (const double right : {-1.0, 1.0}) {
            for (const double up : {-1.0, 1.0}) {
                const uint8* a = QuadrantAt(image, panel, right, up);
                const uint8* b = QuadrantAt(reference, *look, right, up);
                if (!IsSamePixel(a, b, tolerance)) {
                    printf("  [INFO] texture streaming %s: panel %s shows (%u, %u, %u) in the %s "
                           "%s part, panel %s has (%u, %u, %u)\n",
                           device_, panel.name, a[0], a[1], a[2], up > 0.0 ? "upper" : "lower",
                           right > 0.0 ? "right" : "left", other, b[0], b[1], b[2]);
                    return false;
                }
            }
        }

        return true;
    }

    // 상주 mip으로 충분한 판은 기준과 같고, 모자란 판은 남은 가장 큰 mip의 색이다. 판이 없는 곳은
    // 기준과 같다.
    bool CheckResidentLooks(const Shot& shot, const raster::RasterImage& image,
                            const raster::RasterImage& reference,
                            const TextureStreamingReport& report) const noexcept {
        bool passed = true;
        uint32 inPanels = 0;
        uint32 lower = 0;
        for (const TextureStreamingPanel& panel : TextureStreamingPanels) {
            if (panel.place == TextureStreamingPlace::Hidden) {
                continue;
            }

            const PixelRect rect = RectOf(panel, ScreenWidth, ScreenHeight);
            const uint32 different = CountDifferent(image, rect, reference, rect);
            inPanels += different;
            const TextureStreamingReport::Row* row = report.Find(StringView(panel.texture));
            const uint32 largest = row != nullptr && row->residentMips < panel.mips
                                       ? panel.mips - static_cast<uint32>(row->residentMips)
                                       : 0;
            bool same = false;
            if (panel.place == TextureStreamingPlace::Masked) {
                // 구멍과 그림자의 가장자리만 움직인다. 무늬가 사라지거나 뒤집히면 판의 절반을
                // 차지하는 불투명한 칸이 모두 바뀐다. 예산이 모자라 꼬리만 남으면 뒤집힌 무늬가
                // 맞는 그림이다(make_streaming.py의 mask_image).
                constexpr uint32 FlippedMip = 4;
                same = (shot.expect == Expect::Short && largest >= FlippedMip) ||
                       different <= static_cast<uint32>(rect.width * rect.height) / 4;
            } else if (largest <= panel.sampledMip) {
                same = different == 0;
            } else {
                const char* look = LookOf(panel, largest);
                same = look != nullptr && AreQuadrantsSame(panel, look, image, reference);
                ++lower;
            }

            if (!same) {
                printf("  [INFO] texture streaming %s: panel %s, whose largest mip is %u, does not "
                       "look right (%u different pixels)\n",
                       device_, panel.name, largest, different);
            }

            passed = passed && same;
        }

        // 판의 사각형은 겹치지 않는다. 하나도 모자라지 않으면 아무것도 시험하지 않은 것이다.
        return passed && lower != 0 &&
               CountDifferent(image, FullScreen, reference, FullScreen) == inPanels;
    }

    bool CheckImage(const Shot& shot, const raster::RasterImage& image,
                    const TextureStreamingReport& report) const noexcept {
        if (shot.reference == nullptr) {
            return CheckReference(shot, image);
        }

        const raster::RasterImage& reference = images_[IndexOf(shot.reference)].image;
        if (!HasScreenSize(reference)) {
            return Report(false, shot.name, "the reference image is missing");
        }

        const uint32 different = CountDifferent(image, FullScreen, reference, FullScreen);
        if (shot.expect == Expect::Default) {
            const double percent = different * 100.0 / (double{ScreenWidth} * ScreenHeight);
            printf("  [INFO] engine host: texture streaming %s default settings change %.4f%% of "
                   "the pixels\n",
                   device_, percent);
            return Report(CheckResidentLooks(shot, image, reference, report), shot.name,
                          "each panel shows the largest mip it holds");
        }

        if (shot.expect == Expect::Lowered) {
            // mip을 직접 정한 판은 남은 mip이면 그대로이고, 없어진 mip은 남은 가장 큰 mip으로
            // 읽는다.
            bool same = IsPanelSame("Mip2", "Mip2", image, reference);
            same = IsPanelSame("Mip5", "Mip5", image, reference) && same;
            same = IsPanelSame("Mip0", "Mip2", image, reference) && same;
            // 배열은 mip이 9개에서 7개로, 3D는 8개에서 7개로 준다. 정한 mip을 바꾸지 않으면 더 작은
            // mip의 색이 나온다.
            same = IsPanelSame("ArrayMip1", "ArrayMip2", image, reference) && same;
            same = IsPanelSame("ArrayMip2", "ArrayMip2", image, reference) && same;
            same = IsPanelSame("VolumeMip1", "VolumeMip1", image, reference) && same;
            same = IsPanelSame("Gather", "Gather", image, reference) && same;
            same = IsPanelSame("Load", "Load", image, reference) && same;
            same = IsPanelSame("Uneven", "Uneven", image, reference) && same;
            return Report(same, shot.name, "the panels that must not change are the same");
        }

        if (shot.expect == Expect::Short && !shot.sweeps) {
            return Report(CheckResidentLooks(shot, image, reference, report), shot.name,
                          "only the panels that lost mips are blurred");
        }

        printf("  [%s] engine host: texture streaming %s %s matches %s (%u different pixels)\n",
               different == 0 ? "PASS" : "FAIL", device_, shot.name, shot.reference, different);
        return different == 0;
    }

    // 네 칸의 색이 모두 다른가다. 한 칸만 보이는 판은 뒤집히거나 밀린 것을 드러내지 못한다.
    static bool HasFourColors(const TextureStreamingPanel& panel,
                              const raster::RasterImage& image) noexcept {
        const uint8* parts[] = {
            QuadrantAt(image, panel, -1.0, 1.0), QuadrantAt(image, panel, 1.0, 1.0),
            QuadrantAt(image, panel, -1.0, -1.0), QuadrantAt(image, panel, 1.0, -1.0)};
        bool distinct = true;
        for (usize left = 0; left < 4; ++left) {
            for (usize right = left + 1; right < 4; ++right) {
                distinct = distinct && !IsSamePixel(parts[left], parts[right], SameTolerance);
            }
        }

        return distinct;
    }

    // 기준 그림에 판이 모두 보이는가다. 검은 화면끼리 같은 것을 통과로 세지 않는다.
    bool CheckReference(const Shot& shot, const raster::RasterImage& image) const noexcept {
        bool passed = true;
        for (const TextureStreamingPanel& panel : TextureStreamingPanels) {
            if (panel.place == TextureStreamingPlace::Hidden) {
                continue;
            }

            constexpr uint8 Black[4] = {};
            constexpr int32 Dark = 8;
            if (IsSamePixel(QuadrantAt(image, panel, -1.0, 1.0), Black, Dark)) {
                printf("  [INFO] texture streaming %s %s: panel %s is not drawn\n", device_,
                       shot.name, panel.name);
                passed = false;
            }

            // 멀거나 여러 번 되풀이하는 판은 무늬가 이 간격보다 촘촘하다.
            constexpr uint32 LargestWidePattern = 3;
            if (panel.place != TextureStreamingPlace::Masked &&
                panel.sampledMip <= LargestWidePattern && !HasFourColors(panel, image)) {
                printf("  [INFO] texture streaming %s %s: panel %s does not show the four parts of "
                       "the pattern\n",
                       device_, shot.name, panel.name);
                passed = false;
            }
        }

        // mip마다 색이 달라야 어느 mip을 읽었는지 안다.
        passed = passed && !IsPanelSame("Mip0", "Mip2", image, image) &&
                 !IsPanelSame("Mip2", "Mip5", image, image) &&
                 !IsPanelSame("ArrayMip1", "ArrayMip2", image, image);
        return Report(passed, shot.name, "every panel is drawn");
    }

    // mip 0을 정한 판의 모든 프레임이 어느 한 mip의 색인지, 올리는 동안에는 큰 mip으로만, 내리는
    // 동안에는 작은 mip으로만 바뀌는지 본다. 교체하는 순간의 검은 프레임이 여기서 드러난다.
    bool CheckTransition() noexcept {
        constexpr const char* Name = "transition";
        StringBuilder<> graphics(allocator_);
        StringBuilder<> cooked(allocator_);
        StringBuilder<> size(allocator_);
        StringBuilder<> video(allocator_);
        StringBuilder<> frames(allocator_);
        StringBuilder<> limit(allocator_);
        StringBuilder<> lower(allocator_);
        if (!MakePath(video, Name, "rgba") ||
            !size.TryAppendFormat("{}x{}", VideoWidth, VideoHeight) ||
            !frames.TryAppendFormat("{}", SettleFrames) ||
            !limit.TryAppendFormat("{}", FrameLimit) ||
            !lower.TryAppendFormat("{}", VideoLoweredMips)) {
            return Report(false, Name, "the arguments could not be made");
        }

        Arguments arguments;
        AddCommon(arguments, graphics, cooked);
        // 화면이 1/4이므로 배율을 네 배로 해 같은 mip을 요구한다.
        for (const StringView text :
             {StringView("texture-streaming"), graphics.View(), cooked.View(),
              StringView("--window-size"), size.View(), StringView("--frames"), limit.View(),
              StringView("--capture-video"), video.View(),
              StringView("--capture-after-scene-ready"), frames.View(),
              StringView("--texture-streaming-lower"), lower.View(), StringView(Enable),
              StringView("--set=render.texture_streaming.boost=8"), StringView(AmplePool),
              StringView(NoAntiAliasing)}) {
            arguments.Add(text);
        }

        (void)platform::PhysicalFileSystem().Delete(video.CString(), video.ByteCount());
        const bool ran = RunChecked(arguments, Name);
        const bool passed = ran && CheckTransitionFrames(video.CString());
        // 수백 MB가 되기도 하므로 통과하면 남기지 않는다.
        if (passed) {
            (void)platform::PhysicalFileSystem().Delete(video.CString(), video.ByteCount());
        }

        return passed;
    }

    bool CheckTransitionFrames(const char* path) noexcept {
        constexpr const char* Name = "transition";
        constexpr usize FrameBytes = usize{VideoWidth} * VideoHeight * 4;
        platform::File file;
        uint64 bytes = 0;
        if (!file.Open(path, platform::FileOpenMode::ReadExisting) || !file.Size(bytes) ||
            bytes < FrameBytes || bytes % FrameBytes != 0 || !frame_.TryResize(FrameBytes)) {
            return Report(false, Name, "the video is missing or has another size");
        }

        // 마지막 프레임은 다 올라온 화면이라 mip마다의 색을 판에서 읽는다.
        constexpr const char* Names[] = {"Mip0", "Mip1", "Mip2", "Mip3", "Mip4"};
        constexpr uint32 LevelCount = sizeof(Names) / sizeof(Names[0]);
        uint8 colors[LevelCount][4] = {};
        const uint64 frameCount = bytes / FrameBytes;
        if (!ReadFrame(file, frameCount - 1)) {
            return Report(false, Name, "the video could not be read");
        }

        for (uint32 level = 0; level < LevelCount; ++level) {
            if (!ReadPanelColor(Names[level], colors[level])) {
                return Report(false, Name, "a panel of the last frame is not one color");
            }

            for (uint32 other = 0; other < level; ++other) {
                if (IsSamePixel(colors[level], colors[other], 2 * SameTolerance)) {
                    return Report(false, Name, "two mips have the same color");
                }
            }
        }

        // 꼬리 → mip 0 → VideoLoweredMips → mip 0이다. 방향은 두 번 바뀐다.
        bool isShown = false;
        uint32 last = 0;
        uint32 turns = 0;
        uint32 lowest = 0;
        for (uint64 frame = 0; frame < frameCount; ++frame) {
            uint8 color[4] = {};
            if (!ReadFrame(file, frame)) {
                return Report(false, Name, "the video could not be read");
            }

            uint32 level = LevelCount;
            if (ReadPanelColor(Names[0], color)) {
                level = 0;
                while (level < LevelCount && !IsSamePixel(color, colors[level], SameTolerance)) {
                    ++level;
                }
            }

            if (level == LevelCount) {
                // 장면이 나오기 전이다.
                if (!isShown) {
                    continue;
                }

                printf("  [INFO] texture streaming %s: frame %llu of %llu shows no mip (%u, %u, "
                       "%u)\n",
                       device_, static_cast<unsigned long long>(frame),
                       static_cast<unsigned long long>(frameCount), color[0], color[1], color[2]);
                return Report(false, Name, "every frame shows one of the mips");
            }

            if (isShown && level != last) {
                const bool isLowering = level > last;
                // 짝수 번 바뀌었으면 올리는 중이다.
                turns += isLowering == (turns % 2 == 0) ? 1u : 0u;
                lowest = isLowering ? math::Max(lowest, level) : lowest;
            }

            isShown = true;
            last = level;
        }

        const bool passed = isShown && last == 0 && turns == 2 && lowest == VideoLoweredMips;
        if (!passed) {
            printf("  [INFO] texture streaming %s: %llu frames, %u turns, lowered to mip %u, ended "
                   "at mip %u\n",
                   device_, static_cast<unsigned long long>(frameCount), turns, lowest, last);
        }

        return Report(passed, Name, "the mips change one way at a time and never disappear");
    }

    // 영상의 index번째 프레임을 frame_에 읽는다.
    bool ReadFrame(platform::File& file, uint64 index) noexcept {
        uint64 position = 0;
        return file.Seek(static_cast<int64>(index * frame_.Size()), platform::FileSeekOrigin::Begin,
                         position) &&
               file.ReadExact(frame_.Data(), frame_.Size()).status;
    }

    // frame_에 읽은 프레임에서 판의 왼쪽 위 칸의 색이다. 한 가지 색이 아니면 거짓이다.
    bool ReadPanelColor(const char* name, uint8 (&color)[4]) const noexcept {
        const TextureStreamingPanel* panel = FindPanel(StringView(name));
        if (panel == nullptr) {
            return false;
        }

        // 네 칸의 하나는 판의 1/4이다. 칸의 경계에서 떨어진 곳만 본다.
        const PixelRect rect = RectOf(*panel, VideoWidth, VideoHeight);
        for (int32 y = rect.y + rect.height / 16; y < rect.y + rect.height * 3 / 16; ++y) {
            for (int32 x = rect.x + rect.width / 16; x < rect.x + rect.width * 3 / 16; ++x) {
                const uint8* pixel =
                    frame_.Data() +
                    (usize{VideoWidth} * static_cast<usize>(y) + static_cast<usize>(x)) * 4;
                if (y == rect.y + rect.height / 16 && x == rect.x + rect.width / 16) {
                    for (usize channel = 0; channel < 4; ++channel) {
                        color[channel] = pixel[channel];
                    }
                } else if (!IsSamePixel(pixel, color, SameTolerance)) {
                    return false;
                }
            }
        }

        return true;
    }

    Allocator& allocator_;
    StringView root_;
    const char* device_;
    // 이 기계에 그 backend가 없다.
    bool isMissing_ = false;
    bool hasCreatedDevice_ = false;
    // 마지막 실행이 그래픽 검증을 켜고 돌았다.
    bool isValidated_ = false;
    Array<raster::DecodeResult> images_;
    Array<TextureStreamingReport> reports_;
    // 영상의 프레임 하나다.
    Array<uint8> frame_;
};

} // namespace

} // namespace TextureStreamingScreenTest_cpp

uint32 CheckTextureStreamingScreen() noexcept {
    using namespace TextureStreamingScreenTest_cpp;
    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: texture streaming (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    uint32 failures = 0;
    for (const char* listed : {"d3d12", "vulkan", "d3d11"}) {
        if (const char* const reason = ListedScreenSkipReason(listed); reason != nullptr) {
            printf("  [NOT RUN] engine host: texture streaming %s (%s)\n", listed, reason);
            continue;
        }

        const char* const device = ListedScreenGraphics(listed);
        DeviceCheck check(allocator, root.View(), device);
        failures += check.Run(StringView(device) == StringView("d3d11"));
    }

    return failures != 0 ? 1u : 0u;
}

} // namespace sandbox
