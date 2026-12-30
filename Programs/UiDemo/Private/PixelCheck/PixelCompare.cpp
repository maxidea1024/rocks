#include "PixelCompare.h"

namespace rocks::ui {

namespace {

// 차이 그림의 다른 화소 색과 같은 화소 밝기 나눔이다.
constexpr uint8 PixelDifferenceMarkRed = 255;
constexpr uint8 PixelOpaqueAlpha = 255;
constexpr uint32 PixelDimDivisor = 4;
// 회색 밝기 가중치(정수 — 합 256)다(ITU-R BT.601 근사).
constexpr uint32 PixelLumaRed = 77;
constexpr uint32 PixelLumaGreen = 150;
constexpr uint32 PixelLumaBlue = 29;
constexpr uint32 PixelLumaShift = 8;

bool PixelSizeMatches(Span<const uint8> actual, Span<const uint8> expected, uint32 width,
                      uint32 height) noexcept {
    const usize bytes = static_cast<usize>(width) * height * PixelRgbaBytes;
    return actual.Size() == bytes && expected.Size() == bytes;
}

// 알파 채널 번호다(RGBA8).
constexpr usize PixelAlphaChannel = 3;

// 두 byte의 차이다.
uint8 PixelByteDifference(uint8 a, uint8 b) noexcept {
    return a > b ? static_cast<uint8>(a - b) : static_cast<uint8>(b - a);
}

// out의 offset 화소를 표시 화소(빨강)나 actual을 1/4 밝기 회색으로 쓴다(알파는 불투명).
void WritePixelMark(Span<const uint8> actual, usize offset, bool marked,
                    Array<uint8>& out) noexcept {
    if (marked) {
        out[offset] = PixelDifferenceMarkRed;
        out[offset + 1] = 0;
        out[offset + 2] = 0;
    } else {
        const uint32 luma = (actual[offset] * PixelLumaRed + actual[offset + 1] * PixelLumaGreen +
                             actual[offset + 2] * PixelLumaBlue) >>
                            PixelLumaShift;
        const uint8 dim = static_cast<uint8>(luma / PixelDimDivisor);
        out[offset] = dim;
        out[offset + 1] = dim;
        out[offset + 2] = dim;
    }

    out[offset + PixelAlphaChannel] = PixelOpaqueAlpha;
}

// 화소 하나의 가장 큰 색(RGB) 채널 차이다.
uint8 PixelColorDifference(Span<const uint8> actual, Span<const uint8> expected,
                           usize offset) noexcept {
    uint8 largest = 0;
    for (usize channel = 0; channel < PixelAlphaChannel; ++channel) {
        const uint8 difference =
            PixelByteDifference(actual[offset + channel], expected[offset + channel]);
        if (difference > largest) {
            largest = difference;
        }
    }

    return largest;
}

// 화소 하나의 가장 큰 채널 차이다(색·알파).
uint8 PixelChannelDifference(Span<const uint8> actual, Span<const uint8> expected,
                             usize offset) noexcept {
    const uint8 color = PixelColorDifference(actual, expected, offset);
    const uint8 alpha = PixelByteDifference(actual[offset + PixelAlphaChannel],
                                            expected[offset + PixelAlphaChannel]);
    return color > alpha ? color : alpha;
}

} // namespace

Result<PixelDifference> ComparePixels(Span<const uint8> actual, Span<const uint8> expected,
                                      uint32 width, uint32 height, uint8 tolerance) noexcept {
    if (!PixelSizeMatches(actual, expected, width, height)) {
        return Result<PixelDifference>::Failure(ErrorCode::InvalidArgument);
    }

    PixelDifference result;
    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const usize offset = (static_cast<usize>(y) * width + x) * PixelRgbaBytes;
            const uint8 color = PixelColorDifference(actual, expected, offset);
            const uint8 alpha = PixelByteDifference(actual[offset + PixelAlphaChannel],
                                                    expected[offset + PixelAlphaChannel]);
            if (color > result.maxColorDifference) {
                result.maxColorDifference = color;
            }

            if (alpha > result.maxAlphaDifference) {
                result.maxAlphaDifference = alpha;
            }

            const uint8 difference = color > alpha ? color : alpha;

            if (difference <= tolerance) {
                continue;
            }

            if (result.differentPixels == 0) {
                result.firstX = x;
                result.firstY = y;
            }

            ++result.differentPixels;
        }
    }

    return Result<PixelDifference>::Success(result);
}

bool WithinPixelLimits(const PixelDifference& difference, uint32 width, uint32 height) noexcept {
    const double total = static_cast<double>(width) * height;
    return static_cast<double>(difference.differentPixels) <= total * PixelDifferentRatioLimit;
}

Result<void> MakePixelDifferenceImage(Span<const uint8> actual, Span<const uint8> expected,
                                      uint32 width, uint32 height, uint8 tolerance,
                                      Array<uint8>& out) noexcept {
    if (!PixelSizeMatches(actual, expected, width, height)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.TryResize(actual.Size()); !sized) {
        return sized;
    }

    for (usize offset = 0; offset < actual.Size(); offset += PixelRgbaBytes) {
        WritePixelMark(actual, offset, PixelChannelDifference(actual, expected, offset) > tolerance,
                       out);
    }

    return Result<void>::Success();
}

Result<void> MakePixelMarkImage(Span<const uint8> actual, Span<const uint8> marks,
                                Array<uint8>& out) noexcept {
    if (actual.Size() != marks.Size() * PixelRgbaBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.TryResize(actual.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < marks.Size(); ++index) {
        WritePixelMark(actual, index * PixelRgbaBytes, marks[index] != 0, out);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
