#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>

// UpscaleFilter.rsh에서 Directional·Lanczos·Gaussian의 CPU 참조다(Docs/Design/Renderer 53.8절 FU8).
// load(x, y)는 밖을 끝 texel로 자른 부호화 색을 준다. 자리는 texel 단위이고 중심이 .5다. Lanczos는
// 셰이더가 합쳐 읽는 가운데 두 줄을 texel마다 따로 더한다.
namespace sandbox {

struct UpscaleColor {
    double channel[4] = {};

    void Add(const UpscaleColor& other, double weight) noexcept {
        for (rocks::uint32 index = 0; index < 4; ++index) {
            channel[index] += other.channel[index] * weight;
        }
    }

    double Luminance() const noexcept {
        return channel[0] * 0.2126390059 + channel[1] * 0.7151686788 + channel[2] * 0.0721923154;
    }
};

template <class Load>
UpscaleColor UpscaleBilinearReference(const Load& load, double x, double y) noexcept {
    const double left = rocks::math::Floor(x - 0.5);
    const double top = rocks::math::Floor(y - 0.5);
    const double fx = x - 0.5 - left;
    const double fy = y - 0.5 - top;
    const rocks::int32 column = static_cast<rocks::int32>(left);
    const rocks::int32 row = static_cast<rocks::int32>(top);
    UpscaleColor color;
    color.Add(load(column, row), (1.0 - fx) * (1.0 - fy));
    color.Add(load(column + 1, row), fx * (1.0 - fy));
    color.Add(load(column, row + 1), (1.0 - fx) * fy);
    color.Add(load(column + 1, row + 1), fx * fy);
    return color;
}

inline double LanczosReference(double x) noexcept {
    const double pi = rocks::math::Pi<double>;
    if (rocks::math::Abs(x) < 1.0e-4) {
        return pi * pi / 3.0;
    }

    using rocks::platform::PlatformMath;
    return PlatformMath::Sin(pi * x) * PlatformMath::Sin(pi * x / 3.0) / (x * x);
}

template <class Load>
UpscaleColor UpscaleLanczosReference(const Load& load, double x, double y) noexcept {
    const double left = rocks::math::Floor(x - 0.5);
    const double top = rocks::math::Floor(y - 0.5);
    // 가운데 두 줄(0, 1)은 자리 0이고 바깥은 한 줄마다 1씩 멀다. 멀기의 합이 2를 넘는 texel은 뺀다.
    const auto ring = [](rocks::int32 index) noexcept { return index <= 0 ? -index : index - 1; };
    UpscaleColor color;
    double total = 0.0;
    for (rocks::int32 row = -2; row <= 3; ++row) {
        for (rocks::int32 column = -2; column <= 3; ++column) {
            if (ring(row) + ring(column) > 2) {
                continue;
            }

            const double weight =
                LanczosReference(x - 0.5 - left - column) * LanczosReference(y - 0.5 - top - row);
            color.Add(load(static_cast<rocks::int32>(left) + column,
                           static_cast<rocks::int32>(top) + row),
                      weight);
            total += weight;
        }
    }

    for (double& value : color.channel) {
        value /= total;
    }

    return color;
}

// 텍셀 모서리(정수 자리)에서 읽은 값에 Gaussian exp(−d²)를 곱해 더하고 그 Laplacian을 뺀다.
template <class Load>
UpscaleColor UpscaleGaussianReference(const Load& load, double x, double y,
                                      double sharpness) noexcept {
    UpscaleColor color;
    double total = 0.0;
    for (rocks::int32 row = -2; row <= 3; ++row) {
        for (rocks::int32 column = -2; column <= 3; ++column) {
            // 화소 중심에서 잰 거리가 3을 넘는 모서리는 뺀다.
            const double reachX = column - 0.5;
            const double reachY = row - 0.5;
            if (reachX * reachX + reachY * reachY > 9.0) {
                continue;
            }

            const double cornerX = rocks::math::Floor(x) + column;
            const double cornerY = rocks::math::Floor(y) + row;
            const double squared = (x - cornerX) * (x - cornerX) + (y - cornerY) * (y - cornerY);
            const double weight = rocks::platform::PlatformMath::Exp(-squared);
            color.Add(UpscaleBilinearReference(load, cornerX, cornerY),
                      weight * (1.0 - sharpness * (2.0 * squared - 2.0)));
            total += weight;
        }
    }

    for (double& value : color.channel) {
        value /= total;
    }

    return color;
}

template <class Load>
UpscaleColor UpscaleDirectionalReference(const Load& load, double x, double y) noexcept {
    const UpscaleColor corners[] = {UpscaleBilinearReference(load, x - 0.5, y - 0.5),
                                    UpscaleBilinearReference(load, x + 0.5, y - 0.5),
                                    UpscaleBilinearReference(load, x - 0.5, y + 0.5),
                                    UpscaleBilinearReference(load, x + 0.5, y + 0.5)};
    const double falling = corners[2].Luminance() - corners[1].Luminance();
    const double rising = corners[3].Luminance() - corners[0].Luminance();
    double alongX = falling + rising;
    double alongY = falling - rising;
    const double length =
        rocks::platform::PlatformMath::Sqrt(alongX * alongX + alongY * alongY + 6.0e-8);
    alongX *= 0.125 / length;
    alongY *= 0.125 / length;
    UpscaleColor color;
    color.Add(UpscaleBilinearReference(load, x - alongX, y - alongY), 0.625);
    color.Add(UpscaleBilinearReference(load, x + alongX, y + alongY), 0.625);
    for (const UpscaleColor& corner : corners) {
        color.Add(corner, -0.0625);
    }

    return color;
}

// Directional·Lanczos·Gaussian 가운데 하나다. gaussianSharpness는 Gaussian만 쓴다.
template <class Load>
UpscaleColor UpscaleFilterReference(rocks::render::UpscaleMethod method, const Load& load, double x,
                                    double y, double gaussianSharpness) noexcept {
    return method == rocks::render::UpscaleMethod::Directional
               ? UpscaleDirectionalReference(load, x, y)
           : method == rocks::render::UpscaleMethod::Lanczos
               ? UpscaleLanczosReference(load, x, y)
               : UpscaleGaussianReference(load, x, y, gaussianSharpness);
}

} // namespace sandbox
