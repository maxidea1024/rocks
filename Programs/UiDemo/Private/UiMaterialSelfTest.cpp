#include "UiMaterialSelfTest.h"

#include "DemoCapture.h"

#include <UiRender/UiLaneRenderer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/ScopeExit.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <Core/Text/NamePool.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiMaterialSelfTest{"UiDemo.UiMaterialSelfTest"};
constexpr int UiMaterialPixelsFailed = 249;
constexpr usize MaterialRgbaBytes = 4;
constexpr LinearColor MaterialClear{0, 0, 0, 1};
constexpr double MaterialFrameSeconds = 1.0 / 60.0;

// 그라디언트·진행 막대 타깃이다(u = 0.5는 x = 32).
constexpr uint32 BarWidth = 64;
constexpr uint32 BarHeight = 16;
constexpr uint32 BarMiddleX = 32;
constexpr uint32 BarMiddleY = 8;
// 시간 그라디언트 두 시각(초)이다 — sin(2 pi (u + 0.25 t))가 u = 0.5에서 0과 -1이다. 실시간은 두
// 그리기에서 같은 값이라 Time 노드가 게임 시간(time)을 읽어야 색이 바뀐다.
constexpr float GradientFirstTime = 0.0f;
constexpr float GradientSecondTime = 1.0f;
constexpr float FixedRealTime = 7.0f;
// 두 시각 RGB 차이 합의 하한(0..765)이다.
constexpr int GradientMinimumChange = 60;
// 진행 막대 Progress 두 값과 u = 0.5 픽셀 G 경계(0..255)다. 바탕(0.12)은 어둡고 FillColor G(0.75)는
// 밝다 — 선형·sRGB 타깃 모두 경계 사이에 들지 않는다.
constexpr float ProgressBelow = 0.25f;
constexpr float ProgressAbove = 0.75f;
constexpr uint8 ProgressBackgroundMaxGreen = 140;
// 바탕도 칠해졌다(검정 바탕색 — 그리지 않음 — 이 아니다): 0.12는 선형 31·sRGB 97이다.
constexpr uint8 ProgressBackgroundMinGreen = 20;
constexpr uint8 ProgressFillMinGreen = 170;

// retainer 타깃이다: 왼쪽 반 파랑·오른쪽 반 주황 띠. v = 0.25(y = 8)에서 sin(6 v)가 거의 1이라
// Strength 0.25면 u가 약 0.25 밀린다 — x = 28(파랑)이 주황 쪽을 읽는다.
constexpr uint32 RippleWidth = 64;
constexpr uint32 RippleHeight = 32;
constexpr uint32 RippleProbeX = 28;
constexpr uint32 RippleProbeY = 8;
// 대조 행이다: v = 16.5 / 32에서 sin(6 v)가 거의 0이라 변위가 1픽셀 아래다 — 같은 x가 파랑
// 그대로다.
constexpr uint32 RippleControlY = 16;
// 밀린 탐침은 주황 띠다(0.95, 0.55, 0.1 — 선형·sRGB 타깃 모두 R은 밝고 B는 어둡다).
constexpr uint8 RippleOrangeMinRed = 200;
constexpr uint8 RippleOrangeMaxBlue = 120;
constexpr float RippleStrength = 0.25f;
constexpr LinearColor RippleLeft{0.1f, 0.3f, 0.9f, 1.0f};
constexpr LinearColor RippleRight{0.95f, 0.55f, 0.1f, 1.0f};
// Strength 0이 effect 없는 합성과 같다고 볼 채널 허용 오차와, 물결이 바꾼 RGB 차이 합 하한이다.
constexpr int RippleIdentityTolerance = 3;
constexpr int RippleMinimumChange = 60;
// LUT Noise 막대(M_UiNoise — 41.17절 7항) 픽셀 RGB 합의 범위(최대 - 최소, 0..765) 하한이다. noise
// 텍스처가 묶이지 않으면 noise가 상수라 범위가 0이다.
constexpr int NoiseMinimumRange = 90;
constexpr int MaxRgbSum = 255 * 3;

// M_UiNoise 막대 고정 픽셀의 기준 RGB다(D3D11 RGBA8 sRGB 타깃에서 잰 값 — 내장 팩 Perlin 텍스처와
// UE filter(2D point, 3D bilinear)가 맞을 때). 채널마다 NoiseProbeTolerance까지 허용한다.
struct NoiseProbe {
    uint32 x;
    uint32 y;
    uint8 r;
    uint8 g;
    uint8 b;
};

constexpr NoiseProbe NoiseProbes[] = {
    {8, 4, 213, 180, 147}, {32, 8, 178, 177, 176}, {56, 12, 224, 200, 162}};
constexpr int NoiseProbeTolerance = 12;

// 렌더러 진단 판정(41.15절 b7b2)이다. 로그 범주는 UiRender 표·lane 머티리얼 로그 범주다.
constexpr StringView UiRenderLogCategory = "UiRender";
constexpr uint32 LogFlushTimeoutMilliseconds = 10000;
// tint 단색이다(선형·sRGB 타깃 모두 G는 밝고 R·B는 어둡다).
constexpr LinearColor FallbackTint{0.0f, 1.0f, 0.0f, 1.0f};
constexpr uint8 TintMinGreen = 250;
constexpr uint8 TintMaxRedBlue = 5;
// 엔진 기본 머티리얼(M_DefaultSurface)은 DefaultLit이고 emissive가 없어 UI에서 불투명한
// 검정이다(UE도 UI 영역 기본이 WorldGridMaterial이고 Slate pass는 emissive만 쓴다 — 41.4절 결정 3).
// 검은 바탕에서는 그리지 않은 것과 가릴 수 없어 이 판정은 자홍 바탕에 그린다.
constexpr LinearColor DefaultMaterialClear{1.0f, 0.0f, 1.0f, 1.0f};
constexpr uint8 DefaultMaterialPixel[] = {0, 0, 0, 255};
constexpr int DefaultMaterialTolerance = 1;
// 자기 머티리얼(그라디언트) 픽셀이 기본 머티리얼과 달라야 하는 RGB 차이 합 하한이다.
constexpr int DefaultMinimumChange = 30;
// 모양별 파이프라인 판정의 둥근 상자 반경(px)이다.
constexpr float RoundedShapeRadius = 4.0f;
// 텍스처 실패 사본에 넣을 해제된 텍스처의 크기다.
constexpr uint32 ReleasedTextureSize = 4;
// 코드 desc 상수 값이다(그리지 않는다 — Project 집합이 없으면 tint다).
constexpr float FallbackConstant = 0.5f;
// 코드 desc의 셰이더 집합 id 첫 byte다(0이 아니면 된다).
constexpr uint8 FallbackShaderSetByte = 0x5A;

constexpr StringView ProgressName = "Progress";
constexpr StringView StrengthName = "Strength";

// lane 머티리얼 선택 수다(읽기는 캡처를 기다린 뒤 — lane이 쉬는 동안이다). 렌더마다 증감을 단언하고
// 실패 진단에도 남긴다.
const UiLaneRenderer* LaneStatistics = nullptr;

// 범주 UiRender의 Warning·Error 수를 센다(출력 스레드가 쓴다 — 읽기는 Flush 뒤).
class UiRenderLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == UiRenderLogCategory) {
            if (event.level == LogLevel::Warning) {
                (void)warnings.FetchAdd<platform::MemoryOrder::Relaxed>(1);
            } else if (event.level == LogLevel::Error) {
                (void)errors.FetchAdd<platform::MemoryOrder::Relaxed>(1);
            }
        }

        return Result<void>::Success();
    }

    platform::Atomic<uint32> warnings{0};
    platform::Atomic<uint32> errors{0};
};

struct LogCounts {
    uint32 warnings = 0;
    uint32 errors = 0;
};

// 진단 판정 동안 붙인 sink다(VerifyUiMaterialPixels·VerifyUiMaterialFallback이 붙이고 뗀다).
LogSystem* RenderLogSystem = nullptr;
UiRenderLogCounter* RenderLogs = nullptr;

int Fail(StringView step) noexcept {
    Log::Error(LogUiMaterialSelfTest, "UI material pixel self-test failed: {Step}", step);
    if (LaneStatistics != nullptr) {
        const UiLaneRenderer::Stats& stats = LaneStatistics->Statistics();
        Log::Error(
            LogUiMaterialSelfTest,
            "UI lane material commands so far: {Draws} drawn, {Tints} tint, {Waits} waiting, "
            "{Skipped} skipped",
            stats.materialDraws, stats.materialTints, stats.materialWaits, stats.commandsSkipped);
        const UiMaterialDiagnostics diagnostics = LaneStatistics->MaterialDiagnostics();
        Log::Error(LogUiMaterialSelfTest,
                   "UI lane material cache: {States} GPU states, {Pipelines} pipelines ({Failed} "
                   "failed), reports {Unknown} unknown, {Tint} tint, {Unresolved} unresolved, no "
                   "project set reported {NoProject}",
                   diagnostics.gpuStates, diagnostics.pipelines, diagnostics.failedPipelines,
                   diagnostics.unknownReports, diagnostics.tintReports,
                   diagnostics.unresolvedReports, diagnostics.noProjectReported);
    }

    return UiMaterialPixelsFailed;
}

// 지금까지의 UiRender 로그 수다(출력이 sink에 닿을 때까지 기다린다). 기다림이 끝나지 않으면
// 거짓이다.
bool ReadLogs(LogCounts& counts) noexcept {
    if (RenderLogSystem == nullptr || RenderLogs == nullptr ||
        !RenderLogSystem->Flush(LogFlushTimeoutMilliseconds)) {
        return false;
    }

    counts = {RenderLogs->warnings.Load<platform::MemoryOrder::Acquire>(),
              RenderLogs->errors.Load<platform::MemoryOrder::Acquire>()};
    return true;
}

// before 뒤로 UiRender Warning·Error가 정확히 warnings·errors개 늘었는지다(아니면 Error 로그).
bool ExpectLogs(const LogCounts& before, uint32 warnings, uint32 errors, StringView step) noexcept {
    LogCounts now;
    if (!ReadLogs(now)) {
        Log::Error(LogUiMaterialSelfTest, "UI render logs could not be flushed for {Step}", step);
        return false;
    }

    if (now.warnings - before.warnings != warnings || now.errors - before.errors != errors) {
        Log::Error(LogUiMaterialSelfTest,
                   "{Step}: UiRender logged {Warnings} warnings and {Errors} errors, expected "
                   "{ExpectedWarnings} and {ExpectedErrors}",
                   step, now.warnings - before.warnings, now.errors - before.errors, warnings,
                   errors);
        return false;
    }

    return true;
}

const uint8* Pixel(const Array<uint8>& rgba, uint32 width, uint32 x, uint32 y) noexcept {
    return rgba.Data() + (static_cast<usize>(y) * width + x) * MaterialRgbaBytes;
}

int ByteDifference(uint8 a, uint8 b) noexcept {
    return a > b ? a - b : b - a;
}

int RgbDistance(const uint8* a, const uint8* b) noexcept {
    int total = 0;
    for (usize channel = 0; channel < 3; ++channel) {
        total += ByteDifference(a[channel], b[channel]);
    }

    return total;
}

// 그리기 하나의 lane 머티리얼 선택 증가분이다.
struct LaneDelta {
    uint64 draws = 0;
    uint64 tints = 0;
    uint64 waits = 0;
    uint64 skipped = 0;
};

// root를 width×height 오프스크린 타깃에 머티리얼 시간 time으로 그려 RGBA를 읽고, 이 그리기의 lane
// 선택 증가분을 delta에 둔다(보관 표면 pass 포함 — GalleryCapture와 같은 길).
Result<void> RenderCapture(Allocator& allocator, UiRenderer& renderer,
                           const SharedPtr<Element>& root, uint32 width, uint32 height, float time,
                           Array<uint8>& rgba, LaneDelta& delta,
                           LinearColor clear = MaterialClear) noexcept {
    const UiLaneRenderer::Stats before =
        LaneStatistics != nullptr ? LaneStatistics->Statistics() : UiLaneRenderer::Stats{};
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(root);
    ROCKS_ON_SCOPE_EXIT {
        app.SetRoot({});
    };
    clock.Advance(MaterialFrameSeconds);
    app.BeginFrame();
    const Vec2 size(static_cast<float>(width), static_cast<float>(height));
    if (auto arranged = app.PrepareLayout(Geometry::Root(size, {}), 1); !arranged) {
        return arranged;
    }

    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    SurfaceRecorder surfaces(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    buffer.SetMaterialTime({time, FixedRealTime, 0.0f});
    if (auto recorded = surfaces.Record(root, 0, width, height, buffer); !recorded) {
        return Result<void>::Failure(recorded.Error());
    }

    auto cache = app.UpdateArrangedPaintCache();
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    DrawBatch batch(allocator);
    if (auto updated = batch.Update(*cache.Value()); !updated) {
        return Result<void>::Failure(updated.Error());
    }

    auto read = DrawAndCapture(renderer, buffer, target.Value(), width, height, clear, batch, rgba);
    if (read && rgba.Size() != static_cast<usize>(width) * height * MaterialRgbaBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (read && LaneStatistics != nullptr) {
        const UiLaneRenderer::Stats& after = LaneStatistics->Statistics();
        delta = {after.materialDraws - before.materialDraws,
                 after.materialTints - before.materialTints,
                 after.materialWaits - before.materialWaits,
                 after.commandsSkipped - before.commandsSkipped};
    }

    return read;
}

void LogDelta(const LaneDelta& delta) noexcept {
    Log::Error(LogUiMaterialSelfTest,
               "UI material draw choices changed by {Draws} drawn, {Tints} tint, {Waits} waiting, "
               "{Skipped} skipped",
               delta.draws, delta.tints, delta.waits, delta.skipped);
}

// RenderCapture에 판정을 더한다: material이면 이 그리기에서 머티리얼 명령이 자기·대체 머티리얼로
// 하나 이상 그려지고, 어느 그리기든 tint·기다림·건너뜀이 늘지 않아야 한다(검정·tint가 판정을 거짓
// 통과하지 않게). 어기면 NotReady다.
Result<void> RenderElement(Allocator& allocator, UiRenderer& renderer,
                           const SharedPtr<Element>& root, uint32 width, uint32 height, float time,
                           bool material, Array<uint8>& rgba) noexcept {
    LaneDelta delta;
    auto read = RenderCapture(allocator, renderer, root, width, height, time, rgba, delta);
    if (read && LaneStatistics != nullptr &&
        ((material && delta.draws == 0) || delta.tints != 0 || delta.waits != 0 ||
         delta.skipped != 0)) {
        LogDelta(delta);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return read;
}

// 머티리얼 명령 하나를 그려 lane 선택이 정확히 draws·tints개이고 기다림·건너뜀이 없는지 본다.
bool RenderExpect(Allocator& allocator, UiRenderer& renderer, const SharedPtr<Element>& root,
                  uint64 draws, uint64 tints, Array<uint8>& rgba,
                  LinearColor clear = MaterialClear) noexcept {
    LaneDelta delta;
    if (!RenderCapture(allocator, renderer, root, BarWidth, BarHeight, 0, rgba, delta, clear)) {
        return false;
    }

    if (delta.draws != draws || delta.tints != tints || delta.waits != 0 || delta.skipped != 0) {
        LogDelta(delta);
        return false;
    }

    return true;
}

// 타깃을 채우는 Image다(Image의 원하는 크기는 brush imageSize다 — 여기서 타깃 크기로 둔다). brush가
// 있으면 그 MaterialBrush로, 없으면 base.material로 그린다.
Result<SharedPtr<Image>> MakeMaterialImage(Allocator& allocator,
                                           const SharedPtr<MaterialBrush>& brush,
                                           Brush base = {}) noexcept {
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    if (!image) {
        return image;
    }

    base.imageSize = {static_cast<float>(BarWidth), static_cast<float>(BarHeight)};
    if (auto set = image.Value()->SetBrush(base); !set) {
        return Result<SharedPtr<Image>>::Failure(set.Error());
    }

    if (brush) {
        image.Value()->SetMaterialBrush(brush);
    }

    return image;
}

// material id 하나로 그리는 Image다(MaterialBrush 없이 Brush.material — 정적 머티리얼).
Result<SharedPtr<Image>> MakeIdImage(Allocator& allocator, UiMaterialId material) noexcept {
    Brush base;
    base.material = material;
    return MakeMaterialImage(allocator, {}, base);
}

// 두 색 띠를 담은 OffscreenLayer다(effect가 null이면 tint 없는 일반 합성).
Result<SharedPtr<OffscreenLayer>> MakeBands(Allocator& allocator,
                                            const SharedPtr<MaterialBrush>& effect) noexcept {
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto bands = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto left = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto right = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!layer || !bands || !left || !right) {
        return Result<SharedPtr<OffscreenLayer>>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = left.Value()->Construct({.brush = Brush::RoundedBox(RippleLeft, 0)});
    if (built) {
        built = right.Value()->Construct({.brush = Brush::RoundedBox(RippleRight, 0)});
    }

    if (built) {
        built = bands.Value()->TryAddSlot(left.Value(), {.rule = StackSizeRule::Fill, .weight = 1});
    }

    if (built) {
        built =
            bands.Value()->TryAddSlot(right.Value(), {.rule = StackSizeRule::Fill, .weight = 1});
    }

    if (built) {
        built = layer.Value()->Construct({.content = bands.Value(), .effectMaterial = effect});
    }

    if (!built) {
        return Result<SharedPtr<OffscreenLayer>>::Failure(built.Error());
    }

    return layer;
}

int VerifyGradient(Allocator& allocator, UiRenderer& renderer,
                   gallery::GalleryMaterials& materials) noexcept {
    auto brush = materials.MakeBrush(gallery::GalleryMaterial::TimeGradient);
    auto image = brush ? MakeMaterialImage(allocator, brush.Value())
                       : Result<SharedPtr<Image>>::Failure(brush.Error());
    if (!image) {
        return Fail("time gradient brush");
    }

    Array<uint8> first(allocator);
    Array<uint8> second(allocator);
    if (!RenderElement(allocator, renderer, image.Value(), BarWidth, BarHeight, GradientFirstTime,
                       true, first) ||
        !RenderElement(allocator, renderer, image.Value(), BarWidth, BarHeight, GradientSecondTime,
                       true, second)) {
        return Fail("time gradient draw");
    }

    const int change = RgbDistance(Pixel(first, BarWidth, BarMiddleX, BarMiddleY),
                                   Pixel(second, BarWidth, BarMiddleX, BarMiddleY));
    if (change < GradientMinimumChange) {
        const uint8* a = Pixel(first, BarWidth, BarMiddleX, BarMiddleY);
        const uint8* b = Pixel(second, BarWidth, BarMiddleX, BarMiddleY);
        Log::Error(LogUiMaterialSelfTest,
                   "Time gradient changed by {Change} between t = 0 ({R0}, {G0}, {B0}, {A0}) and "
                   "1 ({R1}, {G1}, {B1}, {A1})",
                   change, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
        return Fail("material time does not move the gradient");
    }

    return 0;
}

int VerifyProgress(Allocator& allocator, UiRenderer& renderer, gallery::GalleryMaterials& materials,
                   NamePool& names) noexcept {
    auto brush = materials.MakeBrush(gallery::GalleryMaterial::Progress);
    auto name = names.TryIntern(ProgressName);
    auto slot = brush && name ? brush.Value()->FindSlot(name.Value())
                              : Result<uint32>::Failure(ErrorCode::NotFound);
    auto image = slot ? MakeMaterialImage(allocator, brush.Value())
                      : Result<SharedPtr<Image>>::Failure(slot.Error());
    if (!image) {
        return Fail("progress brush or Progress parameter");
    }

    Array<uint8> below(allocator);
    Array<uint8> above(allocator);
    if (!brush.Value()->SetScalar(slot.Value(), ProgressBelow) ||
        !RenderElement(allocator, renderer, image.Value(), BarWidth, BarHeight, 0, true, below) ||
        !brush.Value()->SetScalar(slot.Value(), ProgressAbove) ||
        !RenderElement(allocator, renderer, image.Value(), BarWidth, BarHeight, 0, true, above)) {
        return Fail("progress draw");
    }

    const uint8 backgroundGreen = Pixel(below, BarWidth, BarMiddleX, BarMiddleY)[1];
    const uint8 fillGreen = Pixel(above, BarWidth, BarMiddleX, BarMiddleY)[1];
    if (backgroundGreen > ProgressBackgroundMaxGreen ||
        backgroundGreen < ProgressBackgroundMinGreen || fillGreen < ProgressFillMinGreen) {
        Log::Error(LogUiMaterialSelfTest,
                   "Progress middle green: {Below} at Progress 0.25, {Above} at Progress 0.75",
                   backgroundGreen, fillGreen);
        return Fail("Progress parameter does not move the fill edge");
    }

    return 0;
}

int VerifyRipple(Allocator& allocator, UiRenderer& renderer, gallery::GalleryMaterials& materials,
                 NamePool& names) noexcept {
    auto brush = materials.MakeBrush(gallery::GalleryMaterial::RetainerRipple);
    auto name = names.TryIntern(StrengthName);
    auto slot = brush && name ? brush.Value()->FindSlot(name.Value())
                              : Result<uint32>::Failure(ErrorCode::NotFound);
    auto plain = MakeBands(allocator, {});
    auto rippled = slot ? MakeBands(allocator, brush.Value())
                        : Result<SharedPtr<OffscreenLayer>>::Failure(slot.Error());
    if (!plain || !rippled) {
        return Fail("retainer layers or Strength parameter");
    }

    Array<uint8> reference(allocator);
    Array<uint8> still(allocator);
    Array<uint8> moved(allocator);
    if (!RenderElement(allocator, renderer, plain.Value(), RippleWidth, RippleHeight, 0, false,
                       reference) ||
        !brush.Value()->SetScalar(slot.Value(), 0.0f) ||
        !RenderElement(allocator, renderer, rippled.Value(), RippleWidth, RippleHeight, 0, true,
                       still)) {
        return Fail("retainer draw");
    }

    // 그리기 뒤에는 표면이 해제되어 칸이 비었다 — 여기서는 Surface 파라미터를 찾았는지만 본다(표면
    // 샘플은 아래 픽셀이 증명한다).
    if (!rippled.Value()->IsEffectBound()) {
        return Fail("retainer effect material did not find its Surface parameter");
    }

    // Strength 0은 표면을 그대로 옮긴다 — premultiplied 표면 + AlphaComposite가 일반 합성과 같다.
    for (usize i = 0; i < reference.Size(); ++i) {
        const int difference = ByteDifference(reference[i], still[i]);
        if (difference > RippleIdentityTolerance) {
            Log::Error(LogUiMaterialSelfTest,
                       "Retainer effect with Strength 0 differs by {Difference} at byte {Index}",
                       difference, i);
            return Fail("retainer effect at Strength 0 is not the plain composite");
        }
    }

    if (!brush.Value()->SetScalar(slot.Value(), RippleStrength) ||
        !RenderElement(allocator, renderer, rippled.Value(), RippleWidth, RippleHeight, 0, true,
                       moved)) {
        return Fail("retainer ripple draw");
    }

    // 탐침은 오른쪽 주황 띠를 읽고(표면을 밀어 샘플한다), 대조 행은 그대로다(다른 색 — tint·대체
    // 머티리얼 — 이 아니다).
    const uint8* probe = Pixel(moved, RippleWidth, RippleProbeX, RippleProbeY);
    const int change =
        RgbDistance(Pixel(reference, RippleWidth, RippleProbeX, RippleProbeY), probe);
    const int control = RgbDistance(Pixel(reference, RippleWidth, RippleProbeX, RippleControlY),
                                    Pixel(moved, RippleWidth, RippleProbeX, RippleControlY));
    if (change < RippleMinimumChange || probe[0] < RippleOrangeMinRed ||
        probe[2] > RippleOrangeMaxBlue || control > RippleIdentityTolerance * 3) {
        Log::Error(LogUiMaterialSelfTest,
                   "Retainer ripple probe ({R}, {G}, {B}) changed by {Change}, control row by "
                   "{Control}",
                   probe[0], probe[1], probe[2], change, control);
        return Fail("retainer ripple does not displace the surface");
    }

    return 0;
}

// 갤러리 머티리얼 desc 사본이다(형식 표·텍스처 칸을 고칠 수 있게 소유한다).
struct DescCopy {
    explicit DescCopy(Allocator& allocator) noexcept : textures(allocator), formats(allocator) {
    }

    Array<UiTextureId> textures;
    Array<material::MaterialFormatArtifact> formats;
    UiMaterialDesc desc;
};

// material의 desc 사본을 만든다. corrupt면 (형식, 품질) 표가 모두 범위 밖 artifact를 가리킨다(쿠킹
// 데이터 손상 — 표 판정 Skip(Failed)).
Result<void> CopyDesc(Allocator& allocator, const Material* material, bool corrupt,
                      DescCopy& copy) noexcept {
    if (material == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto made = gallery::MakeGalleryMaterialDesc(*material, copy.textures, copy.desc); !made) {
        return made;
    }

    if (!corrupt) {
        return Result<void>::Success();
    }

    const uint32 outOfRange = static_cast<uint32>(copy.desc.artifacts.Size());
    for (const material::MaterialFormatArtifact& entry : copy.desc.formatArtifacts) {
        if (auto added = copy.formats.TryEmplaceBack(allocator); !added) {
            return Result<void>::Failure(added.Error());
        }

        material::MaterialFormatArtifact& broken = copy.formats.Last();
        if (auto appended = broken.formatId.TryAppend(entry.formatId.View()); !appended) {
            return appended;
        }

        broken.quality = entry.quality;
        broken.artifact = outOfRange;
    }

    copy.desc.formatArtifacts = copy.formats.View();
    return Result<void>::Success();
}

bool SamePixels(const Array<uint8>& a, const Array<uint8>& b, StringView step) noexcept {
    for (usize i = 0; i < a.Size() && i < b.Size(); ++i) {
        if (a[i] != b[i]) {
            Log::Error(LogUiMaterialSelfTest,
                       "{Step}: byte {Index} is {Value}, the default material drew {Expected}",
                       step, i, b[i], a[i]);
            return false;
        }
    }

    return a.Size() == b.Size();
}

bool IsTint(const Array<uint8>& rgba) noexcept {
    const uint8* pixel = Pixel(rgba, BarWidth, BarMiddleX, BarMiddleY);
    if (pixel[1] >= TintMinGreen && pixel[0] <= TintMaxRedBlue && pixel[2] <= TintMaxRedBlue) {
        return true;
    }

    Log::Error(LogUiMaterialSelfTest, "Tint pixel is ({R}, {G}, {B}), expected brush tint green",
               pixel[0], pixel[1], pixel[2]);
    return false;
}

// LUT Noise 머티리얼이 내장 팩 noise 텍스처로 그려지는지다(41.17절 7항 — tint·로그 없이 색이
// 흩어짐).
int VerifyNoise(Allocator& allocator, UiRenderer& renderer,
                gallery::GalleryMaterials& materials) noexcept {
    auto brush = materials.MakeBrush(gallery::GalleryMaterial::Noise);
    auto image = brush ? MakeMaterialImage(allocator, brush.Value())
                       : Result<SharedPtr<Image>>::Failure(brush.Error());
    if (!image) {
        return Fail("noise brush");
    }

    // 앞 판정이 그린 머티리얼(LUT Noise 없음)의 파이프라인에는 noise slot이 없어야 한다(셰이더가
    // 쓰지 않는 자원을 지운다는 41.17절 4항 가정).
    if (LaneStatistics != nullptr && LaneStatistics->MaterialDiagnostics().noisePipelines != 0) {
        Log::Error(LogUiMaterialSelfTest,
                   "{Count} UI material pipelines without LUT noise have noise texture slots",
                   LaneStatistics->MaterialDiagnostics().noisePipelines);
        return Fail("materials without LUT noise bind noise textures");
    }

    LogCounts before;
    Array<uint8> rgba(allocator);
    if (!ReadLogs(before) ||
        !RenderElement(allocator, renderer, image.Value(), BarWidth, BarHeight, 0, true, rgba) ||
        !ExpectLogs(before, 0, 0, "noise LUT material")) {
        return Fail("noise LUT material draw");
    }

    if (LaneStatistics != nullptr && LaneStatistics->MaterialDiagnostics().noisePipelines == 0) {
        return Fail("the noise LUT material pipeline has no noise texture slots");
    }

    // 고정 픽셀이 기준 값(내장 팩 내용·filter가 맞을 때 잰 값)과 오차 안인지다. 엉뚱한 텍스처나
    // filter가 바뀌어도 색이 흩어질 수 있어 범위만으로는 모자라다.
    bool matches = true;
    for (const NoiseProbe& probe : NoiseProbes) {
        const uint8* pixel = Pixel(rgba, BarWidth, probe.x, probe.y);
        if (ByteDifference(pixel[0], probe.r) > NoiseProbeTolerance ||
            ByteDifference(pixel[1], probe.g) > NoiseProbeTolerance ||
            ByteDifference(pixel[2], probe.b) > NoiseProbeTolerance) {
            Log::Error(LogUiMaterialSelfTest,
                       "Noise LUT pixel ({X}, {Y}) is ({R}, {G}, {B}), expected ({ER}, {EG}, {EB})",
                       probe.x, probe.y, pixel[0], pixel[1], pixel[2], probe.r, probe.g, probe.b);
            matches = false;
        }
    }

    if (!matches) {
        return Fail("noise LUT material pixels differ from the reference");
    }

    int lowest = MaxRgbSum;
    int highest = 0;
    for (uint32 y = 0; y < BarHeight; ++y) {
        for (uint32 x = 0; x < BarWidth; ++x) {
            const uint8* pixel = Pixel(rgba, BarWidth, x, y);
            const int sum = pixel[0] + pixel[1] + pixel[2];
            lowest = sum < lowest ? sum : lowest;
            highest = sum > highest ? sum : highest;
        }
    }

    if (highest - lowest < NoiseMinimumRange) {
        Log::Error(LogUiMaterialSelfTest, "Noise LUT bar RGB sums span {Lowest}..{Highest}", lowest,
                   highest);
        return Fail("noise LUT material does not vary across the bar");
    }

    Log::Info(LogUiMaterialSelfTest,
              "Noise LUT bar RGB sums span {Lowest}..{Highest} (minimum {Min})", lowest, highest,
              NoiseMinimumRange);
    return 0;
}

// 기본 머티리얼 대체·텍스처 실패 대체·tint와 로그 한 번(41.15절 b7b2 4항 앞 셋).
int VerifyFallbackChoices(Allocator& allocator, LaneUiRenderer& renderer,
                          gallery::GalleryMaterials& materials) noexcept {
    const UiMaterialId defaultId = materials.DefaultMaterial();
    DescCopy broken(allocator);
    DescCopy missing(allocator);
    if (defaultId.IsNull() ||
        !CopyDesc(allocator, materials.Find(gallery::GalleryMaterial::TimeGradient), true,
                  broken) ||
        !CopyDesc(allocator, materials.Find(gallery::GalleryMaterial::RetainerRipple), false,
                  missing) ||
        missing.textures.IsEmpty()) {
        return Fail("default material or gallery desc copies");
    }

    // 텍스처 실패 사본: 첫 칸(Surface 기본값 자리표시)에 해제된 텍스처를 넣는다.
    auto released = renderer.CreateRenderTarget(ReleasedTextureSize, ReleasedTextureSize,
                                                UiTextureSampling::Image);
    if (!released) {
        return Fail("released texture");
    }

    renderer.ReleaseTexture(released.Value());
    missing.textures[0] = released.Value();
    LogCounts before;
    if (!ReadLogs(before)) {
        return Fail("UI render logs could not be flushed");
    }

    auto brokenBrush = MaterialBrush::TryCreate(renderer, broken.desc, allocator);
    auto missingBrush = MaterialBrush::TryCreate(renderer, missing.desc, allocator);
    auto defaultImage = MakeIdImage(allocator, defaultId);
    if (!brokenBrush || !missingBrush || !defaultImage) {
        return Fail("fallback brushes");
    }

    auto brokenImage = MakeMaterialImage(allocator, brokenBrush.Value());
    auto missingImage = MakeMaterialImage(allocator, missingBrush.Value());
    if (!brokenImage || !missingImage) {
        return Fail("fallback images");
    }

    // 손상·텍스처 실패 머티리얼은 기본 머티리얼로 그린다 — id를 직접 그린 것과 같은 픽셀이다.
    // 기본 머티리얼 그림은 바탕을 덮은 불투명 검정이고, 손상 전 그라디언트(자기 머티리얼)와 다르다.
    Array<uint8> reference(allocator);
    Array<uint8> drawn(allocator);
    Array<uint8> own(allocator);
    auto ownBrush = materials.MakeBrush(gallery::GalleryMaterial::TimeGradient);
    auto ownImage = ownBrush ? MakeMaterialImage(allocator, ownBrush.Value())
                             : Result<SharedPtr<Image>>::Failure(ownBrush.Error());
    if (!ownImage ||
        !RenderExpect(allocator, renderer, ownImage.Value(), 1, 0, own, DefaultMaterialClear) ||
        !RenderExpect(allocator, renderer, defaultImage.Value(), 1, 0, reference,
                      DefaultMaterialClear)) {
        return Fail("default material reference draw");
    }

    const uint8* middle = Pixel(reference, BarWidth, BarMiddleX, BarMiddleY);
    bool opaqueBlack = true;
    for (usize channel = 0; channel < MaterialRgbaBytes; ++channel) {
        opaqueBlack =
            opaqueBlack && ByteDifference(middle[channel], DefaultMaterialPixel[channel]) <=
                               DefaultMaterialTolerance;
    }

    if (!opaqueBlack ||
        RgbDistance(middle, Pixel(own, BarWidth, BarMiddleX, BarMiddleY)) < DefaultMinimumChange) {
        Log::Error(LogUiMaterialSelfTest,
                   "Default material middle pixel is ({R}, {G}, {B}, {A}), expected opaque black "
                   "that differs from the gradient",
                   middle[0], middle[1], middle[2], middle[3]);
        return Fail("default material reference is not distinguishable");
    }

    if (!RenderExpect(allocator, renderer, brokenImage.Value(), 1, 0, drawn,
                      DefaultMaterialClear) ||
        !SamePixels(reference, drawn, "corrupt material")) {
        return Fail("corrupt material does not draw as the default material");
    }

    if (!RenderExpect(allocator, renderer, missingImage.Value(), 1, 0, drawn,
                      DefaultMaterialClear) ||
        !SamePixels(reference, drawn, "released texture material")) {
        return Fail("material with a released texture does not draw as the default material");
    }

    // 표 Warning이 머티리얼마다 한 번(손상·텍스처 실패)이고 lane 로그는 없다.
    if (!ExpectLogs(before, 2, 0, "default material fallback")) {
        return Fail("default material fallback logs");
    }

    // 기본 머티리얼이 없으면 손상 머티리얼은 brush tint다 — lane Error는 처음 한 번이다.
    const usize tintReports = renderer.LaneRenderer().MaterialDiagnostics().tintReports;
    Brush tinted;
    tinted.tint = FallbackTint;
    auto tintImage = MakeMaterialImage(allocator, brokenBrush.Value(), tinted);
    if (!tintImage || !renderer.SetDefaultMaterial(NoUiMaterial)) {
        return Fail("tint setup");
    }

    // 되돌리기 결과는 뒤 판정(VerifyMaterialCache)이 기본 머티리얼로 그려 확인한다.
    ROCKS_ON_SCOPE_EXIT {
        (void)renderer.SetDefaultMaterial(defaultId);
    };
    if (!ReadLogs(before)) {
        return Fail("UI render logs could not be flushed");
    }

    for (int pass = 0; pass < 2; ++pass) {
        if (!RenderExpect(allocator, renderer, tintImage.Value(), 0, 1, drawn) || !IsTint(drawn)) {
            return Fail("material without a default draws as its tint");
        }
    }

    if (!ExpectLogs(before, 0, 1, "tint") ||
        renderer.LaneRenderer().MaterialDiagnostics().tintReports != tintReports + 1) {
        return Fail("tint is reported once per material");
    }

    return 0;
}

// 모르는 id의 Warning 한 번·GPU 상태 정리·모양별 파이프라인(41.15절 b7b2 4항 뒤 셋).
int VerifyMaterialCache(Allocator& allocator, LaneUiRenderer& renderer,
                        gallery::GalleryMaterials& materials) noexcept {
    const UiLaneRenderer& lane = renderer.LaneRenderer();
    auto defaultImage = MakeIdImage(allocator, materials.DefaultMaterial());
    Array<uint8> drawn(allocator);
    if (!defaultImage || !RenderExpect(allocator, renderer, defaultImage.Value(), 1, 0, drawn)) {
        return Fail("cache warm-up draw");
    }

    // 새 id를 그리면 GPU 상태가 하나 늘고, 해제 뒤 다음 그림이 놓는다.
    const usize states = lane.MaterialDiagnostics().gpuStates;
    {
        auto fresh = materials.MakeBrush(gallery::GalleryMaterial::TimeGradient);
        auto image = fresh ? MakeMaterialImage(allocator, fresh.Value())
                           : Result<SharedPtr<Image>>::Failure(fresh.Error());
        if (!image || !RenderExpect(allocator, renderer, image.Value(), 1, 0, drawn) ||
            lane.MaterialDiagnostics().gpuStates != states + 1) {
            return Fail("a new material adds one GPU state");
        }
    }

    if (!RenderExpect(allocator, renderer, defaultImage.Value(), 1, 0, drawn) ||
        lane.MaterialDiagnostics().gpuStates != states) {
        Log::Error(LogUiMaterialSelfTest, "GPU states {Now} after release, {Before} before",
                   lane.MaterialDiagnostics().gpuStates, states);
        return Fail("a released material keeps its GPU state");
    }

    // 모르는 id(해제한 id)는 기본 머티리얼로 그리고 Warning은 처음 한 번이다.
    UiMaterialId releasedId = NoUiMaterial;
    {
        auto temporary = materials.MakeBrush(gallery::GalleryMaterial::TimeGradient);
        if (!temporary) {
            return Fail("temporary material");
        }

        releasedId = temporary.Value()->Id();
    }

    auto unknownImage = MakeIdImage(allocator, releasedId);
    const usize unknownReports = lane.MaterialDiagnostics().unknownReports;
    LogCounts before;
    if (!unknownImage || !ReadLogs(before)) {
        return Fail("unknown material image");
    }

    for (int pass = 0; pass < 2; ++pass) {
        if (!RenderExpect(allocator, renderer, unknownImage.Value(), 1, 0, drawn)) {
            return Fail("unknown material draws as the default material");
        }
    }

    if (!ExpectLogs(before, 1, 0, "unknown material") ||
        lane.MaterialDiagnostics().unknownReports != unknownReports + 1) {
        return Fail("unknown material is reported once");
    }

    // 같은 id를 둥근 상자 모양으로 그리면 파이프라인이 하나 늘고, 다시 그리면 늘지 않는다.
    auto kept = materials.MakeBrush(gallery::GalleryMaterial::TimeGradient);
    auto plain = kept ? MakeMaterialImage(allocator, kept.Value())
                      : Result<SharedPtr<Image>>::Failure(kept.Error());
    auto rounded = kept ? MakeMaterialImage(allocator, kept.Value(),
                                            Brush::RoundedBox({1, 1, 1, 1}, RoundedShapeRadius))
                        : Result<SharedPtr<Image>>::Failure(kept.Error());
    if (!plain || !rounded || !RenderExpect(allocator, renderer, plain.Value(), 1, 0, drawn)) {
        return Fail("shape pipeline images");
    }

    const usize pipelines = lane.MaterialDiagnostics().pipelines;
    for (int pass = 0; pass < 2; ++pass) {
        if (!RenderExpect(allocator, renderer, rounded.Value(), 1, 0, drawn) ||
            lane.MaterialDiagnostics().pipelines != pipelines + 1) {
            Log::Error(LogUiMaterialSelfTest,
                       "Pipelines {Now} after rounded draw {Pass}, {Before} "
                       "before",
                       lane.MaterialDiagnostics().pipelines, pass, pipelines);
            return Fail("rounded box shape adds one pipeline");
        }
    }

    if (lane.MaterialDiagnostics().failedPipelines != 0) {
        return Fail("a material pipeline failed");
    }

    return 0;
}

// 코드로 만든 UI 머티리얼 desc다(artifact 하나 — UserInterface·Unlit traits, 상수 float4 하나
// — 41.15절 b7b2 5항, UiRender 표 시험의 TestMaterial과 같은 모양).
struct CodeMaterial {
    explicit CodeMaterial(Allocator& allocator) noexcept
        : artifacts(allocator), formats(allocator) {
    }

    Result<void> Build(Allocator& allocator, StringView formatId) noexcept {
        material::MaterialShaderTraits traits(allocator);
        traits.domain = MaterialDomain::UserInterface;
        traits.minimumTier = material::MaterialCapabilityTier::Mobile;
        traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
        if (auto added = artifacts.TryEmplaceBack(allocator); !added) {
            return Result<void>::Failure(added.Error());
        }

        material::MaterialArtifact& artifact = artifacts.Last();
        if (!material::WriteMaterialShaderTraits(traits, artifact.traits)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        artifact.shaderSetId.bytes[0] = FallbackShaderSetByte;
        artifact.floatVectors = 1;
        material::MaterialConstantInstruction constant;
        constant.op = material::MaterialConstantOp::Constant;
        constant.components = 1;
        uint32 bits = 0;
        platform::MemoryCopy(&bits, &FallbackConstant, sizeof(bits));
        constant.immediates[0] = bits;
        material::MaterialConstantSlot slot;
        slot.vector = 0;
        slot.components = 1;
        slot.instruction = 0;
        if (!artifact.program.TryPushBack(constant) || !artifact.constants.TryPushBack(slot)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto added = formats.TryEmplaceBack(allocator); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto appended = formats.Last().formatId.TryAppend(formatId); !appended) {
            return appended;
        }

        desc.artifacts = artifacts.View();
        desc.formatArtifacts = formats.View();
        return Result<void>::Success();
    }

    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formats;
    UiMaterialDesc desc;
};

// 진단 판정 동안 sink를 붙이고 lane 통계를 가리킨다(소멸이 뗀다).
class DiagnosticScope {
public:
    DiagnosticScope(LaneUiRenderer& renderer, LogSystem* logs) noexcept {
        LaneStatistics = &renderer.LaneRenderer();
        if (logs != nullptr && logs->AddSink(counter_)) {
            RenderLogSystem = logs;
            RenderLogs = &counter_;
        }
    }

    ~DiagnosticScope() noexcept {
        if (RenderLogSystem != nullptr) {
            (void)RenderLogSystem->Flush(LogFlushTimeoutMilliseconds);
            if (auto removed = RenderLogSystem->RemoveSink(counter_); !removed) {
                Log::Error(LogUiMaterialSelfTest,
                           "The UI render log counter could not be removed "
                           "({Error})",
                           ErrorCodeName(removed.Error()));
            }
        }

        RenderLogSystem = nullptr;
        RenderLogs = nullptr;
        LaneStatistics = nullptr;
    }

    DiagnosticScope(const DiagnosticScope&) = delete;
    DiagnosticScope& operator=(const DiagnosticScope&) = delete;

    bool HasLogs() const noexcept {
        return RenderLogs != nullptr;
    }

private:
    UiRenderLogCounter counter_;
};

} // namespace

int VerifyUiMaterialPixels(Allocator& allocator, LaneUiRenderer& renderer,
                           gallery::GalleryMaterials& materials, LogSystem* logs) noexcept {
    const DiagnosticScope scope(renderer, logs);
    NamePool* names = materials.Names();
    if (!materials.IsLoaded() || names == nullptr) {
        return Fail("gallery materials are not loaded");
    }

    if (!scope.HasLogs()) {
        return Fail("no log system to count UI render logs");
    }

    if (const int gradient = VerifyGradient(allocator, renderer, materials); gradient != 0) {
        return gradient;
    }

    if (const int progress = VerifyProgress(allocator, renderer, materials, *names);
        progress != 0) {
        return progress;
    }

    if (const int ripple = VerifyRipple(allocator, renderer, materials, *names); ripple != 0) {
        return ripple;
    }

    if (const int noise = VerifyNoise(allocator, renderer, materials); noise != 0) {
        return noise;
    }

    if (const int choices = VerifyFallbackChoices(allocator, renderer, materials); choices != 0) {
        return choices;
    }

    return VerifyMaterialCache(allocator, renderer, materials);
}

int VerifyUiMaterialFallback(Allocator& allocator, LaneUiRenderer& renderer,
                             LogSystem* logs) noexcept {
    const DiagnosticScope scope(renderer, logs);
    if (!scope.HasLogs()) {
        return Fail("no log system to count UI render logs");
    }

    // 머티리얼 없는 그림 하나로 판정 문맥(장치 형식)을 설치한다 — 첫 AddPasses가 설치한다.
    auto plain = MakeBands(allocator, {});
    Array<uint8> drawn(allocator);
    if (!plain || !RenderElement(allocator, renderer, plain.Value(), RippleWidth, RippleHeight, 0,
                                 false, drawn)) {
        return Fail("fallback warm-up draw");
    }

    const StringView formatId = renderer.LaneRenderer().Materials().Format().FormatId();
    CodeMaterial code(allocator);
    if (formatId.IsEmpty() || !code.Build(allocator, formatId)) {
        return Fail("code material for the device shader format");
    }

    const UiMaterialDiagnostics start = renderer.LaneRenderer().MaterialDiagnostics();
    LogCounts before;
    auto brush = MaterialBrush::TryCreate(renderer, code.desc, allocator);
    Brush tinted;
    tinted.tint = FallbackTint;
    auto image = brush ? MakeMaterialImage(allocator, brush.Value(), tinted)
                       : Result<SharedPtr<Image>>::Failure(brush.Error());
    if (!image || !ReadLogs(before)) {
        return Fail("code material brush");
    }

    // Project 집합이 없으면 Skip(NoProjectSet) → 기본 머티리얼 없음 → tint다. 엔진 쿠킹이 Project
    // 라이브러리를 붙였으면 코드 desc 묶음이 그 안에 없어 Skip(Incomplete) → tint다.
    for (int pass = 0; pass < 2; ++pass) {
        if (!RenderExpect(allocator, renderer, image.Value(), 0, 1, drawn) || !IsTint(drawn)) {
            return Fail("code material without its shader bundle draws as its tint");
        }
    }

    const UiMaterialDiagnostics end = renderer.LaneRenderer().MaterialDiagnostics();
    if (start.projectSet) {
        // 표 Warning(Incomplete) 한 번과 tint Error 한 번이다.
        if (!ExpectLogs(before, 1, 1, "incomplete code material") ||
            end.tintReports != start.tintReports + 1) {
            return Fail("incomplete code material is reported once");
        }

        return 0;
    }

    if (!ExpectLogs(before, start.noProjectReported ? 0 : 1, 0, "no project shader set") ||
        !end.noProjectReported) {
        return Fail("no project shader set is reported once");
    }

    return 0;
}

} // namespace rocks::ui
