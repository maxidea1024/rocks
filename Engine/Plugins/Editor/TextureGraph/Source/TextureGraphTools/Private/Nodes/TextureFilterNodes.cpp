#include "TextureNodeKernels.h"
#include "TextureNodeSettings.h"
#include "TexturePixels.h"

#include <TextureGraphTools/TextureNodeOptions.h>

// 이웃 화소를 읽는 필터 노드다(Docs/Design/TextureGraph.ko.md 5.5절). 그림 밖은 반대쪽 끝이므로
// 이음매 없는 그림은 필터를 거쳐도 이음매가 없다.
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

// 세로 흐림이 한 번에 처리하는 열 수다. 캐시 줄을 이어 읽게 묶는다.
constexpr usize BoxColumns = 32;

// 선을 따라 번지는 흐림이 읽는 횟수와 그 사이의 거리([-1, 1]에서)다.
constexpr uint32 LineBlurSamples = 64;
constexpr float LineBlurStep = 2.0f / static_cast<float>(LineBlurSamples);

// 흐림의 합이다. float로는 더하고 빼는 오차가 긴 줄에서 쌓인다.
struct ColorSum {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 0.0;

    void Add(const LinearColor& color) noexcept {
        r += static_cast<double>(color.r);
        g += static_cast<double>(color.g);
        b += static_cast<double>(color.b);
        a += static_cast<double>(color.a);
    }

    void Remove(const LinearColor& color) noexcept {
        r -= static_cast<double>(color.r);
        g -= static_cast<double>(color.g);
        b -= static_cast<double>(color.b);
        a -= static_cast<double>(color.a);
    }

    LinearColor Scaled(double scale) const noexcept {
        return LinearColor(static_cast<float>(r * scale), static_cast<float>(g * scale),
                           static_cast<float>(b * scale), static_cast<float>(a * scale));
    }
};

// 색 하나를 상자 끝 화소의 몫과 더해 낸다.
LinearColor BoxValue(const BoxBlurKernel& kernel, const ColorSum& sum, const LinearColor& before,
                     const LinearColor& after) noexcept {
    ColorSum total = sum;
    total.Add((before + after) * kernel.fraction);
    return total.Scaled(kernel.scale);
}

Result<void> BlurRows(const TextureNodeCall& call, const BoxBlurKernel& kernel,
                      const TextureImage& source, TextureImage& out) noexcept {
    return call.rows->Run(call.height, [&](usize begin, usize end) noexcept {
        for (usize y = begin; y < end; ++y) {
            const LinearColor* from = source.Row(static_cast<uint32>(y));
            LinearColor* to = out.Row(static_cast<uint32>(y));
            ColorSum sum;
            sum.Add(from[0]);
            for (usize at = 1; at <= kernel.whole; ++at) {
                sum.Add(from[kernel.Ahead(0, at)]);
                sum.Add(from[kernel.Behind(0, at)]);
            }

            for (usize x = 0; x < kernel.count; ++x) {
                const LinearColor& after = from[kernel.Ahead(x, kernel.whole + 1)];
                to[x] = BoxValue(kernel, sum, from[kernel.Behind(x, kernel.whole + 1)], after);
                sum.Add(after);
                sum.Remove(from[kernel.Behind(x, kernel.whole)]);
            }
        }
    });
}

Result<void> BlurColumns(const TextureNodeCall& call, const BoxBlurKernel& kernel,
                         const TextureImage& source, TextureImage& out) noexcept {
    const usize blocks = (call.width + BoxColumns - 1) / BoxColumns;
    return call.rows->Run(blocks, [&](usize begin, usize end) noexcept {
        const auto rowAt = [&source](usize y) noexcept {
            return source.Row(static_cast<uint32>(y));
        };
        for (usize block = begin; block < end; ++block) {
            const usize first = block * BoxColumns;
            const usize columns = math::Min(BoxColumns, call.width - first);
            ColorSum sums[BoxColumns];
            const auto addRow = [&](const LinearColor* row) noexcept {
                for (usize at = 0; at < columns; ++at) {
                    sums[at].Add(row[first + at]);
                }
            };
            addRow(rowAt(0));
            for (usize at = 1; at <= kernel.whole; ++at) {
                addRow(rowAt(kernel.Ahead(0, at)));
                addRow(rowAt(kernel.Behind(0, at)));
            }

            for (usize y = 0; y < kernel.count; ++y) {
                const LinearColor* after = rowAt(kernel.Ahead(y, kernel.whole + 1));
                const LinearColor* before = rowAt(kernel.Behind(y, kernel.whole + 1));
                const LinearColor* leaving = rowAt(kernel.Behind(y, kernel.whole));
                LinearColor* to = out.Row(static_cast<uint32>(y));
                for (usize at = 0; at < columns; ++at) {
                    const usize x = first + at;
                    to[x] = BoxValue(kernel, sums[at], before[x], after[x]);
                    sums[at].Add(after[x]);
                    sums[at].Remove(leaving[x]);
                }
            }
        }
    });
}

// (x, y)에서 (dx, dy) 떨어진 화소다. 거리는 한 화소까지다.
template <typename Reader>
float RedAt(const TextureNodeCall& call, const Reader& image, uint32 x, uint32 y, int32 dx,
            int32 dy) noexcept {
    const uint32 column = (x + call.width + static_cast<uint32>(dx)) % call.width;
    const uint32 row = (y + call.height + static_cast<uint32>(dy)) % call.height;
    return image.At(column, row).r;
}

// 선을 따라 고르게 읽어 평균한다. Radius는 선의 반 길이이고, Radial은 그림 폭의 반만큼 떨어진 곳의
// 길이다.
Result<void> RunLineBlur(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    const bool radial = call.Choice<TextureBlurKind>(2) == TextureBlurKind::Radial;
    const float radius = math::Max(call.Float(1), 0.0f);
    const float angle = math::DegreesToRadians(call.Float(3));
    const float aspect = static_cast<float>(call.width) / static_cast<float>(call.height);
    const Vec2 along(PlatformMath::Cos(angle) * radius, PlatformMath::Sin(angle) * radius * aspect);
    const Vec2 center = call.Vector(4);
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const Vec2 reach =
            radial ? Vec2((u - center.x) * radius * 2.0f, (v - center.y) * radius * 2.0f) : along;
        LinearColor sum(0.0f, 0.0f, 0.0f, 0.0f);
        for (uint32 at = 0; at < LineBlurSamples; ++at) {
            const float offset = (static_cast<float>(at) + 0.5f) * LineBlurStep - 1.0f;
            sum += SampleTextureWrapped(image, u + reach.x * offset, v + reach.y * offset);
        }

        return sum / static_cast<float>(LineBlurSamples);
    });
}

} // namespace

Result<void> RunTextureBlurNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    if (image.IsConstant()) {
        return out.TrySetConstant(image.At(0, 0));
    }

    if (call.Choice<TextureBlurKind>(2) != TextureBlurKind::Gaussian) {
        return RunLineBlur(call, out);
    }

    TextureImage other(*call.allocator);
    if (auto sized = out.TryAllocate(call.width, call.height); !sized) {
        return sized;
    }

    if (auto sized = other.TryAllocate(call.width, call.height); !sized) {
        return sized;
    }

    const float radius = BoxBlurRadiusOf(call);
    const BoxBlurKernel across(call.width, radius);
    const BoxBlurKernel down(call.height, radius);
    // 여섯 번을 번갈아 쓰면 마지막 결과가 out에 남는다.
    static_assert(BoxBlurPasses * 2 % 2 == 0);
    const TextureImage* source = &image;
    TextureImage* targets[] = {&other, &out};
    for (uint32 pass = 0; pass < BoxBlurPasses * 2; ++pass) {
        TextureImage& target = *targets[pass % 2];
        auto blurred = pass < BoxBlurPasses ? BlurRows(call, across, *source, target)
                                            : BlurColumns(call, down, *source, target);
        if (!blurred) {
            return blurred;
        }

        source = &target;
    }

    return Result<void>::Success();
}

Result<void> RunTextureWarpNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    if (image.IsConstant()) {
        return out.TrySetConstant(image.At(0, 0));
    }

    const TexturePixelReader offsets(*call.images[1]);
    const float intensity = call.Float(2);
    const float stepU = 1.0f / static_cast<float>(call.width);
    const float stepV = 1.0f / static_cast<float>(call.height);
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& offset = offsets.At(x, y);
        return SampleTextureWrapped(
            image, (static_cast<float>(x) + 0.5f) * stepU + (offset.r - 0.5f) * intensity,
            (static_cast<float>(y) + 0.5f) * stepV + (offset.g - 0.5f) * intensity);
    });
}

Result<void> RunTextureNormalNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& height = *call.images[0];
    if (height.IsConstant()) {
        // 평평한 면이다.
        return out.TrySetConstant(LinearColor(0.5f, 0.5f, 1.0f, 1.0f));
    }

    // 가로와 세로 모두 그림 폭을 1로 본 기울기다.
    const float scale = call.Float(1) * NormalHeightScale * static_cast<float>(call.width) * 0.5f;
    const float greenSign =
        call.Choice<TextureNormalFormat>(2) == TextureNormalFormat::OpenGl ? 1.0f : -1.0f;
    const TexturePixelReader reader(height);
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        const float slopeX = (RedAt(call, reader, x, y, 1, 0) - RedAt(call, reader, x, y, -1, 0));
        const float slopeY = (RedAt(call, reader, x, y, 0, 1) - RedAt(call, reader, x, y, 0, -1));
        const float normalX = -slopeX * scale;
        const float normalY = slopeY * scale * greenSign;
        const float length = PlatformMath::Sqrt(normalX * normalX + normalY * normalY + 1.0f);
        return LinearColor(normalX / length * 0.5f + 0.5f, normalY / length * 0.5f + 0.5f,
                           1.0f / length * 0.5f + 0.5f, 1.0f);
    });
}

Result<void> RunTextureEdgeNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    if (image.IsConstant()) {
        return out.TrySetConstant(LinearColor::Black());
    }

    const float stepU = 1.0f / static_cast<float>(call.width);
    const float reachU = math::Max(call.Float(1), stepU);
    // 세로도 같은 화소 수만큼 떨어진 곳을 본다.
    const float reachV = reachU * static_cast<float>(call.width) / static_cast<float>(call.height);
    const float strength = call.Float(2);
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const auto at = [&](float dx, float dy) noexcept {
            return SampleTextureWrapped(image, u + dx * reachU, v + dy * reachV).Luminance();
        };
        const float topLeft = at(-1, -1);
        const float topRight = at(1, -1);
        const float bottomLeft = at(-1, 1);
        const float bottomRight = at(1, 1);
        // Sobel이다. 무게의 합(4)으로 나눠 검정과 흰색의 경계가 1이 된다.
        const float dx =
            (topRight + 2.0f * at(1, 0) + bottomRight) - (topLeft + 2.0f * at(-1, 0) + bottomLeft);
        const float dy =
            (bottomLeft + 2.0f * at(0, 1) + bottomRight) - (topLeft + 2.0f * at(0, -1) + topRight);
        return GrayColor(Saturate(PlatformMath::Sqrt(dx * dx + dy * dy) * 0.25f * strength));
    });
}

Result<void> RunTextureTransformNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    if (image.IsConstant()) {
        return out.TrySetConstant(image.At(0, 0));
    }

    const Vec2 offset = call.Vector(1);
    const float angle = math::DegreesToRadians(call.Float(2));
    const float cosine = PlatformMath::Cos(angle);
    const float sine = PlatformMath::Sin(angle);
    const Vec2 tiling = call.Vector(3);
    const uint32 samples = TransformSamplesOf(tiling);
    const float sampleStep = 1.0f / static_cast<float>(samples);
    const float stepU = 1.0f / static_cast<float>(call.width);
    const float stepV = 1.0f / static_cast<float>(call.height);
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        LinearColor sum(0.0f, 0.0f, 0.0f, 0.0f);
        for (uint32 row = 0; row < samples; ++row) {
            for (uint32 column = 0; column < samples; ++column) {
                const float subX = (static_cast<float>(column) + 0.5f) * sampleStep;
                const float subY = (static_cast<float>(row) + 0.5f) * sampleStep;
                const float px = (static_cast<float>(x) + subX) * stepU - 0.5f;
                const float py = (static_cast<float>(y) + subY) * stepV - 0.5f;
                sum += SampleTextureWrapped(image,
                                            (px * cosine + py * sine) * tiling.x + 0.5f - offset.x,
                                            (py * cosine - px * sine) * tiling.y + 0.5f - offset.y);
            }
        }

        return sum / static_cast<float>(samples * samples);
    });
}

} // namespace rocks::texturegraph
