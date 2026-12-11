#include "AssetBrushSelfTest.h"

#include "DemoCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NamePool.h>
#include <Platform/Atomics.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogAssetBrushSelfTest{"UiDemo.AssetBrushSelfTest"};
constexpr int AssetBrushPixelsFailed = 247;
constexpr usize RgbaBytes = 4;
constexpr LinearColor CaptureClear{0, 0, 0, 1};
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr uint32 LogFlushTimeoutMilliseconds = 10000;
// 세는 로그 범주다(Image의 해석기 없음·얻기 실패, 해석기의 에셋 실패).
constexpr StringView ImageLogCategory = "UiFramework.Image";
constexpr StringView ResolverLogCategory = "UiWorld.AssetBrushes";
// 유리 모양 에셋 Warning 범주다(따로 센다 — 197은 한 번을 기대한다).
constexpr StringView GlassLogCategory = "UiFramework.Glass";

// T_UiSample(GalleryContent/Sources/UiSample.png): 64×64, 사분면 가운데를 읽는다.
constexpr uint32 SampleSide = 64;
constexpr uint32 SampleNear = 16;
constexpr uint32 SampleFar = 48;
// BC 블록 압축·sRGB 변환 허용 오차(채널마다)다.
constexpr int SampleTolerance = 24;
constexpr uint8 SampleRed[3] = {255, 0, 0};
constexpr uint8 SampleGreen[3] = {0, 255, 0};
constexpr uint8 SampleBlue[3] = {0, 0, 255};
constexpr uint8 SampleWhite[3] = {255, 255, 255};

// M_UiProgress 막대다(UiMaterialSelfTest의 진행 막대 판정과 같은 문턱).
constexpr uint32 BarWidth = 64;
constexpr uint32 BarHeight = 16;
constexpr uint32 BarRow = 8;
// 기본 Progress 0.5: 왼쪽 끝(x 8)은 채움, 오른쪽 끝(x 56)은 바탕이다.
constexpr uint32 BarFilledX = 8;
constexpr uint32 BarBackgroundX = 56;
// 동적 Progress 0.25면 x 24(3/8)가 바탕이 된다(정적 0.5에서는 채움).
constexpr uint32 BarProbeX = 24;
constexpr float DynamicProgress = 0.25f;
constexpr StringView ProgressName = "Progress";
constexpr uint8 FillMinGreen = 170;
constexpr uint8 BackgroundMaxGreen = 140;

// 쿠킹 없는 경로의 Image 크기·키다(해석기가 없어 아무것도 그리지 않는다).
constexpr uint32 MissingSide = 32;
constexpr UiAssetKey MissingKey{Guid{0xAB4B, 1}};

// 텍스처 거리장 유리 self-test 실패 코드다(Docs/Design/UiToolkit 43.8절 16 — 190–194는
// VerifyGlassField).
enum GlassAssetFailure : int {
    GlassAssetDrawFailed = 195,
    GlassAssetShapeWrong = 196,
    GlassAssetPlainDrawn = 197
};

// 유리 장면: T_UiSample을 96 x 96으로 늘린 배경 위에 같은 크기 유리 하나다. 물방울(128 그림)은
// 0.75배라 둥근 몸통이 가운데 (48, 60)·반경 31.5다.
constexpr uint32 GlassAssetSide = 96;
// 바깥 검사 자리: 사각형 모서리와 몸통 왼쪽 경계(x 16.5) 밖 4.5다.
constexpr uint32 GlassCornerX = 2;
constexpr uint32 GlassCornerY = 2;
constexpr uint32 GlassOutsideX = 12;
// 안쪽 검사 자리: 몸통 가운데 근처와 왼쪽 경계 안 3.5다.
constexpr uint32 GlassInsideX = 40;
constexpr uint32 GlassInsideEdgeX = 20;
constexpr uint32 GlassBodyY = 60;
// 원본 그대로로 볼 채널당 허용 차와, 유리가 그렸다고 볼 세 채널 차 합의 하한(기본 스타일 색조
// 8% 흰색만으로 약 40)이다.
constexpr int GlassOriginalSlack = 2;
constexpr int GlassChangedMinimum = 12;

// Image·해석기 범주의 Warning·Error와 유리 범주 Warning을 센다.
class AssetLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == GlassLogCategory && event.level == LogLevel::Warning) {
            (void)glassWarnings.FetchAdd<platform::MemoryOrder::Relaxed>(1);
        }

        if (event.category == ImageLogCategory || event.category == ResolverLogCategory) {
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
    platform::Atomic<uint32> glassWarnings{0};
};

// 판정 동안 sink를 붙인다.
class CounterScope {
public:
    explicit CounterScope(LogSystem* logs) noexcept : logs_(logs) {
        attached_ = logs_ != nullptr && static_cast<bool>(logs_->AddSink(counter_));
    }

    ~CounterScope() noexcept {
        if (!attached_) {
            return;
        }

        (void)logs_->Flush(LogFlushTimeoutMilliseconds);
        if (auto removed = logs_->RemoveSink(counter_); !removed) {
            Log::Error(LogAssetBrushSelfTest,
                       "The asset brush log counter could not be removed ({Error})",
                       ErrorCodeName(removed.Error()));
        }
    }

    CounterScope(const CounterScope&) = delete;
    CounterScope& operator=(const CounterScope&) = delete;

    bool IsAttached() const noexcept {
        return attached_;
    }

    // 지금까지의 Warning·Error 수다(출력이 sink에 닿을 때까지 기다린다). 기다림이 끝나지 않으면
    // 거짓이다.
    bool Read(uint32& warnings, uint32& errors) noexcept {
        if (!attached_ || !logs_->Flush(LogFlushTimeoutMilliseconds)) {
            return false;
        }

        warnings = counter_.warnings.Load<platform::MemoryOrder::Acquire>();
        errors = counter_.errors.Load<platform::MemoryOrder::Acquire>();
        return true;
    }

    // 지금까지의 유리 Warning 수다(Read와 같이 기다린다).
    bool ReadGlass(uint32& glassWarnings) noexcept {
        if (!attached_ || !logs_->Flush(LogFlushTimeoutMilliseconds)) {
            return false;
        }

        glassWarnings = counter_.glassWarnings.Load<platform::MemoryOrder::Acquire>();
        return true;
    }

private:
    LogSystem* logs_ = nullptr;
    AssetLogCounter counter_;
    bool attached_ = false;
};

int Fail(StringView step) noexcept {
    Log::Error(LogAssetBrushSelfTest, "Asset brush self-test failed: {Step}", step);
    return AssetBrushPixelsFailed;
}

const uint8* Pixel(const Array<uint8>& rgba, uint32 width, uint32 x, uint32 y) noexcept {
    return rgba.Data() + (static_cast<usize>(y) * width + x) * RgbaBytes;
}

int ByteDifference(uint8 a, uint8 b) noexcept {
    return a > b ? a - b : b - a;
}

// 채널마다 허용 오차 안인지다(아니면 Error 로그).
bool Near(const uint8* pixel, const uint8 (&expected)[3], StringView where) noexcept {
    for (usize channel = 0; channel < 3; ++channel) {
        if (ByteDifference(pixel[channel], expected[channel]) > SampleTolerance) {
            Log::Error(LogAssetBrushSelfTest,
                       "{Where} is ({R}, {G}, {B}), expected ({ER}, {EG}, {EB})", where, pixel[0],
                       pixel[1], pixel[2], expected[0], expected[1], expected[2]);
            return false;
        }
    }

    return true;
}

// root를 width×height 타깃에 그려 RGBA를 읽는다. resolver를 단 Application으로 배치 →
// SettleAssets → 다시 배치 뒤 그린다(갤러리 캡처와 같은 길). before는 다시 배치 뒤·그리기 전에
// 부른다(동적 머티리얼 값 넣기).
template <class Before>
Result<void> Capture(Allocator& allocator, UiRenderer& renderer, UiAssetResolver* resolver,
                     gallery::GalleryMaterials& materials, const SharedPtr<Element>& root,
                     uint32 width, uint32 height, Before&& before, Array<uint8>& rgba) noexcept {
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    if (auto attached = app.SetAssetResolver(resolver); !attached) {
        return attached;
    }

    app.SetRoot(root);
    ROCKS_ON_SCOPE_EXIT {
        app.SetRoot({});
        (void)app.SetAssetResolver(nullptr);
    };
    clock.Advance(FrameSeconds);
    app.BeginFrame();
    const Geometry geometry =
        Geometry::Root({static_cast<float>(width), static_cast<float>(height)}, {});
    if (auto arranged = app.PrepareLayout(geometry, 1); !arranged) {
        return arranged;
    }

    if (resolver != nullptr) {
        if (auto settled = materials.SettleAssets(); !settled) {
            return settled;
        }

        if (auto arranged = app.PrepareLayout(geometry, 1); !arranged) {
            return arranged;
        }
    }

    if (auto prepared = before(); !prepared) {
        return prepared;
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
        DrawAndCapture(renderer, buffer, target.Value(), width, height, CaptureClear, batch, rgba);
    if (read && rgba.Size() != static_cast<usize>(width) * height * RgbaBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return read;
}

Result<void> NothingBefore() noexcept {
    return Result<void>::Success();
}

// 에셋 key를 그리는 Image다(imageSize가 0이면 텍스처 크기).
Result<SharedPtr<Image>> MakeAssetImage(Allocator& allocator, UiAssetKey key,
                                        Vec2 imageSize) noexcept {
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    if (!image) {
        return image;
    }

    Brush brush;
    brush.imageSize = imageSize;
    if (auto set = image.Value()->SetBrush(brush); !set) {
        return Result<SharedPtr<Image>>::Failure(set.Error());
    }

    image.Value()->SetAssetBrush(key);
    return image;
}

int VerifyTexture(Allocator& allocator, UiRenderer& renderer,
                  gallery::GalleryMaterials& materials) noexcept {
    auto image =
        MakeAssetImage(allocator, materials.AssetKey(gallery::GalleryAsset::SampleTexture), {});
    Array<uint8> rgba(allocator);
    if (!image || !Capture(allocator, renderer, materials.AssetResolver(), materials, image.Value(),
                           SampleSide, SampleSide, NothingBefore, rgba)) {
        return Fail("texture asset brush draw");
    }

    const Vec2 size = image.Value()->GetDesiredSize();
    if (size.x != static_cast<float>(SampleSide) || size.y != static_cast<float>(SampleSide)) {
        Log::Error(LogAssetBrushSelfTest, "Texture asset brush desired size is {W}x{H}", size.x,
                   size.y);
        return Fail("texture asset brush takes the texture size");
    }

    if (image.Value()->GetAssetState().status != UiAssetStatus::Ready ||
        !Near(Pixel(rgba, SampleSide, SampleNear, SampleNear), SampleRed, "top left") ||
        !Near(Pixel(rgba, SampleSide, SampleFar, SampleNear), SampleGreen, "top right") ||
        !Near(Pixel(rgba, SampleSide, SampleNear, SampleFar), SampleBlue, "bottom left") ||
        !Near(Pixel(rgba, SampleSide, SampleFar, SampleFar), SampleWhite, "bottom right")) {
        return Fail("texture asset brush pixels");
    }

    return 0;
}

int VerifyMaterial(Allocator& allocator, UiRenderer& renderer,
                   gallery::GalleryMaterials& materials) noexcept {
    const UiAssetKey key = materials.AssetKey(gallery::GalleryAsset::ProgressMaterial);
    const Vec2 bar{static_cast<float>(BarWidth), static_cast<float>(BarHeight)};
    auto fixed = MakeAssetImage(allocator, key, bar);
    Array<uint8> drawn(allocator);
    if (!fixed || !Capture(allocator, renderer, materials.AssetResolver(), materials, fixed.Value(),
                           BarWidth, BarHeight, NothingBefore, drawn)) {
        return Fail("material asset brush draw");
    }

    const uint8 filled = Pixel(drawn, BarWidth, BarFilledX, BarRow)[1];
    const uint8 background = Pixel(drawn, BarWidth, BarBackgroundX, BarRow)[1];
    const uint8 probe = Pixel(drawn, BarWidth, BarProbeX, BarRow)[1];
    if (filled < FillMinGreen || background > BackgroundMaxGreen || probe < FillMinGreen) {
        Log::Error(LogAssetBrushSelfTest,
                   "Material asset brush green: {Filled} filled end, {Background} background end, "
                   "{Probe} at 3/8",
                   filled, background, probe);
        return Fail("material asset brush draws M_UiProgress at its default Progress");
    }

    // 동적 인스턴스로 Progress를 내리면 3/8 자리가 바탕이 된다.
    NamePool* names = materials.Names();
    if (names == nullptr) {
        return Fail("gallery material names");
    }

    auto dynamic = MakeAssetImage(allocator, key, bar);
    Array<uint8> lowered(allocator);
    const auto lower = [&]() noexcept {
        auto made = dynamic.Value()->GetDynamicMaterial();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto name = names->TryIntern(ProgressName);
        auto slot =
            name ? made.Value()->FindSlot(name.Value()) : Result<uint32>::Failure(name.Error());
        return slot ? made.Value()->SetScalar(slot.Value(), DynamicProgress)
                    : Result<void>::Failure(slot.Error());
    };
    if (!dynamic || !Capture(allocator, renderer, materials.AssetResolver(), materials,
                             dynamic.Value(), BarWidth, BarHeight, lower, lowered)) {
        return Fail("dynamic material asset brush draw");
    }

    const uint8 loweredProbe = Pixel(lowered, BarWidth, BarProbeX, BarRow)[1];
    const uint8 loweredFilled = Pixel(lowered, BarWidth, BarFilledX, BarRow)[1];
    if (loweredProbe > BackgroundMaxGreen || loweredFilled < FillMinGreen) {
        Log::Error(LogAssetBrushSelfTest,
                   "Dynamic material asset brush green: {Probe} at 3/8, {Filled} filled end",
                   loweredProbe, loweredFilled);
        return Fail("GetDynamicMaterial moves the asset material's Progress");
    }

    return 0;
}

// 유리 장면을 만든다: T_UiSample 배경 Image 위에 shape 모양 에셋 유리(null이면 유리 없음)다.
Result<SharedPtr<Element>> MakeGlassAssetScene(Allocator& allocator,
                                               gallery::GalleryMaterials& materials,
                                               UiAssetKey shape) noexcept {
    using ResultType = Result<SharedPtr<Element>>;
    const Vec2 side{static_cast<float>(GlassAssetSide), static_cast<float>(GlassAssetSide)};
    auto backdrop =
        MakeAssetImage(allocator, materials.AssetKey(gallery::GalleryAsset::SampleTexture), side);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!backdrop || !root) {
        return ResultType::Failure(!backdrop ? backdrop.Error() : root.Error());
    }

    if (auto added = root.Value()->TryAddChild(backdrop.Value()); !added) {
        return ResultType::Failure(added.Error());
    }

    if (!shape.IsNull()) {
        auto glass = SharedPtr<GlassSurface>::TryMake(allocator, allocator);
        if (!glass) {
            return ResultType::Failure(glass.Error());
        }

        if (auto built = glass.Value()->Construct({.shapeAsset = shape}); !built) {
            return ResultType::Failure(built.Error());
        }

        if (auto added = root.Value()->TryAddChild(glass.Value()); !added) {
            return ResultType::Failure(added.Error());
        }
    }

    return ResultType::Success(root.Value());
}

// shape 유리 장면을 그려 RGBA를 읽는다(null이면 배경만).
bool CaptureGlassAssetScene(Allocator& allocator, UiRenderer& renderer,
                            gallery::GalleryMaterials& materials, UiAssetKey shape,
                            Array<uint8>& rgba) noexcept {
    auto scene = MakeGlassAssetScene(allocator, materials, shape);
    return scene && Capture(allocator, renderer, materials.AssetResolver(), materials,
                            scene.Value(), GlassAssetSide, GlassAssetSide, NothingBefore, rgba);
}

// 두 그림의 (x, y) 세 채널 차 합이다(채널마다 가장 큰 차는 maxChannel).
int GlassPixelDifference(const Array<uint8>& a, const Array<uint8>& b, uint32 x, uint32 y,
                         int& maxChannel) noexcept {
    const uint8* first = Pixel(a, GlassAssetSide, x, y);
    const uint8* second = Pixel(b, GlassAssetSide, x, y);
    int sum = 0;
    maxChannel = 0;
    for (usize channel = 0; channel < 3; ++channel) {
        const int difference = ByteDifference(first[channel], second[channel]);
        sum += difference;
        maxChannel = math::Max(maxChannel, difference);
    }

    return sum;
}

// 텍스처 거리장 유리(Docs/Design/UiToolkit 43.8절 16): 물방울 유리는 몸통 안쪽만 바꾸고 바깥은
// 원본이다(196). 거리장이 아닌 텍스처(T_UiSample)를 모양으로 주면 그리지 않고 유리 Warning이 한
// 번이다(197).
int VerifyGlassAsset(Allocator& allocator, UiRenderer& renderer,
                     gallery::GalleryMaterials& materials, CounterScope& counter) noexcept {
    Array<uint8> original(allocator);
    Array<uint8> glass(allocator);
    const UiAssetKey drop = materials.AssetKey(gallery::GalleryAsset::GlassDropTexture);
    if (!CaptureGlassAssetScene(allocator, renderer, materials, {}, original) ||
        !CaptureGlassAssetScene(allocator, renderer, materials, drop, glass)) {
        Log::Error(LogAssetBrushSelfTest, "Asset brush self-test failed: {Step}",
                   "distance field glass draw");
        return GlassAssetDrawFailed;
    }

    struct Probe {
        uint32 x;
        uint32 y;
        bool inside;
        const char* name;
    };

    const Probe probes[] = {{GlassCornerX, GlassCornerY, false, "rect corner"},
                            {GlassOutsideX, GlassBodyY, false, "left of the drop body"},
                            {GlassInsideX, GlassBodyY, true, "drop body"},
                            {GlassInsideEdgeX, GlassBodyY, true, "inside the drop edge"}};
    for (const Probe& probe : probes) {
        int maxChannel = 0;
        const int sum = GlassPixelDifference(original, glass, probe.x, probe.y, maxChannel);
        const bool wrong =
            probe.inside ? sum < GlassChangedMinimum : maxChannel > GlassOriginalSlack;
        if (wrong) {
            Log::Error(LogAssetBrushSelfTest,
                       "Distance field glass at ({X}, {Y}) {Where} differs from the backdrop by "
                       "{Sum} (largest channel {Max}); expected {Expected}",
                       probe.x, probe.y, StringView(probe.name), sum, maxChannel,
                       StringView(probe.inside ? "a change" : "no change"));
            return GlassAssetShapeWrong;
        }
    }

    // 거리장이 아닌 텍스처 모양: 그리지 않고 Warning 한 번이다.
    uint32 glassWarnings = 0;
    Array<uint8> plain(allocator);
    const UiAssetKey sample = materials.AssetKey(gallery::GalleryAsset::SampleTexture);
    if (!counter.ReadGlass(glassWarnings) ||
        !CaptureGlassAssetScene(allocator, renderer, materials, sample, plain)) {
        Log::Error(LogAssetBrushSelfTest, "Asset brush self-test failed: {Step}",
                   "plain texture glass draw");
        return GlassAssetDrawFailed;
    }

    for (uint32 y = 0; y < GlassAssetSide; ++y) {
        for (uint32 x = 0; x < GlassAssetSide; ++x) {
            int maxChannel = 0;
            (void)GlassPixelDifference(original, plain, x, y, maxChannel);
            if (maxChannel > GlassOriginalSlack) {
                Log::Error(LogAssetBrushSelfTest,
                           "Glass with a plain texture shape drew at ({X}, {Y}) (largest channel "
                           "difference {Max})",
                           x, y, maxChannel);
                return GlassAssetPlainDrawn;
            }
        }
    }

    uint32 nowGlassWarnings = 0;
    if (!counter.ReadGlass(nowGlassWarnings) || nowGlassWarnings - glassWarnings != 1) {
        Log::Error(LogAssetBrushSelfTest,
                   "Glass with a plain texture shape logged {Warnings} glass warnings, expected 1",
                   nowGlassWarnings - glassWarnings);
        return GlassAssetPlainDrawn;
    }

    return 0;
}

// 쿠킹 없음: 해석기 없는 Application의 에셋 Image는 그리지 않고 Warning을 한 번만 남긴다.
int VerifyWithoutResolver(Allocator& allocator, UiRenderer& renderer,
                          gallery::GalleryMaterials& materials, CounterScope& counter) noexcept {
    uint32 warnings = 0;
    uint32 errors = 0;
    const Vec2 side{static_cast<float>(MissingSide), static_cast<float>(MissingSide)};
    auto image = MakeAssetImage(allocator, MissingKey, side);
    if (!image || !counter.Read(warnings, errors)) {
        return Fail("asset image without a resolver");
    }

    for (int pass = 0; pass < 2; ++pass) {
        Array<uint8> rgba(allocator);
        if (!Capture(allocator, renderer, nullptr, materials, image.Value(), MissingSide,
                     MissingSide, NothingBefore, rgba)) {
            return Fail("asset image without a resolver draw");
        }

        for (usize index = 0; index < rgba.Size(); index += RgbaBytes) {
            if (rgba[index] != 0 || rgba[index + 1] != 0 || rgba[index + 2] != 0) {
                return Fail("asset image without a resolver draws nothing");
            }
        }
    }

    uint32 nowWarnings = 0;
    uint32 nowErrors = 0;
    if (!counter.Read(nowWarnings, nowErrors) || nowWarnings - warnings != 1 ||
        nowErrors != errors) {
        Log::Error(LogAssetBrushSelfTest,
                   "Asset image without a resolver logged {Warnings} warnings and {Errors} errors, "
                   "expected 1 and 0",
                   nowWarnings - warnings, nowErrors - errors);
        return Fail("missing resolver is reported once");
    }

    return 0;
}

} // namespace

int VerifyAssetBrushes(Allocator& allocator, LaneUiRenderer& renderer,
                       gallery::GalleryMaterials& materials, LogSystem* logs) noexcept {
    CounterScope counter(logs);
    if (!counter.IsAttached()) {
        return Fail("no log system to count asset brush logs");
    }

    if (!materials.IsLoaded() || materials.AssetResolver() == nullptr) {
        return VerifyWithoutResolver(allocator, renderer, materials, counter);
    }

    uint32 warnings = 0;
    uint32 errors = 0;
    if (!counter.Read(warnings, errors)) {
        return Fail("asset brush logs could not be read");
    }

    if (const int texture = VerifyTexture(allocator, renderer, materials); texture != 0) {
        return texture;
    }

    if (const int material = VerifyMaterial(allocator, renderer, materials); material != 0) {
        return material;
    }

    uint32 nowWarnings = 0;
    uint32 nowErrors = 0;
    if (!counter.Read(nowWarnings, nowErrors) || nowWarnings != warnings || nowErrors != errors) {
        Log::Error(LogAssetBrushSelfTest,
                   "Asset brushes logged {Warnings} warnings and {Errors} errors, expected none",
                   nowWarnings - warnings, nowErrors - errors);
        return Fail("asset brushes draw without warnings");
    }

    return VerifyGlassAsset(allocator, renderer, materials, counter);
}

} // namespace rocks::ui
