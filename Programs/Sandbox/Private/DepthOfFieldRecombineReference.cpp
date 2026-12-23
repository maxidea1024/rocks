#include "DepthOfFieldRecombineReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostDepthOfFieldRecombine.h>

namespace sandbox::dof_test {

namespace {

using namespace rocks;
using platform::PlatformMath;

constexpr float Pi = math::Pi<float>;
constexpr int32 LutCenter = static_cast<int32>(render::DepthOfFieldBokehLutSize) / 2;
constexpr float LutReach = static_cast<float>(LutCenter - 1);
// 묶음의 흐림이 이보다 작거나 전경 투과가 이보다 작으면 모으지 않는다.
constexpr float MinGatherCoc = 0.125f;
constexpr float MinForegroundTransmittance = 0.01f;
constexpr float EmptyValidity = 0.001f;
// 장치 계산 오차보다 넉넉한 경계 폭이다(texel 자리, 문턱 비교).
constexpr float PositionMargin = 1.0e-4f;
constexpr float ValueMargin = 1.0e-3f;
// 약한 흐림 층의 이웃 자리를 texel 경계에서 떼는 거리다(셰이더 RecombineLayerNudge).
constexpr float LayerNudge = 1.0f / 64.0f;
// bilinear로 읽는 네 texel이 이보다 많이 다르면 장치의 8 bit 보간 가중이 결과를 흔든다.
constexpr float LayerStepLimit = 0.1f;

struct Sample {
    float color[4] = {};
    float coc = 0.0f;
    float intersection = 1.0f;
};

struct Gather {
    double color[4] = {};
    double colorWeight = 0.0;
    double opacity = 0.0;
    double opacityWeight = 0.0;
};

float Saturate(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

double Mix(double from, double to, double amount) noexcept {
    return from + (to - from) * amount;
}

// 가장 가까운 정수에 아주 가까운 값을 내림하면 장치마다 갈릴 수 있다.
int32 FloorAt(float value, bool& ambiguous) noexcept {
    const float nearest = PlatformMath::Floor(value + 0.5f);
    ambiguous = ambiguous || math::Abs(value - nearest) < PositionMargin;
    return math::FloorToInt32(value);
}

// 전체 해상도에서 모으는 가장 큰 흐림(gather 픽셀)이다. 한도는 preprocess 픽셀로 정한다.
float LargestCoc(const render::DepthOfFieldPlan& plan) noexcept {
    return render::MaxDepthOfFieldRecombineRadius * static_cast<float>(plan.gatherSize.x) /
           static_cast<float>(plan.preprocessSize.x);
}

bool ReadsCocInAlpha(const render::DepthOfFieldPlan& plan) noexcept {
    return plan.recombineQuality > 0 && !plan.alpha;
}

// 깊이에서 gather 픽셀 단위 CoC를 구한다(얇은 렌즈 식 — 거리 흐림 없음).
float CocOfDeviceZ(const RecombineSource& source, float deviceZ) noexcept {
    const render::DepthOfFieldCocModel& model = *source.model;
    const float inverseDepth = deviceZ / source.nearPlane;
    const float radius = (1.0f - model.focusDistance * inverseDepth) * model.infinityRadius;
    return math::Clamp(radius, model.minForegroundRadius, model.maxBackgroundRadius) *
           source.plan->gatherBasis;
}

Sample Fetch(const RecombineSource& source, int32 x, int32 y) noexcept {
    const render::DepthOfFieldPlan& plan = *source.plan;
    x = math::Clamp(x, 0, plan.fullSize.x - 1);
    y = math::Clamp(y, 0, plan.fullSize.y - 1);
    Sample result;
    const bool cocInAlpha = ReadsCocInAlpha(plan);
    const float* texel = cocInAlpha
                             ? source.color->Texel(x, y)
                             : source.color->Texel(source.rectMin.x + x, source.rectMin.y + y);
    for (uint32 channel = 0; channel < 4; ++channel) {
        result.color[channel] = texel[channel];
    }

    result.coc =
        cocInAlpha
            ? texel[3] * plan.EncodedToGather()
            : CocOfDeviceZ(source, source.depth->At(source.rectMin.x + x, source.rectMin.y + y, 0));
    result.color[3] = 1.0f - texel[3];
    return result;
}

// 층을 bilinear(가장자리 고정)로 읽는다. at은 층 픽셀이다.
void SampleLayer(const Image& layer, Vec2 at, uint32 channels, float (&result)[4],
                 bool& ambiguous) noexcept {
    const IntVec2 size = layer.Size();
    const float x = at.x - 0.5f;
    const float y = at.y - 0.5f;
    const float floorX = PlatformMath::Floor(x);
    const float floorY = PlatformMath::Floor(y);
    const int32 left = math::Clamp(static_cast<int32>(floorX), 0, size.x - 1);
    const int32 right = math::Clamp(static_cast<int32>(floorX) + 1, 0, size.x - 1);
    const int32 top = math::Clamp(static_cast<int32>(floorY), 0, size.y - 1);
    const int32 bottom = math::Clamp(static_cast<int32>(floorY) + 1, 0, size.y - 1);
    const float across = x - floorX;
    const float down = y - floorY;
    for (uint32 channel = 0; channel < channels; ++channel) {
        const float corners[4] = {layer.At(left, top, channel), layer.At(right, top, channel),
                                  layer.At(left, bottom, channel),
                                  layer.At(right, bottom, channel)};
        float lowest = corners[0];
        float highest = corners[0];
        for (const float corner : corners) {
            lowest = math::Min(lowest, corner);
            highest = math::Max(highest, corner);
        }

        ambiguous = ambiguous || highest - lowest > LayerStepLimit;
        result[channel] = (corners[0] * (1.0f - across) + corners[1] * across) * (1.0f - down) +
                          (corners[2] * (1.0f - across) + corners[3] * across) * down;
    }
}

// 색과 층 알파다. 알파 view가 아니면 층 알파가 색의 알파에 있다.
float SampleLayerAlpha(const RecombineSource& source, const Image& color, const Image* alpha,
                       Vec2 at, float (&result)[4], bool& ambiguous) noexcept {
    SampleLayer(color, at, 4, result, ambiguous);
    if (!source.plan->alpha) {
        return result[3];
    }

    float value[4] = {};
    SampleLayer(*alpha, at, 1, value, ambiguous);
    return value[0];
}

// 화면 offset(전체 해상도 픽셀)까지의 거리를 CoC 반경으로 잰다. 원이면 squeeze 앞의 offset이다.
float DistanceOf(const RecombineSource& source, Vec2 offset, bool& ambiguous) noexcept {
    const float divisor = static_cast<float>(source.plan->divisor);
    if (source.pixelToCoc == nullptr) {
        return math::Sqrt(offset.x * offset.x + offset.y * offset.y) / divisor;
    }

    const Vec2 lookup(offset.x / source.squeeze, offset.y);
    const float scale =
        math::Max(math::Max(math::Abs(lookup.x), math::Abs(lookup.y)) / LutReach, 1.0f);
    const int32 x = FloorAt(lookup.x / scale + static_cast<float>(LutCenter) + 0.5f, ambiguous);
    const int32 y = FloorAt(lookup.y / scale + static_cast<float>(LutCenter) + 0.5f, ambiguous);
    return source.pixelToCoc->At(x, y, 0) * scale * (2.0f / divisor);
}

Sample FetchOffset(const RecombineSource& source, IntVec2 pixel, Vec2 kernel, float side,
                   bool& ambiguous) noexcept {
    const render::DepthOfFieldPlan& plan = *source.plan;
    const float divisor = static_cast<float>(plan.divisor);
    const Vec2 offset(kernel.x * side, kernel.y * side);
    const float x = static_cast<float>(pixel.x) + 0.5f + offset.x / source.squeeze;
    const float y = static_cast<float>(pixel.y) + 0.5f + offset.y;
    Sample result = Fetch(source, FloorAt(x, ambiguous), FloorAt(y, ambiguous));
    if (!plan.gatherForeground) {
        result.coc = math::Max(result.coc, 0.0f);
    }

    const float reach = DistanceOf(source, offset, ambiguous);
    const float covered = Saturate(
        (math::Max(math::Abs(result.coc), 0.5f / divisor) - reach) * 2.0f * divisor + 0.5f);
    result.intersection = covered * covered * (3.0f - 2.0f * covered);
    return result;
}

float WeightOf(float coc, float divisor) noexcept {
    const float radius = math::Max(math::Abs(coc), 0.5f / divisor);
    return 1.0f / (4.0f * Pi * radius * radius);
}

void Accumulate(Gather& gathered, const Sample& sample, double weight, float considered,
                float largest) noexcept {
    const double amount = double{sample.intersection} * weight * considered;
    for (uint32 channel = 0; channel < 4; ++channel) {
        gathered.color[channel] += sample.color[channel] * amount;
    }

    gathered.colorWeight += amount;
    gathered.opacity += double{sample.intersection} * Saturate(largest - sample.coc);
    gathered.opacityWeight += sample.intersection;
}

uint32 HashStep(uint32 value) noexcept {
    return value * 1664525u + 1013904223u;
}

// 셰이더 HashPcg3D16의 앞 둘이다.
void Random(IntVec2 pixel, uint32 frame, uint32 (&out)[2]) noexcept {
    uint32 x = HashStep(static_cast<uint32>(pixel.x));
    uint32 y = HashStep(static_cast<uint32>(pixel.y));
    uint32 z = HashStep(frame);
    for (uint32 round = 0; round < 2; ++round) {
        x += y * z;
        y += z * x;
        z += x * y;
    }

    out[0] = x >> 16;
    out[1] = y >> 16;
}

// 단위 원 안 표본 자리다(Hammersley16 → ConcentricSquareToDiskApprox).
Vec2 UnitSample(uint32 index, uint32 count, const uint32 (&random)[2]) noexcept {
    uint32 reversed = 0;
    for (uint32 bit = 0; bit < 16; ++bit) {
        reversed |= ((index >> bit) & 1u) << (15 - bit);
    }

    const float first = static_cast<float>(index) / static_cast<float>(count) +
                        static_cast<float>(random[0]) / 65536.0f;
    const float u = first - PlatformMath::Floor(first);
    const float v = static_cast<float>(reversed ^ random[1]) / 65536.0f;
    const float x = u * math::Sqrt(2.0f) - math::Sqrt(0.5f);
    const float y = v * math::Sqrt(2.0f) - math::Sqrt(0.5f);
    const float major = math::Sqrt(2.0f * math::Max(x * x, y * y) - math::Min(x * x, y * y));
    return x * x > y * y ? Vec2(x > 0.0f ? major : -major, y) : Vec2(x, y > 0.0f ? major : -major);
}

float RoundToPixel(float value, bool& ambiguous) noexcept {
    const float size = static_cast<float>(FloorAt(math::Abs(value) + 0.5f, ambiguous));
    return value < 0.0f ? -size : size;
}

void AccumulatePair(Gather& gathered, const RecombineSource& source, IntVec2 pixel, Vec2 kernel,
                    bool& ambiguous) noexcept {
    // 원 모양은 거리를 픽셀 가운데에서 잰다.
    const Vec2 offset = source.pixelToCoc != nullptr ? kernel
                                                     : Vec2(RoundToPixel(kernel.x, ambiguous),
                                                            RoundToPixel(kernel.y, ambiguous));
    const float divisor = static_cast<float>(source.plan->divisor);
    Sample first = FetchOffset(source, pixel, offset, 1.0f, ambiguous);
    Sample second = FetchOffset(source, pixel, offset, -1.0f, ambiguous);
    double firstWeight = WeightOf(first.coc, divisor);
    double secondWeight = WeightOf(second.coc, divisor);
    // 뒤쪽 표본은 앞쪽 표본이 가렸던 자리다.
    if (second.coc > first.coc) {
        second.intersection = first.intersection;
        secondWeight = firstWeight;
    } else if (first.coc > second.coc) {
        first.intersection = second.intersection;
        firstWeight = secondWeight;
    }

    const float largest = LargestCoc(*source.plan);
    Accumulate(gathered, first, firstWeight, Saturate(largest - math::Abs(first.coc)), largest);
    Accumulate(gathered, second, secondWeight, Saturate(largest - math::Abs(second.coc)), largest);
}

// 전체 해상도 결과를 half 약한 흐림 층의 이웃 넷 범위로 누른다.
void ClampToSlight(Gather& gathered, const RecombineSource& source, Vec2 at, float centerCoc,
                   bool& ambiguous) noexcept {
    const Image& slight = *source.slight;
    const IntVec2 size = slight.Size();
    float lowest[4] = {};
    float highest[4] = {};
    for (int32 corner = 0; corner < 4; ++corner) {
        const float x = at.x + static_cast<float>(corner % 2) - 0.5f + LayerNudge;
        const float y = at.y + static_cast<float>(corner / 2) - 0.5f + LayerNudge;
        const float* texel = slight.Texel(math::Clamp(FloorAt(x, ambiguous), 0, size.x - 1),
                                          math::Clamp(FloorAt(y, ambiguous), 0, size.y - 1));
        for (uint32 channel = 0; channel < 4; ++channel) {
            lowest[channel] =
                corner == 0 ? texel[channel] : math::Min(lowest[channel], texel[channel]);
            highest[channel] =
                corner == 0 ? texel[channel] : math::Max(highest[channel], texel[channel]);
        }
    }

    const float square = centerCoc * centerCoc;
    const float slack = source.rejectionBoost * (1.0f - Saturate(square / 64.0f));
    const double amount = Saturate(square * 4.0f);
    for (uint32 channel = 0; channel < 4; ++channel) {
        double low = double{lowest[channel]} * (1.0 - slack);
        double high = double{highest[channel]} + double{lowest[channel]} * slack;
        double& value = channel < 3 ? gathered.color[channel] : gathered.opacity;
        const double weight = channel < 3 ? gathered.colorWeight : gathered.opacityWeight;
        if (channel == 3) {
            low = math::Clamp(low, 0.0, 1.0);
            high = math::Clamp(high, 0.0, 1.0);
        }

        value = Mix(value, math::Clamp(value, low * weight, high * weight), amount);
    }
}

// 더하는 색의 투과를 limit까지 줄이고 색을 그만큼 늘린다.
void LimitTransmittance(float (&color)[4], float& transmittance, float limit) noexcept {
    if (transmittance < 1.0f) {
        const float reduced = math::Min(transmittance, limit);
        for (float& channel : color) {
            channel *= (1.0f - reduced) / (1.0f - transmittance);
        }

        transmittance = reduced;
    }
}

} // namespace

float RecombineTileCoc(const RecombineSource& source, IntVec2 group) noexcept {
    const float limit = LargestCoc(*source.plan);
    const float reach = limit * static_cast<float>(source.plan->divisor);
    const int32 before = math::FloorToInt32(0.5f - reach);
    const int32 after = math::FloorToInt32(0.5f + reach);
    float largest = 0.0f;
    const auto consider = [&](int32 x, int32 y) noexcept {
        const float coc = math::Abs(Fetch(source, x, y).coc);
        largest = math::Max(largest, coc < limit ? coc : 0.0f);
    };
    for (int32 index = 0; index < 64; ++index) {
        const int32 x = group.x * 8 + index % 8;
        const int32 y = group.y * 8 + index / 8;
        consider(x, y);
        consider(x + before, y + before);
        consider(x + after, y + before);
        consider(x + before, y + after);
        consider(x + after, y + after);
    }

    return largest;
}

RecombinePixel RecombineReference(const RecombineSource& source, IntVec2 pixel,
                                  float tileCoc) noexcept {
    RecombinePixel result;
    const render::DepthOfFieldPlan& plan = *source.plan;
    const bool gathers = plan.recombineQuality > 0;
    const float largest = LargestCoc(plan);
    const float divisor = static_cast<float>(plan.divisor);
    // 층 texel은 view를 divisor × 층 크기 ÷ 입력 크기만큼 덮는다.
    const auto toLayer = [&](float at, float jitter, int32 full, int32 view, int32 input,
                             int32 layer) noexcept {
        const float unjittered = (at - (plan.temporal ? jitter : 0.0f)) / static_cast<float>(full);
        const float covered = static_cast<float>(view) / (divisor * static_cast<float>(input));
        return math::Min(unjittered * covered * static_cast<float>(layer),
                         static_cast<float>(layer) - 0.5f);
    };
    const Vec2 at(toLayer(static_cast<float>(pixel.x) + 0.5f, source.jitter.x, plan.fullSize.x,
                          plan.preprocessViewSize.x, plan.preprocessSize.x, plan.gatherSize.x),
                  toLayer(static_cast<float>(pixel.y) + 0.5f, source.jitter.y, plan.fullSize.y,
                          plan.preprocessViewSize.y, plan.preprocessSize.y, plan.gatherSize.y));
    const Sample middle = Fetch(source, pixel.x, pixel.y);
    float foreground[4] = {};
    float foregroundTransmittance = 1.0f;
    if (plan.gatherForeground) {
        foregroundTransmittance =
            1.0f - SampleLayerAlpha(source, *source.foreground, source.foregroundAlpha, at,
                                    foreground, result.ambiguous);
    }

    float focused[4] = {middle.color[0], middle.color[1], middle.color[2], middle.color[3]};
    float opacity = Saturate(largest - middle.coc);
    if (gathers) {
        opacity = Saturate(2.0f - 4.0f * math::Abs(middle.coc));
        result.ambiguous = result.ambiguous || math::Abs(foregroundTransmittance -
                                                         MinForegroundTransmittance) < ValueMargin;
        result.gathered =
            tileCoc > MinGatherCoc && foregroundTransmittance >= MinForegroundTransmittance;
    }

    if (result.gathered) {
        const uint32 most = plan.recombineQuality == 1 ? 12u : 16u;
        const float reach = tileCoc * divisor;
        const float radius = PlatformMath::Ceil(reach) + 0.5f;
        const uint32 pairs = math::Min(most, static_cast<uint32>(reach * reach * (0.5f * Pi)));
        uint32 random[2] = {};
        Random(pixel, source.frameIndex % 8u, random);
        Gather gathered;
        Accumulate(gathered, middle, WeightOf(middle.coc, divisor), 1.0f, largest);
        for (uint32 index = 0; index < pairs; ++index) {
            const Vec2 unit = UnitSample(index, most, random);
            AccumulatePair(gathered, source, pixel, Vec2(unit.x * radius, unit.y * radius),
                           result.ambiguous);
        }

        ClampToSlight(gathered, source, at, middle.coc, result.ambiguous);
        opacity = Saturate(static_cast<float>(gathered.opacity / gathered.opacityWeight));
        for (uint32 channel = 0; channel < 4; ++channel) {
            focused[channel] = static_cast<float>(gathered.color[channel] / gathered.colorWeight);
        }
    }

    float background[4] = {};
    float validity = 0.0f;
    if (plan.gatherBackground) {
        validity = SampleLayerAlpha(source, *source.background, source.backgroundAlpha, at,
                                    background, result.ambiguous);
        for (float& channel : background) {
            channel = validity > 0.0f ? channel / validity : 0.0f;
        }
    }

    const bool empty = validity <= EmptyValidity;
    if (gathers) {
        float holes[4] = {};
        float transmittance = 1.0f;
        if (plan.gatherForeground) {
            transmittance = SampleLayerAlpha(source, *source.holes, source.holesAlpha, at, holes,
                                             result.ambiguous);
        }

        if (empty && transmittance < 1.0f) {
            const float considered =
                Saturate(-1.0f - 8.0f * middle.coc) * Saturate(largest + middle.coc);
            LimitTransmittance(holes, transmittance, math::Min(1.0f - considered, validity));
        } else if (empty) {
            opacity = 1.0f;
        }

        for (uint32 channel = 0; channel < 4; ++channel) {
            background[channel] = background[channel] * transmittance + holes[channel];
        }
    } else {
        opacity = empty ? 1.0f : opacity;
        if (plan.gatherForeground && validity != 1.0f) {
            LimitTransmittance(foreground, foregroundTransmittance, Saturate(largest + middle.coc));
        }
    }

    for (uint32 channel = 0; channel < 4; ++channel) {
        const float mixed = background[channel] * (1.0f - opacity) + focused[channel] * opacity;
        result.color[channel] = mixed * foregroundTransmittance + foreground[channel];
    }

    if (plan.alpha) {
        const float transmittance = 1.0f - result.color[3];
        result.ambiguous = result.ambiguous || math::Abs(transmittance - 0.005f) < ValueMargin ||
                           math::Abs(transmittance - 0.995f) < ValueMargin;
        result.color[3] = transmittance < 0.005f   ? 0.0f
                          : transmittance > 0.995f ? 1.0f
                                                   : transmittance;
    } else {
        result.color[3] = 0.0f;
    }

    return result;
}

} // namespace sandbox::dof_test
