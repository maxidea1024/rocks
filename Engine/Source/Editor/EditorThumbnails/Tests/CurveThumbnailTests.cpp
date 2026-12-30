#include "../Private/CurveThumbnail.h"

#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/VectorCurveAsset.generated.h>
#include <CurveAssets/VectorCurveAsset.h>
#include <Platform/PlatformMath.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// 커브 썸네일 그림의 시험이다(Docs/Design/RocksStrata 52.6절): 빈 커브·키 하나·값 범위 0의 선
// 자리, 채널 색, 계단의 세로 선, 색 띠의 양 끝, 유한하지 않은 값의 실패.
namespace curve_thumbnail_tests_file {

using namespace rocks;
using editor::PaintColorCurve;
using editor::PaintCurveLines;

namespace {

constexpr uint32 ImageSize = 100;
// 네 변에 비우는 자리다(크기의 10분의 1).
constexpr uint32 PlotFirst = 10;
constexpr uint32 PlotLast = 90;
constexpr uint32 PlotMiddle = 50;

struct ThumbnailImage {
    ThumbnailImage() noexcept : image(allocator) {
        image.format = raster::PixelFormat::RGBA8;
        image.width = ImageSize;
        image.height = ImageSize;
        CHECK(image.pixels.TryResize(static_cast<usize>(ImageSize) * ImageSize * 4));
    }

    Color At(uint32 x, uint32 y) const noexcept {
        const uint8* pixel = image.pixels.Data() + (static_cast<usize>(y) * ImageSize + x) * 4;
        return Color(pixel[0], pixel[1], pixel[2], pixel[3]);
    }

    // x 세로줄에서 검정이 아닌 픽셀 수다.
    uint32 LitInColumn(uint32 x) const noexcept {
        uint32 lit = 0;
        for (uint32 y = 0; y < ImageSize; ++y) {
            lit += At(x, y) == Color(0, 0, 0) ? 0 : 1;
        }

        return lit;
    }

    SystemAllocator allocator;
    raster::RasterImage image;
};

bool IsGray(Color color) noexcept {
    return color.r > 0 && color.r == color.g && color.g == color.b && color.a == 255;
}

} // namespace

TEST(CurveThumbnail_FlatCurvesDrawMiddleLine) {
    SystemAllocator allocator;
    FloatCurveAsset curve(allocator);
    ThumbnailImage empty;
    REQUIRE(PaintCurveLines(curve, empty.image));
    CHECK(IsGray(empty.At(PlotMiddle, PlotMiddle)));
    CHECK(empty.At(PlotMiddle, PlotFirst) == Color(0, 0, 0));
    // 선 밖은 불투명한 검정이다.
    CHECK(empty.At(2, PlotMiddle) == Color(0, 0, 0));

    REQUIRE(curve.curve.TryAddKey(1.0f, 7.0f));
    ThumbnailImage single;
    REQUIRE(PaintCurveLines(curve, single.image));
    CHECK(IsGray(single.At(PlotFirst + 1, PlotMiddle)));
    CHECK(IsGray(single.At(PlotLast - 1, PlotMiddle)));

    REQUIRE(curve.curve.TryAddKey(3.0f, 7.0f));
    ThumbnailImage level;
    REQUIRE(PaintCurveLines(curve, level.image));
    CHECK(IsGray(level.At(PlotMiddle, PlotMiddle)));
}

TEST(CurveThumbnail_LineFillsPlot) {
    SystemAllocator allocator;
    FloatCurveAsset curve(allocator);
    REQUIRE(curve.curve.TryAddKey(-2.0f, 10.0f));
    REQUIRE(curve.curve.TryAddKey(6.0f, 30.0f));
    ThumbnailImage drawn;
    REQUIRE(PaintCurveLines(curve, drawn.image));
    // 왼쪽 아래에서 오른쪽 위로 간다.
    CHECK(IsGray(drawn.At(PlotFirst, PlotLast - 1)));
    CHECK(IsGray(drawn.At(PlotMiddle, PlotMiddle - 1)));
    CHECK(IsGray(drawn.At(PlotLast - 1, PlotFirst)));
    CHECK(drawn.At(PlotFirst, PlotFirst) == Color(0, 0, 0));
    CHECK(drawn.At(PlotLast - 1, PlotLast - 1) == Color(0, 0, 0));
}

// 계단은 뛰는 자리에 세로 선이 이어진다.
TEST(CurveThumbnail_StepDrawsVerticalLine) {
    SystemAllocator allocator;
    FloatCurveAsset curve(allocator);
    for (const float time : {0.0f, 1.0f, 2.0f}) {
        auto key = curve.curve.TryAddKey(time, time < 1.0f ? 0.0f : 1.0f);
        REQUIRE(key);
        REQUIRE(curve.curve.TrySetKeyInterp(key.Value(), CurveInterp::Constant));
    }

    ThumbnailImage drawn;
    REQUIRE(PaintCurveLines(curve, drawn.image));
    CHECK(IsGray(drawn.At(PlotFirst + 10, PlotLast - 1)));
    CHECK(IsGray(drawn.At(PlotLast - 10, PlotFirst)));
    CHECK(drawn.LitInColumn(PlotFirst + 10) < 6);
    uint32 tallest = 0;
    for (uint32 x = PlotMiddle - 3; x <= PlotMiddle + 3; ++x) {
        tallest = math::Max(tallest, drawn.LitInColumn(x));
    }

    CHECK(tallest > PlotLast - PlotFirst - 4);
}

TEST(CurveThumbnail_VectorChannelsHaveColors) {
    SystemAllocator allocator;
    VectorCurveAsset curve(allocator);
    REQUIRE(curve.MutableChannel(0).TryAddKey(0.0f, 0.0f));
    REQUIRE(curve.MutableChannel(1).TryAddKey(0.0f, 1.0f));
    REQUIRE(curve.MutableChannel(2).TryAddKey(1.0f, 2.0f));
    ThumbnailImage drawn;
    REQUIRE(PaintCurveLines(curve, drawn.image));
    CHECK(drawn.At(PlotMiddle, PlotLast) == Color(255, 0, 0));
    CHECK(drawn.At(PlotMiddle, PlotMiddle) == Color(0, 255, 0));
    CHECK(drawn.At(PlotMiddle, PlotFirst) == Color(124, 124, 255));

    // 키가 없는 채널은 그리지 않는다.
    curve.MutableChannel(1).Reset();
    ThumbnailImage two;
    REQUIRE(PaintCurveLines(curve, two.image));
    CHECK(two.At(PlotMiddle, PlotMiddle) == Color(0, 0, 0));
    CHECK(two.At(PlotMiddle, PlotLast) == Color(255, 0, 0));
}

// 다른 채널의 시간까지 외삽한 선은 값 범위를 벗어나면 그림 밖으로 나간다(가장자리에 눕지 않는다).
TEST(CurveThumbnail_ExtrapolationLeavesImage) {
    SystemAllocator allocator;
    VectorCurveAsset curve(allocator);
    TangentCurve& steep = curve.MutableChannel(0);
    REQUIRE(steep.TryAddKey(0.0f, 0.0f));
    REQUIRE(steep.TryAddKey(1.0f, 1.0f));
    steep.postExtrapolation = CurveExtrapolation::Linear;
    TangentCurve& level = curve.MutableChannel(1);
    REQUIRE(level.TryAddKey(0.0f, 0.0f));
    REQUIRE(level.TryAddKey(10.0f, 1.0f));
    ThumbnailImage drawn;
    REQUIRE(PaintCurveLines(curve, drawn.image));
    // 초록이 뒤에 덮으므로 두 선이 떨어진 자리에서 본다.
    CHECK(drawn.At(PlotFirst + 4, PlotMiddle).r > 0);
    for (uint32 y = 0; y < ImageSize; ++y) {
        CHECK(drawn.At(PlotMiddle, y).r == 0);
    }

    CHECK(drawn.At(PlotMiddle, PlotMiddle - 1).g > 0);
}

TEST(CurveThumbnail_ColorCurveFillsBand) {
    SystemAllocator allocator;
    ColorCurveAsset curve(allocator);
    REQUIRE(curve.r.TryAddKey(0.0f, 1.0f));
    REQUIRE(curve.r.TryAddKey(1.0f, 0.0f));
    REQUIRE(curve.b.TryAddKey(0.0f, 0.0f));
    REQUIRE(curve.b.TryAddKey(1.0f, 4.0f));
    // 알파는 보이지 않는다.
    REQUIRE(curve.a.TryAddKey(0.0f, 0.0f));
    ThumbnailImage drawn;
    REQUIRE(PaintColorCurve(curve, drawn.image));
    CHECK(drawn.At(0, 0) == Color(255, 0, 0));
    CHECK(drawn.At(0, ImageSize - 1) == Color(255, 0, 0));
    CHECK(drawn.At(ImageSize - 1, PlotMiddle) == Color(0, 0, 255));
    CHECK(drawn.At(PlotMiddle, 0) == drawn.At(PlotMiddle, ImageSize - 1));
}

TEST(CurveThumbnail_RejectsUnboundedValues) {
    SystemAllocator allocator;
    const float infinity = platform::PlatformMath::Infinity<float>();
    FloatCurveAsset line(allocator);
    REQUIRE(line.curve.TryAddKey(0.0f, 0.0f));
    REQUIRE(line.curve.TryAddKey(1.0f, infinity));
    ThumbnailImage drawn;
    CHECK(PaintCurveLines(line, drawn.image).Error() == ErrorCode::InvalidArgument);

    // 값 범위는 유한하지만 외삽한 값이 유한하지 않다.
    VectorCurveAsset leading(allocator);
    TangentCurve& broken = leading.MutableChannel(0);
    REQUIRE(broken.TryAddKey(0.0f, 1.0f));
    REQUIRE(broken.TryAddKey(0.0f, 1.0f));
    REQUIRE(broken.TryAddKey(1.0f, 2.0f));
    REQUIRE(broken.TrySetKeyValue(0, infinity - infinity));
    REQUIRE(leading.MutableChannel(1).TryAddKey(-1.0f, 0.0f));
    CHECK(PaintCurveLines(leading, drawn.image).Error() == ErrorCode::InvalidArgument);

    ColorCurveAsset color(allocator);
    REQUIRE(color.r.TryAddKey(0.0f, infinity));
    CHECK(PaintColorCurve(color, drawn.image).Error() == ErrorCode::InvalidArgument);
}

} // namespace curve_thumbnail_tests_file
