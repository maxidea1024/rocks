#include "CurveThumbnail.h"

#include "ThumbnailLineMask.h"

#include <Core/Math/Color.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <CurveAssets/CurveAsset.h>
#include <Curves/TangentCurve.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <EditorFramework/Thumbnails/ThumbnailAssetLoad.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::editor {

namespace {

constexpr usize CurveImageChannels = 4;
// 네 변에 비우는 자리다(변의 비율 — UE CurveThumbnailRenderer의 표본 5분의 1을 양쪽에 나눈 값).
constexpr double CurveMargin = 0.1;
// 타일로 줄여도 선이 흐려지지 않는 두께(픽셀)다. UE는 1.5다.
constexpr double CurveLineThickness = 3.0;
// 값 범위(0–1) 밖으로 나간 선을 자르는 높이다. 둘 다 그림 밖이다.
constexpr double CurveLowestHeight = -1.0;
constexpr double CurveHighestHeight = 2.0;
constexpr Color CurveBackground{0, 0, 0};
constexpr Color CurveSingleColor{180, 180, 180};
// X·Y·Z 채널의 색이다(UE CurveThumbnailRenderer의 벡터 커브 — 선형 0.2는 sRGB 124다).
constexpr Color CurveChannelColors[] = {Color(255, 0, 0), Color(0, 255, 0), Color(124, 124, 255)};
constexpr usize CurveChannelColorCount = sizeof(CurveChannelColors) / sizeof(CurveChannelColors[0]);

void PutPixel(raster::RasterImage& image, usize at, Color color) noexcept {
    uint8* pixel = image.pixels.Data() + at * CurveImageChannels;
    pixel[0] = color.r;
    pixel[1] = color.g;
    pixel[2] = color.b;
    pixel[3] = 255;
}

void FillBackground(raster::RasterImage& image) noexcept {
    const usize count = static_cast<usize>(image.width) * image.height;
    for (usize at = 0; at < count; ++at) {
        PutPixel(image, at, CurveBackground);
    }
}

Color ChannelColor(usize channel, usize channelCount) noexcept {
    return channelCount == 1 ? CurveSingleColor
                             : CurveChannelColors[channel % CurveChannelColorCount];
}

// 선을 그리는 자리다(픽셀).
struct CurvePlot {
    double left = 0.0;
    double right = 0.0;
    double top = 0.0;
    double bottom = 0.0;

    double Middle() const noexcept {
        return (top + bottom) * 0.5;
    }
};

CurvePlot PlotOf(const raster::RasterImage& image) noexcept {
    const double width = image.width;
    const double height = image.height;
    return {.left = width * CurveMargin,
            .right = width * (1.0 - CurveMargin),
            .top = height * CurveMargin,
            .bottom = height * (1.0 - CurveMargin)};
}

// curve의 선을 가로 한 픽셀마다 평가해 line에 더한다. 다른 채널의 시간까지 이어지는 외삽은 값
// 범위를 벗어날 수 있다. 그때는 선이 그림 밖으로 나간다(UE와 같다). 오류: 값이 유한하지 않음
// InvalidArgument.
Result<void> AddCurve(const TangentCurve& curve, Interval<float> time, Interval<float> value,
                      const CurvePlot& plot, ThumbnailLineMask& line) noexcept {
    const double lowest = value.min;
    const double range = static_cast<double>(value.max) - lowest;
    const double duration = static_cast<double>(time.max) - time.min;
    bool isFinite = true;
    const auto pointAt = [&](double along) noexcept {
        const double at = time.min + duration * along;
        const float sampled = curve.Evaluate(static_cast<float>(at));
        if (!math::IsFinite(sampled)) {
            isFinite = false;
        }

        double y = plot.Middle();
        if (isFinite && range > 0.0) {
            // 그림 밖으로 충분히 나간 값은 더 멀리 두지 않는다.
            const double height =
                math::Clamp((sampled - lowest) / range, CurveLowestHeight, CurveHighestHeight);
            y = plot.bottom - (plot.bottom - plot.top) * height;
        }

        return Vec2d(plot.left + (plot.right - plot.left) * along, y);
    };

    const uint32 steps =
        static_cast<uint32>(math::Max(math::RoundToInt32(plot.right - plot.left), 1));
    Vec2d from = pointAt(0.0);
    for (uint32 step = 1; step <= steps; ++step) {
        const Vec2d to = pointAt(static_cast<double>(step) / steps);
        line.AddSegment(from, to, CurveLineThickness);
        from = to;
    }

    return isFinite ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

class CurveThumbnailJob final : public AssetThumbnailPixelJob {
public:
    CurveThumbnailJob(AssetManager& assets, TypeId type, int32 size) noexcept
        : assets_(assets), type_(type), size_(size) {
    }

    Result<void> Start(Allocator& allocator, AssetId asset) noexcept {
        return load_.Start(allocator, assets_, asset, type_);
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        size = IntVec2(size_, size_);
        return load_.IsLoaded();
    }

    Result<void> Paint(raster::RasterImage& image) noexcept override {
        Result<void> painted = Result<void>::Success();
        auto opened = assets_.With(load_.Lease(), [&](ObjectHandle object) noexcept {
            painted = PaintObject(object, image);
        });
        if (!opened) {
            return opened;
        }

        return painted;
    }

private:
    Result<void> PaintObject(ObjectHandle object, raster::RasterImage& image) noexcept {
        if (type_ == ObjectTypeIdOf<ColorCurveAsset>()) {
            return PaintAs<ColorCurveAsset>(object, image, &PaintColorCurve);
        }

        return PaintAs<CurveAsset>(object, image, &PaintCurveLines);
    }

    template <class T>
    Result<void> PaintAs(ObjectHandle object, raster::RasterImage& image,
                         Result<void> (*paint)(const T&, raster::RasterImage&) noexcept) noexcept {
        ObjectRegistry& registry = assets_.Registry();
        auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto curve = borrowed.Value().Get();
        return curve ? paint(*curve.Value(), image) : Result<void>::Failure(curve.Error());
    }

    AssetManager& assets_;
    TypeId type_;
    int32 size_ = 0;
    ThumbnailAssetLoad load_;
};

} // namespace

Result<void> PaintCurveLines(const CurveAsset& curve, raster::RasterImage& image) noexcept {
    FillBackground(image);
    const CurvePlot plot = PlotOf(image);
    ThumbnailLineMask line(image.pixels.GetAllocator());
    auto time = curve.TryGetTimeRange();
    if (!time) {
        // 키가 하나도 없다(UE도 가운데 선이다).
        if (auto started = line.Reset(image.width, image.height); !started) {
            return started;
        }

        line.AddSegment(Vec2d(plot.left, plot.Middle()), Vec2d(plot.right, plot.Middle()),
                        CurveLineThickness);
        line.Blend(CurveSingleColor, image);
        return Result<void>::Success();
    }

    auto value = curve.TryGetValueRange();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const usize channels = curve.ChannelCount();
    for (usize channel = 0; channel < channels; ++channel) {
        const TangentCurve& one = curve.Channel(channel);
        if (one.KeyCount() == 0) {
            continue;
        }

        if (auto started = line.Reset(image.width, image.height); !started) {
            return started;
        }

        if (auto added = AddCurve(one, time.Value(), value.Value(), plot, line); !added) {
            return added;
        }

        line.Blend(ChannelColor(channel, channels), image);
    }

    return Result<void>::Success();
}

Result<void> PaintColorCurve(const ColorCurveAsset& curve, raster::RasterImage& image) noexcept {
    const uint32 last = math::Max(image.width, 2u) - 1;
    for (uint32 x = 0; x < image.width; ++x) {
        const LinearColor color = curve.Evaluate(static_cast<float>(x) / static_cast<float>(last));
        if (!math::IsFinite(color.r) || !math::IsFinite(color.g) || !math::IsFinite(color.b)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Color encoded = color.ToSRGB();
        for (uint32 y = 0; y < image.height; ++y) {
            PutPixel(image, static_cast<usize>(y) * image.width + x, encoded);
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<AssetThumbnailJob>> MakeCurveThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.assets == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto job = UniquePtr<CurveThumbnailJob>::TryMake(args.allocator, *args.assets, args.type,
                                                     args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto started = job.Value()->Start(args.allocator, args.asset); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks::editor
