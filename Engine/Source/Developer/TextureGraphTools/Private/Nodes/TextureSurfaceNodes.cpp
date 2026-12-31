#include "TextureNodeKernels.h"
#include "TexturePixels.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>

// 높이와 노멀과 마스크에서 표면의 성질을 뽑는 노드다(Docs/Design/TextureGraph.ko.md 5.5절).
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

// 가림을 재는 방향과 방향마다의 걸음 수다.
constexpr uint32 OcclusionDirections = 8;
constexpr uint32 OcclusionSteps = 6;

Vec2 NormalSlope(const LinearColor& normal) noexcept {
    return Vec2(normal.r * 2.0f - 1.0f, normal.g * 2.0f - 1.0f);
}

// 한 줄의 제곱 거리 변환이다(Felzenszwalb). 줄의 양 끝은 이어져 있다. source[i]는 i 자리의 제곱
// 거리(없으면 NumericLimits<float>::Max())이고 결과는 같은 자리의 가장 가까운 점까지다.
class WrappedDistanceLine {
public:
    explicit WrappedDistanceLine(Allocator& allocator) noexcept
        : sites_(allocator), starts_(allocator) {
    }

    Result<void> TryReserve(usize length) noexcept {
        if (auto sized = sites_.TryResize(length * Periods); !sized) {
            return sized;
        }

        return starts_.TryResize(length * Periods + 1);
    }

    void Transform(const float* source, float* out, usize length) noexcept {
        const auto period = static_cast<int64>(length);
        usize count = 0;
        // 앞뒤로 한 번씩 더 이은 줄의 포물선 아래쪽 선이다.
        for (int64 at = -period; at < period * 2; ++at) {
            const float value = source[static_cast<usize>((at + period) % period)];
            if (value == NumericLimits<float>::Max()) {
                continue;
            }

            double start = -NumericLimits<double>::Max();
            while (count > 0) {
                start = Crossing(source, sites_[count - 1], at, period);
                if (start > starts_[count - 1]) {
                    break;
                }

                --count;
            }

            sites_[count] = at;
            starts_[count] = count == 0 ? -NumericLimits<double>::Max() : start;
            ++count;
        }

        usize site = 0;
        for (usize at = 0; at < length; ++at) {
            if (count == 0) {
                out[at] = NumericLimits<float>::Max();
                continue;
            }

            while (site + 1 < count && starts_[site + 1] <= static_cast<double>(at)) {
                ++site;
            }

            const auto offset = static_cast<float>(static_cast<int64>(at) - sites_[site]);
            out[at] =
                offset * offset + source[static_cast<usize>((sites_[site] + period) % period)];
        }
    }

private:
    static constexpr usize Periods = 3;

    // 두 포물선이 만나는 자리다. left < right다.
    static double Crossing(const float* source, int64 left, int64 right, int64 period) noexcept {
        const auto leftValue = static_cast<double>(source[(left + period) % period]);
        const auto rightValue = static_cast<double>(source[(right + period) % period]);
        const auto leftAt = static_cast<double>(left);
        const auto rightAt = static_cast<double>(right);
        return (rightValue + rightAt * rightAt - leftValue - leftAt * leftAt) /
               (2.0 * (rightAt - leftAt));
    }

    Array<int64> sites_;
    Array<double> starts_;
};

// squared를 가로와 세로로 변환한다. 한 줄이 선형 시간이라 부른 스레드에서 차례로 한다.
Result<void> TransformDistanceRows(const TextureNodeCall& call, Array<float>& squared) noexcept {
    WrappedDistanceLine line(*call.allocator);
    Array<float> source(*call.allocator);
    Array<float> result(*call.allocator);
    const usize longest = math::Max(call.width, call.height);
    if (!line.TryReserve(longest) || !source.TryResize(longest) || !result.TryResize(longest)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize y = 0; y < call.height; ++y) {
        float* row = squared.Data() + y * call.width;
        line.Transform(row, result.Data(), call.width);
        for (usize x = 0; x < call.width; ++x) {
            row[x] = result[x];
        }
    }

    for (usize x = 0; x < call.width; ++x) {
        for (usize y = 0; y < call.height; ++y) {
            source[y] = squared[y * call.width + x];
        }

        line.Transform(source.Data(), result.Data(), call.height);
        for (usize y = 0; y < call.height; ++y) {
            squared[y * call.width + x] = result[y];
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RunTextureNormalBlendNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader base(*call.images[0]);
    const TexturePixelReader detail(*call.images[1]);
    const float strength = call.Float(2);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        // 두 노멀의 기울기를 더하고 높이 성분을 곱한다(whiteout 방식).
        const LinearColor& baseColor = base.At(x, y);
        const LinearColor& detailColor = detail.At(x, y);
        const Vec2 slope = NormalSlope(baseColor) + NormalSlope(detailColor) * strength;
        const float up = math::Max((baseColor.b * 2.0f - 1.0f) * (detailColor.b * 2.0f - 1.0f),
                                   math::KindaSmallNumber<float>);
        const float scale = 0.5f / PlatformMath::Sqrt(slope.LengthSquared() + up * up);
        return LinearColor(slope.x * scale + 0.5f, slope.y * scale + 0.5f, up * scale + 0.5f,
                           baseColor.a);
    });
}

Result<void> RunTextureOcclusionNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& height = *call.images[0];
    if (height.IsConstant()) {
        return out.TrySetConstant(LinearColor::White());
    }

    const float radius = math::Max(call.Float(1), 1.0f / static_cast<float>(call.width));
    const float depth = call.Float(2);
    const float strength = call.Float(3);
    const float aspect = static_cast<float>(call.width) / static_cast<float>(call.height);
    Vec2 directions[OcclusionDirections];
    for (uint32 at = 0; at < OcclusionDirections; ++at) {
        const float angle =
            math::TwoPi<float> * static_cast<float>(at) / static_cast<float>(OcclusionDirections);
        directions[at] = Vec2(PlatformMath::Cos(angle), PlatformMath::Sin(angle));
    }

    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const float center = SampleTextureWrapped(height, u, v).r;
        float hidden = 0.0f;
        for (const Vec2& direction : directions) {
            // 그 방향에서 하늘을 가리는 가장 높은 각도의 기울기다.
            float horizon = 0.0f;
            for (uint32 step = 1; step <= OcclusionSteps; ++step) {
                const float distance =
                    radius * static_cast<float>(step) / static_cast<float>(OcclusionSteps);
                const float sample = SampleTextureWrapped(height, u + direction.x * distance,
                                                          v + direction.y * distance * aspect)
                                         .r;
                horizon = math::Max(horizon, (sample - center) * depth / distance);
            }

            // 기울기를 각도의 sin으로 바꾼다.
            hidden += horizon / PlatformMath::Sqrt(1.0f + horizon * horizon);
        }

        return GrayColor(
            Saturate(1.0f - hidden / static_cast<float>(OcclusionDirections) * strength));
    });
}

Result<void> RunTextureCurvatureNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& height = *call.images[0];
    if (height.IsConstant()) {
        return out.TrySetConstant(GrayColor(0.5f));
    }

    const float reachU = math::Max(call.Float(1), 1.0f / static_cast<float>(call.width));
    const float reachV = reachU * static_cast<float>(call.width) / static_cast<float>(call.height);
    const float strength = call.Float(2);
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const auto at = [&](float du, float dv) noexcept {
            return SampleTextureWrapped(height, u + du, v + dv).r;
        };
        const float around =
            (at(-reachU, 0.0f) + at(reachU, 0.0f) + at(0.0f, -reachV) + at(0.0f, reachV)) * 0.25f;
        return GrayColor(Saturate((at(0.0f, 0.0f) - around) * strength + 0.5f));
    });
}

Result<void> RunTextureDistanceNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader mask(*call.images[0]);
    const float threshold = call.Float(1);
    if (call.images[0]->IsConstant()) {
        return out.TrySetConstant(GrayColor(mask.At(0, 0).Luminance() >= threshold ? 1.0f : 0.0f));
    }

    Array<float> squared(*call.allocator);
    if (auto sized = squared.TryResize(static_cast<usize>(call.width) * call.height); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < call.height; ++y) {
        for (uint32 x = 0; x < call.width; ++x) {
            squared[static_cast<usize>(y) * call.width + x] =
                mask.At(x, y).Luminance() >= threshold ? 0.0f : NumericLimits<float>::Max();
        }
    }

    if (auto transformed = TransformDistanceRows(call, squared); !transformed) {
        return transformed;
    }

    const float reach = math::Max(call.Float(2) * static_cast<float>(call.width), 1.0f);
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        const float distance = squared[static_cast<usize>(y) * call.width + x];
        // 흰 곳이 없는 마스크는 모두 검정이다.
        return GrayColor(distance == NumericLimits<float>::Max()
                             ? 0.0f
                             : Saturate(1.0f - PlatformMath::Sqrt(distance) / reach));
    });
}

} // namespace rocks::texturegraph
