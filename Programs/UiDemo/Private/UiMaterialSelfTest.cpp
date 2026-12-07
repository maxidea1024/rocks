#include "UiMaterialSelfTest.h"

#include "DemoCapture.h"

#include <UiRender/UiLaneRenderer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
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

constexpr StringView ProgressName = "Progress";
constexpr StringView StrengthName = "Strength";

// lane 머티리얼 선택 수다(읽기는 캡처를 기다린 뒤 — lane이 쉬는 동안이다). 렌더마다 증감을 단언하고
// 실패 진단에도 남긴다.
const UiLaneRenderer* LaneStatistics = nullptr;

int Fail(StringView step) noexcept {
    Log::Error(LogUiMaterialSelfTest, "UI material pixel self-test failed: {Step}", step);
    if (LaneStatistics != nullptr) {
        const UiLaneRenderer::Stats& stats = LaneStatistics->Statistics();
        Log::Error(
            LogUiMaterialSelfTest,
            "UI lane material commands so far: {Draws} drawn, {Tints} tint, {Waits} waiting, "
            "{Skipped} skipped",
            stats.materialDraws, stats.materialTints, stats.materialWaits, stats.commandsSkipped);
    }

    return UiMaterialPixelsFailed;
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

// root를 width×height 오프스크린 타깃에 머티리얼 시간 time으로 그려 RGBA를 읽는다(보관 표면 pass
// 포함 — GalleryCapture와 같은 길). material이면 이 그리기에서 머티리얼 명령이 자기·대체 머티리얼로
// 하나 이상 그려지고, 어느 그리기든 tint·기다림·건너뜀이 늘지 않아야 한다(검정·tint가 판정을 거짓
// 통과하지 않게). 어기면 NotReady다.
Result<void> RenderElement(Allocator& allocator, UiRenderer& renderer,
                           const SharedPtr<Element>& root, uint32 width, uint32 height, float time,
                           bool material, Array<uint8>& rgba) noexcept {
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

    auto read =
        DrawAndCapture(renderer, buffer, target.Value(), width, height, MaterialClear, batch, rgba);
    if (read && rgba.Size() != static_cast<usize>(width) * height * MaterialRgbaBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (read && LaneStatistics != nullptr) {
        const UiLaneRenderer::Stats& after = LaneStatistics->Statistics();
        const bool drew = !material || after.materialDraws > before.materialDraws;
        if (!drew || after.materialTints != before.materialTints ||
            after.materialWaits != before.materialWaits ||
            after.commandsSkipped != before.commandsSkipped) {
            Log::Error(LogUiMaterialSelfTest,
                       "UI material draw choices changed by {Draws} drawn, {Tints} tint, {Waits} "
                       "waiting, {Skipped} skipped",
                       after.materialDraws - before.materialDraws,
                       after.materialTints - before.materialTints,
                       after.materialWaits - before.materialWaits,
                       after.commandsSkipped - before.commandsSkipped);
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    return read;
}

// 타깃을 채우는 머티리얼 Image다(Image의 원하는 크기는 brush imageSize다).
Result<SharedPtr<Image>> MakeMaterialImage(Allocator& allocator,
                                           const SharedPtr<MaterialBrush>& brush) noexcept {
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    if (!image) {
        return image;
    }

    Brush filled;
    filled.imageSize = {static_cast<float>(BarWidth), static_cast<float>(BarHeight)};
    if (auto set = image.Value()->SetBrush(filled); !set) {
        return Result<SharedPtr<Image>>::Failure(set.Error());
    }

    image.Value()->SetMaterialBrush(brush);
    return image;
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

} // namespace

int VerifyUiMaterialPixels(Allocator& allocator, LaneUiRenderer& renderer,
                           gallery::GalleryMaterials& materials) noexcept {
    LaneStatistics = &renderer.LaneRenderer();
    ROCKS_ON_SCOPE_EXIT {
        LaneStatistics = nullptr;
    };
    NamePool* names = materials.Names();
    if (!materials.IsLoaded() || names == nullptr) {
        return Fail("gallery materials are not loaded");
    }

    if (const int gradient = VerifyGradient(allocator, renderer, materials); gradient != 0) {
        return gradient;
    }

    if (const int progress = VerifyProgress(allocator, renderer, materials, *names);
        progress != 0) {
        return progress;
    }

    return VerifyRipple(allocator, renderer, materials, *names);
}

} // namespace rocks::ui
