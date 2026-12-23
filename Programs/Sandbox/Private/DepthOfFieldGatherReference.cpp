#include "DepthOfFieldGatherReference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>

namespace sandbox::dof_test {

using post_test::SampleWrapped;

namespace {

using namespace rocks;
using Kind = render::DepthOfFieldGatherKind;
using platform::PlatformMath;

constexpr float Pi = math::Pi<float>;
constexpr float SlightRadius = 3.0f;
constexpr float Unreachable = render::DepthOfFieldUnreachableRadius;
constexpr int32 LutCenter = static_cast<int32>(render::DepthOfFieldBokehLutSize) / 2;
constexpr uint32 MaxDensityChanges = 3;
// 장치의 sin·cos·곱셈 덧셈 오차보다 넉넉한 경계 폭이다(입력 픽셀, 교차 정도, 잡음 값, CoC 비교).
constexpr float PositionMargin = 1.0e-3f;
constexpr float ValueMargin = 1.0e-4f;
// 하드웨어 bilinear(8 bit 자리)로 읽은 모서리 배율의 오차와, 그 오차가 색을 이만큼 넘게 바꿀 수
// 있으면 판정하지 않는 값이다.
constexpr double EdgeFactorError = 1.0 / 512.0;
constexpr double EdgeFactorColorLimit = 0.01;

float Saturate(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

float Fraction(float value) noexcept {
    return value - PlatformMath::Floor(value);
}

float SafeRcp(double value) noexcept {
    return value > 0.0 ? static_cast<float>(1.0 / value) : 0.0f;
}

struct Sample {
    float color[4] = {};
    float coc = 0.0f;
    float intersection = 1.0f;
};

struct Pair {
    Vec2 first;
    Vec2 second;
};

struct Tile {
    bool gathers = false;
    bool sameCoc = false;
    float radius = 0.0f;
    float closest = 0.0f;
    float intersectable = Unreachable;
};

struct Bucket {
    double color[4] = {};
    double coc = 0.0;
    double cocSquare = 0.0;
    double weight = 0.0;

    void Add(const Sample& sample, double amount) noexcept {
        for (uint32 channel = 0; channel < 4; ++channel) {
            color[channel] += sample.color[channel] * amount;
        }

        coc += sample.coc * amount;
        cocSquare += double{sample.coc} * sample.coc * amount;
        weight += amount;
    }

    void Scale(double scale) noexcept {
        for (double& channel : color) {
            channel *= scale;
        }

        coc *= scale;
        cocSquare *= scale;
        weight *= scale;
    }

    void Merge(const Bucket& other) noexcept {
        for (uint32 channel = 0; channel < 4; ++channel) {
            color[channel] += other.color[channel];
        }

        coc += other.coc;
        cocSquare += other.cocSquare;
        weight += other.weight;
    }
};

// 고리 묶음 하나를 이전·현재로 나누는 경계다.
struct RingBorder {
    float border = 0.0f;
    float closeLimit = -Unreachable;
    float farLimit = 2.0f * Unreachable;
    bool first = true;
};

// 픽셀 하나의 계산이다.
class Gather {
public:
    Gather(const GatherSource& source, IntVec2 pixel) noexcept
        : source_(source), plan_(*source.plan), pixel_(pixel),
          low_(source.kind == Kind::ForegroundLow || source.kind == Kind::BackgroundLow),
          slight_(source.kind == Kind::SlightOutOfFocus) {
        const IntVec2 input = plan_.preprocessSize;
        const IntVec2 output = plan_.gatherSize;
        center_ = Vec2((static_cast<float>(pixel.x) + 0.5f) *
                           (static_cast<float>(input.x) / static_cast<float>(output.x)),
                       (static_cast<float>(pixel.y) + 0.5f) *
                           (static_cast<float>(input.y) / static_cast<float>(output.y)));
        const float radius = 0.48f * math::Sqrt(Noise(0));
        const float turn = 2.0f * Pi * Noise(1);
        noise_ = Vec2(radius * math::Cos(turn), radius * math::Sin(turn));
        petzval_ = PetzvalReference(
            plan_.petzval, double{center_.x} / static_cast<double>(input.x) * 2.0 - 1.0,
            double{center_.y} / static_cast<double>(input.y) * 2.0 - 1.0, true);
    }

    GatherPixel Run() noexcept {
        const Tile tile = PlanTile();
        const bool holes = source_.kind == Kind::ForegroundHoleFilling;
        result_.alpha = holes ? 1.0 : 0.0;
        if (tile.gathers) {
            const bool canBeFast = !holes && !slight_;
            result_.path = canBeFast && tile.sameCoc ? GatherPath::Fast : GatherPath::Full;
            if (result_.path == GatherPath::Fast) {
                RunFast(tile);
            } else if (holes) {
                RunHoles(tile);
            } else if (slight_) {
                RunSlight(tile);
            } else if (IsForeground()) {
                RunForeground(tile);
            } else {
                RunBackground(tile);
            }
        }

        result_.occlusion[1] = math::Max(result_.occlusion[1], 1.0);
        return result_;
    }

private:
    bool IsForeground() const noexcept {
        return source_.kind == Kind::ForegroundLow || source_.kind == Kind::Foreground;
    }

    float Noise(uint32 frame) noexcept {
        const float shift = static_cast<float>(frame) * 0.695f;
        const float x = static_cast<float>(pixel_.x) + shift * 47.0f;
        const float y = static_cast<float>(pixel_.y) + shift * 17.0f;
        const float value = Fraction(52.9829189f * Fraction(x * 0.06711056f + y * 0.00583715f));
        // 0과 1 가까이는 반올림에 따라 반대쪽으로 넘어간다.
        result_.ambiguous |= value < 1.0e-3f || value > 1.0f - 1.0e-3f;
        return value;
    }

    Tile PlanTile() const noexcept {
        const IntVec2 at(pixel_.x / render::DepthOfFieldTileSize,
                         pixel_.y / render::DepthOfFieldTileSize);
        const float* foreground = source_.tileForeground->Texel(at.x, at.y);
        const float* background = source_.tileBackground->Texel(at.x, at.y);
        float smallest = -foreground[1];
        Tile tile;
        tile.radius = -foreground[0];
        tile.closest = foreground[0];
        if (slight_) {
            const bool hasForeground = foreground[0] < 0.0f;
            const bool hasBackground = background[0] > 0.0f;
            smallest = math::Min(hasForeground ? -foreground[1] : Unreachable,
                                 hasBackground ? background[1] : Unreachable);
            tile.radius = math::Max(-foreground[0], background[0]);
            tile.gathers = smallest <= SlightRadius;
            return tile;
        }

        if (source_.kind >= Kind::BackgroundLow) {
            smallest = background[1];
            tile.radius = background[0];
            tile.closest = background[1];
            tile.intersectable = background[2];
        }

        tile.sameCoc = tile.radius - smallest < tile.radius * 0.05f;
        tile.gathers = tile.radius > 2.0f;
        if (source_.kind == Kind::ForegroundHoleFilling) {
            tile.gathers = tile.gathers && !tile.sameCoc && smallest <= SlightRadius;
        }

        return tile;
    }

    // 표본 자리에 Petzval 역변환을 건다(낮은 품질은 그대로).
    Vec2 Stretch(Vec2 offset) const noexcept {
        if (low_ || !plan_.petzval.Active()) {
            return offset;
        }

        return Vec2(static_cast<float>(petzval_.xx * offset.x + petzval_.xy * offset.y),
                    static_cast<float>(petzval_.xy * offset.x + petzval_.yy * offset.y));
    }

    void MakeKernel(float radius, float rings, bool filtered) noexcept {
        kernelCenter_ = center_;
        spacing_ = 1.0f;
        width_ = 1.0f;
        mip_ = 0;
        if (!slight_) {
            spacing_ = radius / (rings + 0.5f);
            const int32 level =
                math::Max(math::FloorToInt32(0.5f + PlatformMath::Log2(spacing_)), 0);
            width_ = static_cast<float>(1 << level);
            mip_ = math::Min(level, plan_.mipCount - 1);
            const float range =
                filtered ? math::Max(radius - rings - width_, 0.0f) / (rings + 0.5f) : spacing_;
            kernelCenter_ = Vec2(center_.x + noise_.x * range, center_.y + noise_.y * range);
        }

        farthest_ = Vec2(static_cast<float>(plan_.preprocessSize.x) - 0.5f * width_,
                         static_cast<float>(plan_.preprocessSize.y) - 0.5f * width_);
    }

    float InsideAxis(float value, float farthest) const noexcept {
        if (!low_) {
            value = math::Abs(value);
            value = math::Min(value, 2.0f * farthest - value);
        }

        return math::Max(math::Min(value, farthest), 0.0f);
    }

    int32 TexelAxis(float value, float farthest) noexcept {
        const float inside = InsideAxis(value, farthest);
        const float texelSize = static_cast<float>(1 << mip_);
        const float texel = inside / texelSize;
        const float nearest = PlatformMath::Floor(texel + 0.5f);
        // 0쪽 경계는 어느 쪽이든 texel 0이고, 끝에서 잘린 값은 장치마다 같다.
        if (nearest >= 1.0f && inside != farthest &&
            math::Abs(texel - nearest) * texelSize < PositionMargin) {
            result_.ambiguous = true;
        }

        return static_cast<int32>(texel);
    }

    Sample Fetch(Vec2 offset) noexcept {
        const int32 x = TexelAxis(kernelCenter_.x + offset.x, farthest_.x);
        const int32 y = TexelAxis(kernelCenter_.y + offset.y, farthest_.y);
        const float* texel = source_.color[mip_]->Texel(x, y);
        Sample sample;
        for (uint32 channel = 0; channel < 3; ++channel) {
            sample.color[channel] = texel[channel];
        }

        sample.color[3] = plan_.alpha ? texel[3] : 1.0f;
        sample.coc = plan_.alpha ? source_.coc[mip_]->At(x, y, 0) : texel[3];
        return sample;
    }

    float Intersection(float coc, float reach) noexcept {
        const float sharpness = slight_ ? 4.0f : 1.0f / width_;
        const float value = (math::Abs(coc) - reach) * sharpness + 0.5f;
        result_.ambiguous |= math::Abs(value) < ValueMargin;
        return Saturate(value);
    }

    float Weight(float coc) const noexcept {
        return low_ ? 1.0f : 1.0f / (Pi * math::Max(coc * coc, 0.0625f));
    }

    float Soften(float value) const noexcept {
        return low_ ? value : value * value * (3.0f - 2.0f * value);
    }

    // 정사각 고리의 자리다(셰이더 DepthOfFieldSquareOffset).
    static IntVec2 Square(int32 ring, int32 index) noexcept {
        if (index < ring) {
            return IntVec2(ring, index);
        }

        return index < 3 * ring ? IntVec2(2 * ring - index, ring)
                                : IntVec2(-ring, 4 * ring - index);
    }

    Vec2 LutOffset(IntVec2 square, float sign) const noexcept {
        const int32 direction = sign < 0.0f ? -1 : 1;
        const float* texel = source_.bokehLut->Texel(LutCenter + direction * square.x,
                                                     LutCenter + direction * square.y);
        // 전경은 조리개가 뒤집혀 맺힌다.
        const bool foreground = source_.kind == render::DepthOfFieldGatherKind::Foreground ||
                                source_.kind == render::DepthOfFieldGatherKind::ForegroundLow;
        const float reach = foreground ? -spacing_ : spacing_;
        return Vec2(texel[0] * reach, texel[1] * reach);
    }

    Pair Offsets(int32 ring, int32 index, int32 pairs) const noexcept {
        Pair pair;
        if (slight_) {
            const IntVec2 square = Square(ring, index);
            pair.first = Vec2(static_cast<float>(square.x), static_cast<float>(square.y));
            pair.second = Vec2(-pair.first.x, -pair.first.y);
            return pair;
        }

        if (source_.bokehLut != nullptr) {
            // 자리 = index × 4 × ring ÷ pairs를 정수로 나눈다.
            const int32 lower = index * 4 * ring / pairs;
            const float blend =
                static_cast<float>(index * 4 * ring - lower * pairs) / static_cast<float>(pairs);
            const IntVec2 square = Square(ring, lower);
            pair.first = LutOffset(square, 1.0f);
            pair.second = LutOffset(square, -1.0f);
            if (pairs < 4 * ring) {
                const IntVec2 next = Square(ring, lower + 1);
                const Vec2 nextFirst = LutOffset(next, 1.0f);
                const Vec2 nextSecond = LutOffset(next, -1.0f);
                pair.first = Vec2(math::Lerp(pair.first.x, nextFirst.x, blend),
                                  math::Lerp(pair.first.y, nextFirst.y, blend));
                pair.second = Vec2(math::Lerp(pair.second.x, nextSecond.x, blend),
                                   math::Lerp(pair.second.y, nextSecond.y, blend));
            }

            return pair;
        }

        float turn = static_cast<float>(index) + 1.0f + (ring % 2 == 0 ? 0.5f : 0.0f);
        turn += low_ ? 0.2f * static_cast<float>(ring) : 0.0f;
        const float angle = Pi * turn / static_cast<float>(pairs);
        const float reach = static_cast<float>(ring) * spacing_;
        pair.first = Vec2(math::Cos(angle) / source_.squeeze * reach, math::Sin(angle) * reach);
        pair.second = Vec2(-pair.first.x, -pair.first.y);
        return pair;
    }

    // 모서리 배율 LUT의 wrap bilinear 표본이다.
    float EdgeFactor(Vec2 direction) const noexcept {
        return static_cast<float>(SampleWrapped(*source_.bokehLut, direction.x, direction.y));
    }

    void FetchPair(int32 ring, int32 index, Sample& a, Sample& b) noexcept {
        const Pair offsets = Offsets(ring, index, 4 * ring);
        a = Fetch(Stretch(offsets.first));
        b = Fetch(Stretch(offsets.second));
        float reach = static_cast<float>(ring) * spacing_;
        if (slight_) {
            const Vec2 toSample(offsets.first.x * source_.squeeze, offsets.first.y);
            reach = math::Sqrt(toSample.x * toSample.x + toSample.y * toSample.y);
            if (source_.bokehLut != nullptr) {
                const float scale = 15.0f / 32.0f / reach;
                const Vec2 lookup(toSample.x * scale, toSample.y * scale);
                a.coc *= EdgeFactor(Vec2(-lookup.x, -lookup.y));
                b.coc *= EdgeFactor(lookup);
            }
        }

        a.intersection = Intersection(a.coc, reach);
        b.intersection = Intersection(b.coc, reach);
    }

    void RunFast(const Tile& tile) noexcept {
        const int32 rings = low_ ? plan_.ringCount - 1 : plan_.ringCount;
        const int32 pairsPerRing = low_ ? 3 : 4;
        MakeKernel(tile.radius, static_cast<float>(rings), true);
        double sum[4] = {};
        const auto add = [this, &sum](Vec2 offset) noexcept {
            const Image& image = *source_.color[mip_];
            const float scale = 1.0f / static_cast<float>(1 << mip_);
            const float x = InsideAxis(kernelCenter_.x + offset.x, farthest_.x) * scale - 0.5f;
            const float y = InsideAxis(kernelCenter_.y + offset.y, farthest_.y) * scale - 0.5f;
            const int32 left = math::FloorToInt32(x);
            const int32 top = math::FloorToInt32(y);
            const IntVec2 last(image.Size().x - 1, image.Size().y - 1);
            for (int32 corner = 0; corner < 4; ++corner) {
                const int32 dx = corner % 2;
                const int32 dy = corner / 2;
                const float blendX = x - static_cast<float>(left);
                const float blendY = y - static_cast<float>(top);
                const float amount =
                    (dx == 0 ? 1.0f - blendX : blendX) * (dy == 0 ? 1.0f - blendY : blendY);
                const float* texel = image.Texel(math::Clamp(left + dx, 0, last.x),
                                                 math::Clamp(top + dy, 0, last.y));
                for (uint32 channel = 0; channel < 4; ++channel) {
                    sum[channel] += texel[channel] * amount;
                }
            }
        };
        add(Vec2(0.0f, 0.0f));
        for (int32 ring = 1; ring <= rings; ++ring) {
            for (int32 index = 0; index < pairsPerRing * ring; ++index) {
                const Pair offsets = Offsets(ring, index, pairsPerRing * ring);
                add(Stretch(offsets.first));
                add(Stretch(offsets.second));
            }
        }

        const double count = 1.0 + pairsPerRing * rings * (rings + 1);
        const bool foreground = IsForeground();
        result_.alpha = foreground ? Saturate(tile.radius - 2.0f) : 1.0;
        for (uint32 channel = 0; channel < 4; ++channel) {
            result_.color[channel] = sum[channel] / count * result_.alpha;
        }

        if (!foreground) {
            result_.occlusion[0] = tile.radius;
        }
    }

    void RunForeground(const Tile& tile) noexcept {
        const int32 rings = plan_.ringCount;
        MakeKernel(tile.radius, static_cast<float>(rings), false);
        double layers[2][4] = {};
        double weights[2] = {};
        double covered = 0.0;
        const auto add = [&](const Sample& sample, float coc, float intersection) noexcept {
            const float fade = Saturate(-coc - 2.0f);
            const double weight = double{intersection} * fade * fade * Weight(coc);
            const double behind = Soften(Saturate((coc - tile.closest) * 0.5f));
            const double amounts[2] = {(1.0 - behind) * weight, behind * weight};
            for (uint32 layer = 0; layer < 2; ++layer) {
                weights[layer] += amounts[layer];
                for (uint32 channel = 0; channel < 4; ++channel) {
                    layers[layer][channel] += sample.color[channel] * amounts[layer];
                }
            }

            covered += fade;
        };
        const Sample middle = Fetch(Vec2(0.0f, 0.0f));
        add(middle, middle.coc, 1.0f);
        for (int32 ring = 1; ring <= rings; ++ring) {
            for (int32 index = 0; index < 4 * ring; ++index) {
                Sample a;
                Sample b;
                FetchPair(ring, index, a, b);
                const Sample closer = b.coc > a.coc ? a : b;
                add(a, closer.coc, closer.intersection);
                add(b, closer.coc, closer.intersection);
            }
        }

        const float count = 1.0f + 4.0f * static_cast<float>(rings * (rings + 1));
        const float widest =
            tile.radius * (static_cast<float>(rings) + 0.5f) / static_cast<float>(rings);
        const double opacity =
            weights[1] > 0.0 ? math::Clamp(weights[0] / (double{count} * Weight(widest)), 0.0, 1.0)
                             : 1.0;
        result_.alpha = weights[0] + weights[1] > 0.0 ? covered / count : 0.0;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const double front = layers[0][channel] * SafeRcp(weights[0]);
            const double back = layers[1][channel] * SafeRcp(weights[1]);
            result_.color[channel] = (back + (front - back) * opacity) * result_.alpha;
        }
    }

    void RunHoles(const Tile& tile) noexcept {
        MakeKernel(tile.radius, static_cast<float>(plan_.ringCount), false);
        double color[4] = {};
        double weight = 0.0;
        float nearest = Unreachable;
        const auto add = [&](const Sample& sample, float reach) noexcept {
            if (sample.coc < -2.0f) {
                nearest = math::Min(nearest, reach);
                return;
            }

            weight += sample.intersection;
            for (uint32 channel = 0; channel < 4; ++channel) {
                color[channel] += double{sample.color[channel]} * sample.intersection;
            }
        };
        add(Fetch(Vec2(0.0f, 0.0f)), 0.0f);
        for (int32 ring = 1; ring <= plan_.ringCount; ++ring) {
            for (int32 index = 0; index < 4 * ring; ++index) {
                Sample a;
                Sample b;
                FetchPair(ring, index, a, b);
                const float widest = math::Max(a.intersection, b.intersection);
                if (a.coc < 0.0f && b.coc > a.coc) {
                    b.intersection = widest;
                } else if (b.coc < 0.0f && a.coc > b.coc) {
                    a.intersection = widest;
                }

                add(a, static_cast<float>(ring) * spacing_);
                add(b, static_cast<float>(ring) * spacing_);
            }
        }

        if (nearest < Unreachable && weight > 0.0) {
            result_.alpha = nearest / tile.radius;
            for (uint32 channel = 0; channel < 4; ++channel) {
                result_.color[channel] = color[channel] / weight * (1.0 - result_.alpha);
            }
        }
    }

    void RunSlight(const Tile& tile) noexcept {
        MakeKernel(tile.radius, 0.0f, false);
        const int32 rings = static_cast<int32>(math::Min(tile.radius, SlightRadius) + 0.5f);
        double color[4] = {};
        double colorWeight = 0.0;
        double opacity = 0.0;
        double opacityWeight = 0.0;
        double uncertain = 0.0;
        float brightest = 1.0f;
        const auto add = [&](const Sample& sample, float intersection, float weight) noexcept {
            const double amount =
                double{intersection} * weight * Saturate(SlightRadius - math::Abs(sample.coc));
            for (uint32 channel = 0; channel < 4; ++channel) {
                color[channel] += sample.color[channel] * amount;
            }

            colorWeight += amount;
            opacity += double{intersection} * Saturate(SlightRadius - sample.coc);
            opacityWeight += intersection;
        };
        const Sample middle = Fetch(Vec2(0.0f, 0.0f));
        add(middle, 1.0f, Weight(middle.coc));
        const float edge = static_cast<float>(rings) + 0.5f;
        for (int32 ring = 1; ring <= rings; ++ring) {
            for (int32 index = 0; index < 4 * ring; ++index) {
                const IntVec2 square = Square(ring, index);
                if (static_cast<float>(square.x * square.x + square.y * square.y) > edge * edge) {
                    continue;
                }

                Sample a;
                Sample b;
                FetchPair(ring, index, a, b);
                const Sample closer = b.coc > a.coc ? a : b;
                add(a, closer.intersection, Weight(closer.coc));
                add(b, closer.intersection, Weight(closer.coc));
                // 교차 정도를 자르기 전 값이 오차 안에서 0–1에 걸치면 가중이 움직인다. 3에 가까운
                // CoC의 남은 몫(SlightRadius − |CoC|)도 배율 오차만큼 움직인다.
                const Vec2 toSample(static_cast<float>(square.x) * source_.squeeze,
                                    static_cast<float>(square.y));
                const double reach = math::Sqrt(toSample.x * toSample.x + toSample.y * toSample.y);
                const double moved = 4.0 * math::Abs(closer.coc) * EdgeFactorError;
                const double raw = (math::Abs(closer.coc) - reach) * 4.0 + 0.5;
                const bool partial = raw > -moved && raw < 1.0 + moved;
                const Sample* const pair[] = {&a, &b};
                for (const Sample* sample : pair) {
                    const double shift = math::Abs(sample->coc) * EdgeFactorError;
                    const double left = double{SlightRadius} - math::Abs(sample->coc);
                    double change = partial ? moved * math::Clamp(left, 0.0, 1.0) : 0.0;
                    if (left > -shift && left < 1.0 + shift) {
                        change += shift * closer.intersection;
                    }

                    if (change > 0.0) {
                        uncertain += change * Weight(closer.coc);
                        for (uint32 channel = 0; channel < 3; ++channel) {
                            brightest = math::Max(brightest, sample->color[channel]);
                        }
                    }
                }
            }
        }

        // 가운데가 거의 기여하지 않으면 걸친 표본 몇 개의 작은 가중만 남아 LUT 오차가 커진다.
        if (source_.bokehLut != nullptr) {
            result_.uncertainty = uncertain * brightest * SafeRcp(colorWeight);
            result_.ambiguous |= uncertain * brightest > EdgeFactorColorLimit * colorWeight;
        }

        result_.alpha = opacity * SafeRcp(opacityWeight);
        for (uint32 channel = 0; channel < 3; ++channel) {
            result_.color[channel] = color[channel] * SafeRcp(colorWeight);
        }

        result_.color[3] = result_.alpha;
    }

    void AddBackground(const Sample& sample, const RingBorder& ring) noexcept {
        const double weight =
            double{sample.intersection} * Saturate(sample.coc - 1.0f) * Weight(sample.coc);
        double toPrevious = 0.0;
        double toCurrent = 1.0;
        if (!ring.first) {
            toPrevious = Soften(Saturate(sample.coc - ring.border + 0.5f));
            toCurrent = (1.0 - toPrevious) * Saturate(sample.coc - ring.closeLimit + 0.5f);
            toPrevious *= 1.0 - Saturate(sample.coc - ring.farLimit + 0.5f);
        }

        current_.Add(sample, weight * toCurrent);
        previous_.Add(sample, weight * toPrevious);
        translucency_ += Saturate(sample.coc - ring.border);
    }

    void AddRing(int32 ringIndex, const RingBorder& ring) noexcept {
        for (int32 index = 0; index < 4 * ringIndex; ++index) {
            Sample a;
            Sample b;
            FetchPair(ringIndex, index, a, b);
            AddBackground(a, ring);
            AddBackground(b, ring);
        }
    }

    void MergeBuckets(double sampleCount) noexcept {
        if (current_.weight > 0.0) {
            const double opacity = math::Clamp(1.0 - translucency_ / sampleCount, 0.0, 1.0);
            const double previousCoc = previous_.coc * SafeRcp(previous_.weight);
            const double occluding =
                math::Clamp(previousCoc - current_.coc / current_.weight, 0.0, 1.0);
            previous_.Scale(1.0 - opacity * occluding);
            previous_.Merge(current_);
        }

        current_ = Bucket();
        translucency_ = 0.0;
    }

    // 커널을 줄일 수 있으면 줄인 반경, 아니면 0이다.
    float ShrunkRadius(const Tile& tile, float radius, float shrink) noexcept {
        const float shrunk = radius * shrink;
        const float rings = static_cast<float>(plan_.ringCount);
        result_.ambiguous |= math::Abs(shrunk - rings) < ValueMargin ||
                             math::Abs(tile.intersectable - shrunk - width_) < ValueMargin;
        const bool shrinks = result_.densityChanges < MaxDensityChanges && shrunk > rings &&
                             tile.intersectable < shrunk + width_;
        return shrinks ? shrunk : 0.0f;
    }

    void RunBackground(const Tile& tile) noexcept {
        const int32 ringCount = plan_.ringCount;
        const float rings = static_cast<float>(ringCount);
        const int32 remaining = ringCount - ringCount / 2;
        const float shrink = (1.0f + 2.0f * static_cast<float>(remaining)) / (1.0f + 2.0f * rings);
        const double density = 1.0 / (double{shrink} * shrink);
        float radius = tile.radius;
        RingBorder border;
        MakeKernel(radius, rings, false);
        if (source_.kind == Kind::BackgroundCinematic) {
            for (bool more = true; more;) {
                const float shrunk = ShrunkRadius(tile, radius, shrink);
                more = shrunk > 0.0f;
                border.closeLimit = more ? shrunk : -Unreachable;
                border.border = (rings + 1.5f) * spacing_;
                AddRing(ringCount, border);
                MergeBuckets(8.0 * ringCount);
                border.first = false;
                border.border = (rings + 0.5f) * spacing_;
                for (int32 ring = 1; ring < ringCount; ++ring) {
                    AddRing(ring, border);
                }

                AddBackground(Fetch(Vec2(0.0f, 0.0f)), border);
                MergeBuckets(1.0 + 4.0 * (ringCount - 1) * ringCount);
                if (more) {
                    previous_.Scale(density);
                    radius = shrunk;
                    border.farLimit = radius;
                    ++result_.densityChanges;
                    MakeKernel(radius, rings, false);
                }
            }
        } else {
            for (int32 ring = ringCount; ring > 0; --ring) {
                const float shrunk = ring == remaining ? ShrunkRadius(tile, radius, shrink) : 0.0f;
                if (shrunk > 0.0f) {
                    previous_.Scale(density);
                    radius = shrunk;
                    ring = ringCount;
                    ++result_.densityChanges;
                    MakeKernel(radius, rings, false);
                }

                border.border = (static_cast<float>(ring) + 1.5f) * spacing_;
                AddRing(ring, border);
                MergeBuckets(8.0 * ring);
                border.first = false;
            }

            border.border = 1.5f * spacing_;
            AddBackground(Fetch(Vec2(0.0f, 0.0f)), border);
            MergeBuckets(1.0);
        }

        const double inverse = previous_.weight > 0.0 ? 1.0 / previous_.weight : 0.0;
        for (uint32 channel = 0; channel < 4; ++channel) {
            result_.color[channel] = previous_.color[channel] * inverse;
        }

        const double mean = previous_.coc * inverse;
        result_.alpha = previous_.weight > 0.0 ? 1.0 : 0.0;
        result_.occlusion[0] = mean;
        result_.occlusion[1] = previous_.cocSquare * inverse - mean * mean;
    }

    const GatherSource& source_;
    const render::DepthOfFieldPlan& plan_;
    IntVec2 pixel_;
    bool low_;
    bool slight_;
    // 난수 이동 전 중심과 지름 0.96인 원 안의 이동 방향이다.
    Vec2 center_;
    Vec2 noise_;
    // 커널 가운데의 Petzval 역변환이다.
    PetzvalMatrix petzval_;
    // 지금 커널이다.
    Vec2 kernelCenter_;
    Vec2 farthest_;
    float spacing_ = 1.0f;
    float width_ = 1.0f;
    int32 mip_ = 0;
    Bucket previous_;
    Bucket current_;
    double translucency_ = 0.0;
    GatherPixel result_;
};

} // namespace

PetzvalMatrix PetzvalReference(const render::DepthOfFieldPetzvalModel& model, double x, double y,
                               bool inverse) noexcept {
    // 둥근 제외 사각형의 모서리까지의 거리와 그 방향이다.
    const double boxRadius = model.boxRadius;
    double outX = math::Max(math::Abs(x) - model.boxExtents[0] + boxRadius, 0.0);
    double outY = math::Max(math::Abs(y) - model.boxExtents[1] + boxRadius, 0.0);
    outX = x < 0.0 ? -outX : outX;
    outY = y < 0.0 ? -outY : outY;
    const double reach = math::Sqrt(outX * outX + outY * outY);
    PetzvalMatrix result;
    if (!model.Active() || reach <= boxRadius) {
        return result;
    }

    const double amount = PlatformMath::Pow(static_cast<float>(reach - boxRadius), model.falloff);
    double stretch = 1.0 + math::Abs(double{model.strength}) * amount;
    stretch = inverse ? 1.0 / stretch : stretch;
    const double cosine = outX / reach;
    const double sine = outY / reach;
    // (바깥 방향, 그 수직 방향)의 배율이다.
    const double outward = model.strength > 0.0f ? stretch : 1.0;
    const double across = model.strength > 0.0f ? 1.0 : stretch;
    result.xx = cosine * cosine * outward + sine * sine * across;
    result.xy = cosine * sine * (outward - across);
    result.yy = sine * sine * outward + cosine * cosine * across;
    return result;
}

double BokehEdgeDistance(const render::DepthOfFieldBokehModel& bokeh, double angle) noexcept {
    if (bokeh.shape == render::DepthOfFieldBokehShape::Circle) {
        return 1.0;
    }

    const double bladeAngle = math::TwoPi<double> / bokeh.bladeCount;
    double nearest = double{render::DepthOfFieldUnreachableRadius};
    for (int32 blade = 0; blade < bokeh.bladeCount; ++blade) {
        const double middle = (blade + 0.5) * bladeAngle - bokeh.rotation - math::Pi<double>;
        const double cosine = math::Cos(angle - middle);
        double distance = nearest;
        if (bokeh.shape == render::DepthOfFieldBokehShape::RoundedBlades) {
            // 날 원의 중심은 날 반대쪽으로 떨어져 있고, bokeh는 모든 날 원의 교집합이다.
            const double offset = bokeh.bladeCenterOffset;
            const double radius = bokeh.bladeRadius;
            const double projected = offset * cosine;
            distance =
                math::Sqrt(projected * projected - offset * offset + radius * radius) - projected;
        } else if (cosine > 1.0e-6) {
            distance = bokeh.radiusToIncircle / cosine;
        }

        nearest = math::Min(nearest, distance);
    }

    return nearest;
}

GatherPixel GatherReference(const GatherSource& source, IntVec2 pixel) noexcept {
    return Gather(source, pixel).Run();
}

} // namespace sandbox::dof_test
