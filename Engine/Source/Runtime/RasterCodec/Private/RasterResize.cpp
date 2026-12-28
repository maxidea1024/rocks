#include <RasterCodec/RasterResize.h>

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>

namespace rocks::raster {

namespace {

constexpr usize Rgba8Channels = 4;
constexpr usize Rgba8AlphaChannel = 3;
constexpr usize ByteValues = 256;

// 목적 화소 하나가 덮는 원본 구간이다. first부터 last까지(last 포함)이고, 양끝은 일부만 덮는다.
struct CoverSpan {
    uint32 first = 0;
    uint32 last = 0;
    float firstWeight = 1.0f;
    float lastWeight = 1.0f;

    float WeightOf(uint32 at) const noexcept {
        if (at == first) {
            return firstWeight;
        }

        return at == last ? lastWeight : 1.0f;
    }
};

// target개로 나눈 sourceSize 길이의 index번째 구간이다.
CoverSpan SpanOf(uint32 index, uint32 target, uint32 sourceSize) noexcept {
    // 정수로 나눠 끝이 정확히 맞는다(부동소수 오차로 화소 하나를 더 읽지 않는다).
    const uint64 begin = uint64{index} * sourceSize;
    const uint64 end = begin + sourceSize;
    CoverSpan span;
    span.first = static_cast<uint32>(begin / target);
    span.last = static_cast<uint32>((end - 1) / target);
    if (span.first == span.last) {
        span.firstWeight = static_cast<float>(end - begin) / static_cast<float>(target);
        span.lastWeight = span.firstWeight;
        return span;
    }

    const uint64 firstEnd = (uint64{span.first} + 1) * target;
    const uint64 lastBegin = uint64{span.last} * target;
    span.firstWeight = static_cast<float>(firstEnd - begin) / static_cast<float>(target);
    span.lastWeight = static_cast<float>(end - lastBegin) / static_cast<float>(target);
    return span;
}

// 원본 한 줄을 목적 폭으로 줄인다. 색은 알파를 곱한 선형 값의 합이다(row는 width × 4).
void ShrinkRow(const uint8* source, uint32 sourceWidth, uint32 width, const float* linear,
               float* row) noexcept {
    for (uint32 x = 0; x < width; ++x) {
        const CoverSpan span = SpanOf(x, width, sourceWidth);
        float sums[Rgba8Channels]{};
        for (uint32 at = span.first; at <= span.last; ++at) {
            const uint8* const pixel = source + usize{at} * Rgba8Channels;
            const float alpha = static_cast<float>(pixel[Rgba8AlphaChannel]) / 255.0f;
            const float weight = span.WeightOf(at) * alpha;
            for (usize channel = 0; channel < Rgba8AlphaChannel; ++channel) {
                sums[channel] += linear[pixel[channel]] * weight;
            }

            sums[Rgba8AlphaChannel] += weight;
        }

        for (usize channel = 0; channel < Rgba8Channels; ++channel) {
            row[usize{x} * Rgba8Channels + channel] = sums[channel];
        }
    }
}

bool IsRgba8Image(const RasterImage& image) noexcept {
    return image.format == PixelFormat::RGBA8 && image.width != 0 && image.height != 0 &&
           image.pixels.Size() == usize{image.width} * image.height * Rgba8Channels;
}

} // namespace

Result<void> ShrinkRgba8(const RasterImage& source, const RasterRegion& region, uint32 width,
                         uint32 height, Allocator& scratch, RasterImage& out) noexcept {
    const bool inside = region.x <= source.width && region.width <= source.width - region.x &&
                        region.y <= source.height && region.height <= source.height - region.y;
    if (&source == &out || !IsRgba8Image(source) || !inside || width == 0 || height == 0 ||
        width > region.width || height > region.height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize outRowBytes = usize{width} * Rgba8Channels;
    if (auto sized = out.pixels.TryResize(outRowBytes * height); !sized) {
        return sized;
    }

    out.format = PixelFormat::RGBA8;
    out.width = width;
    out.height = height;
    const auto sourceRow = [&source, &region](uint32 at) noexcept {
        return source.pixels.Data() +
               (usize{region.y + at} * source.width + region.x) * Rgba8Channels;
    };
    if (width == region.width && height == region.height) {
        for (uint32 y = 0; y < height; ++y) {
            const uint8* const from = sourceRow(y);
            uint8* const to = out.pixels.Data() + outRowBytes * y;
            for (usize at = 0; at < outRowBytes; ++at) {
                to[at] = from[at];
            }
        }

        return Result<void>::Success();
    }

    float linear[ByteValues];
    for (usize value = 0; value < ByteValues; ++value) {
        const uint8 byte = static_cast<uint8>(value);
        linear[value] = LinearColor::FromSRGB(Color{byte, byte, byte, 255}).r;
    }

    // 앞 절반은 줄인 원본 줄, 뒤 절반은 목적 줄의 합이다.
    Array<float> rows(scratch);
    if (auto sized = rows.TryResize(outRowBytes * 2); !sized) {
        return sized;
    }

    float* const shrunk = rows.Data();
    float* const sums = rows.Data() + outRowBytes;
    // shrunk에 든 원본 줄이다. 두 목적 줄에 걸친 원본 줄을 두 번 줄이지 않는다.
    uint32 loaded = region.height;
    for (uint32 y = 0; y < height; ++y) {
        const CoverSpan span = SpanOf(y, height, region.height);
        for (usize at = 0; at < outRowBytes; ++at) {
            sums[at] = 0.0f;
        }

        for (uint32 at = span.first; at <= span.last; ++at) {
            if (loaded != at) {
                ShrinkRow(sourceRow(at), region.width, width, linear, shrunk);
                loaded = at;
            }

            const float weight = span.WeightOf(at);
            for (usize value = 0; value < outRowBytes; ++value) {
                sums[value] += shrunk[value] * weight;
            }
        }

        // 화소 하나가 덮는 원본 넓이다.
        const float area = (static_cast<float>(region.width) / static_cast<float>(width)) *
                           (static_cast<float>(region.height) / static_cast<float>(height));
        uint8* const to = out.pixels.Data() + outRowBytes * y;
        for (uint32 x = 0; x < width; ++x) {
            const float* const sum = sums + usize{x} * Rgba8Channels;
            const float covered = sum[Rgba8AlphaChannel];
            LinearColor color{0.0f, 0.0f, 0.0f, covered / area};
            if (covered > 0.0f) {
                color.r = sum[0] / covered;
                color.g = sum[1] / covered;
                color.b = sum[2] / covered;
            }

            const Color encoded = color.ToSRGB();
            uint8* const pixel = to + usize{x} * Rgba8Channels;
            pixel[0] = encoded.r;
            pixel[1] = encoded.g;
            pixel[2] = encoded.b;
            pixel[3] = encoded.a;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::raster
