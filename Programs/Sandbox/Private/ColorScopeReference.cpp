#include "ColorScopeReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace sandbox::color_scope_test {

namespace {

using namespace rocks;
using platform::PlatformMath;

constexpr int32 Bins = 1024;
constexpr int32 LastBin = Bins - 1;
constexpr int32 Samples = 4;
constexpr double Brightness = 50.0;
constexpr double BleedPower = 2.5;
constexpr double DisplayPower = 1.0 / 2.2;
constexpr double LineAlpha = 0.2;
constexpr int32 RadialTicks = 72;
constexpr int32 LabelWidth = render::ColorScopeLabelWidth;

int32 NearestBin(float value, float tieOffset) noexcept {
    const float bin =
        math::Clamp(value, 0.0f, 1.0f) * static_cast<float>(LastBin) + 0.5f + tieOffset;
    return static_cast<int32>(math::Min(bin, static_cast<float>(LastBin)));
}

// 표본 position의 가운데(전체 extent)가 드는 칸이다.
int32 SampleBin(int32 position, int32 extent) noexcept {
    const double at = (position + 0.5) / extent * LastBin;
    return static_cast<int32>(at + 0.5);
}

double Power(double value, double exponent) noexcept {
    return value > 0.0 ? PlatformMath::Pow(value, exponent) : 0.0;
}

double SrgbEncoded(double value) noexcept {
    return value <= 0.0031308 ? value * 12.92 : 1.055 * PlatformMath::Pow(value, 1.0 / 2.4) - 0.055;
}

bool Inside(int32 x, int32 y, IntVec2 min, IntVec2 size) noexcept {
    return x >= min.x && y >= min.y && x < min.x + size.x && y < min.y + size.y;
}

// 픽셀을 덮는 방사선의 정도다. 눈금 일흔둘을 모두 본다.
double RadialCoverage(int32 x, int32 y, int32 size) noexcept {
    const double radius = size / 2;
    const double offsetX = x + 0.5 - radius;
    const double offsetY = y + 0.5 - radius;
    double nearest = 2.0;
    for (int32 tick = 0; tick < RadialTicks; ++tick) {
        const double angle = 2.0 * math::Pi<double> * tick / (RadialTicks - 1);
        const double directionX = PlatformMath::Sin(angle);
        const double directionY = PlatformMath::Cos(angle);
        const double inner = tick % 2 == 0 ? 0.98 : 0.95;
        const double along =
            math::Clamp(offsetX * directionX + offsetY * directionY, inner * radius, radius);
        const double dx = offsetX - directionX * along;
        const double dy = offsetY - directionY * along;
        nearest = math::Min(nearest, PlatformMath::Sqrt(dx * dx + dy * dy));
    }

    return math::Clamp(1.0 - nearest, 0.0, 1.0);
}

} // namespace

bool Reference::Count(const post_test::Image& color,
                      const render::ColorScopeLayout& layout) noexcept {
    layout_ = layout;
    parade_.Clear();
    vector_.Clear();
    histogram_.Clear();
    if (!parade_.TryResize(static_cast<usize>(layout.paradeColumns) * 3 * Bins).IsOk() ||
        !vector_.TryResize(static_cast<usize>(Bins) * Bins).IsOk() ||
        !histogram_.TryResize(static_cast<usize>(3) * Bins).IsOk()) {
        return false;
    }

    for (int32 y = 0; y < layout.viewSize.y; ++y) {
        for (int32 x = 0; x < layout.viewSize.x; ++x) {
            const float* texel = color.Texel(x, y);
            for (uint32 channel = 0; channel < 3; ++channel) {
                ++histogram_[static_cast<usize>(channel) * Bins + NearestBin(texel[channel], 0.0f)];
            }

            const float blue =
                -0.114572f * texel[0] - 0.385428f * texel[1] + 0.5f * texel[2] + 0.5f;
            const float red = 0.5f * texel[0] - 0.454153f * texel[1] - 0.045847f * texel[2] + 0.5f;
            constexpr float tie = 1.0f / 1024.0f;
            ++vector_[static_cast<usize>(NearestBin(blue, tie)) * Bins + NearestBin(red, tie)];
        }

        for (int32 column = 0; column < layout.paradeColumns; ++column) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                float sum = 0.0f;
                for (int32 offset = 0; offset < layout.paradeColumnPixels; ++offset) {
                    sum += color.At(column * layout.paradeColumnPixels + offset, y, channel);
                }

                CountParade(column, channel, sum / static_cast<float>(layout.paradeColumnPixels));
            }
        }
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        largest_[channel] = 0;
        for (int32 bin = 0; bin < Bins; ++bin) {
            largest_[channel] =
                math::Max(largest_[channel], histogram_[static_cast<usize>(channel) * Bins + bin]);
        }
    }

    return true;
}

void Reference::CountParade(int32 column, uint32 channel, float value) noexcept {
    const float position =
        math::Clamp((value + 0.1f) / 1.2f, 0.0f, 1.0f) * static_cast<float>(LastBin);
    const float low = PlatformMath::Floor(position);
    const float share = position - low;
    const usize first = (static_cast<usize>(column) * 3 + channel) * Bins;
    parade_[first + static_cast<usize>(low)] += static_cast<uint32>((1.0f - share) * 1024.0f);
    parade_[first + static_cast<usize>(PlatformMath::Ceil(position))] +=
        static_cast<uint32>(share * 1024.0f);
}

void Reference::ParadeSample(int32 x, int32 y, double (&sum)[3]) const noexcept {
    const int64 width = int64{layout_.paradeSize.x} * Samples;
    const int64 height = int64{layout_.paradeSize.y} * Samples;
    // 가로 자리 (2x + 1) ÷ 2width를 셋으로 나눈다.
    const int64 across = 3 * (2 * int64{x} + 1);
    const int64 channel = across / (2 * width);
    const int64 column = (across % (2 * width)) * layout_.paradeColumns / (2 * width);
    const int64 bin = (2 * (height - 1 - y) + 1) * Bins / (2 * height);
    const usize index = static_cast<usize>((column * 3 + channel) * Bins + bin);
    const double own = parade_[index] / 1024.0 / layout_.viewSize.y * Brightness * 0.99;
    for (int64 target = 0; target < 3; ++target) {
        sum[target] += Power(target == channel ? own : Power(own, BleedPower), DisplayPower);
    }
}

void Reference::VectorSample(int32 x, int32 y, double (&sum)[3]) const noexcept {
    const int32 size = layout_.vectorSize * Samples;
    const usize index = static_cast<usize>(SampleBin(x, size)) * Bins +
                        static_cast<usize>(SampleBin(size - 1 - y, size));
    const double blue = (x + 0.5) / size - 0.5;
    const double red = 0.5 - (y + 0.5) / size;
    const double fade = 1.0 - 2.0 * PlatformMath::Sqrt(blue * blue + red * red);
    const double luma = 0.2 * fade * fade;
    const double color[3] = {math::Clamp(luma + 1.5748 * red, 0.0, 1.0),
                             math::Clamp(luma - 0.187324 * blue - 0.468124 * red, 0.0, 1.0),
                             math::Clamp(luma + 1.8556 * blue, 0.0, 1.0)};
    const double gray = Power((color[0] + color[1] + color[2]) * 0.333, BleedPower);
    const double density = static_cast<double>(vector_[index]) / layout_.viewSize.y * Brightness;
    for (uint32 channel = 0; channel < 3; ++channel) {
        sum[channel] += Power(math::Max(color[channel], gray) * density, DisplayPower);
    }
}

void Reference::HistogramSample(int32 x, int32 y, double (&sum)[3]) const noexcept {
    const int32 width = layout_.histogramSize.x * Samples;
    const int32 height = layout_.histogramSize.y * Samples;
    const double up = 3.0 * (height - 1 - y + 0.5) / height;
    const int32 channel = static_cast<int32>(up);
    const uint32 count = histogram_[static_cast<usize>(channel) * Bins + SampleBin(x, width)];
    if (up - channel < static_cast<double>(count) / largest_[channel]) {
        sum[channel] += 1.0;
    }
}

void Reference::Pixel(const post_test::Image& color, int32 x, int32 y, float (&out)[4],
                      bool& covered) const noexcept {
    double result[3] = {color.At(x, y, 0), color.At(x, y, 1), color.At(x, y, 2)};
    covered = false;
    const auto average = [&](IntVec2 min, auto sample) noexcept {
        double sum[3] = {};
        for (int32 row = 0; row < Samples; ++row) {
            for (int32 column = 0; column < Samples; ++column) {
                sample((x - min.x) * Samples + column, (y - min.y) * Samples + row, sum);
            }
        }

        for (uint32 channel = 0; channel < 3; ++channel) {
            result[channel] = sum[channel] / (Samples * Samples);
        }

        covered = true;
    };
    const auto blend = [&](double value, double alpha) noexcept {
        for (double& channel : result) {
            channel += (value - channel) * alpha;
        }
    };

    const IntVec2 parade = layout_.paradeSize;
    if (Inside(x, y, layout_.paradeMin - IntVec2(LabelWidth, 0), IntVec2(LabelWidth, parade.y))) {
        covered = true;
        result[0] = result[1] = result[2] = 0.0;
    }

    if (Inside(x, y, layout_.paradeMin, parade)) {
        average(layout_.paradeMin, [&](int32 at, int32 down, double (&sum)[3]) noexcept {
            ParadeSample(at, down, sum);
        });
        bool ruled = false;
        for (int32 tick = 0; tick < render::ColorScopeParadeTickCount; ++tick) {
            ruled |=
                y - layout_.paradeMin.y ==
                math::Min(tick * parade.y / (render::ColorScopeParadeTickCount - 1), parade.y - 1);
        }

        blend(1.0, ruled && x - layout_.paradeMin.x < 5 ? LineAlpha : 0.0);
    }

    if (Inside(x, y, layout_.vectorMin, IntVec2(layout_.vectorSize, layout_.vectorSize))) {
        average(layout_.vectorMin, [&](int32 at, int32 down, double (&sum)[3]) noexcept {
            VectorSample(at, down, sum);
        });
        blend(SrgbEncoded(0.3),
              RadialCoverage(x - layout_.vectorMin.x, y - layout_.vectorMin.y, layout_.vectorSize));
    }

    if (Inside(x, y, layout_.histogramMin, layout_.histogramSize)) {
        average(layout_.histogramMin, [&](int32 at, int32 down, double (&sum)[3]) noexcept {
            HistogramSample(at, down, sum);
        });
        const int32 row = y - layout_.histogramMin.y;
        const int32 rows = layout_.histogramSize.y;
        blend(1.0, row == rows / 3 || row == rows * 2 / 3 ? LineAlpha : 0.0);
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = static_cast<float>(math::Clamp(result[channel], 0.0, 1.0));
    }

    out[3] = covered ? 1.0f : color.At(x, y, 3);
}

uint32 Reference::LargestVectorCount() const noexcept {
    uint32 largest = 0;
    for (const uint32 count : vector_) {
        largest = math::Max(largest, count);
    }

    return largest;
}

} // namespace sandbox::color_scope_test
