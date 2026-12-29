#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialTextureSampleScale.h>

// 머티리얼의 텍스처 표본 배율이다(Docs/Design/TextureStreaming 5.7.6절).
namespace rocks::material {

namespace {

constexpr uint32 MaxUvChannels = 8;

// 행이 셋(또는 둘)이고 열이 둘인 행렬의 작은 특이값이다. 두 특이값의 곱은 2×2 소행렬식의 제곱합의
// 제곱근이고, 제곱의 합은 모든 계수의 제곱합이다. 큰 쪽으로 나누어 구하면 작은 쪽의 자릿수를 잃지
// 않는다.
double SmallestSingularValue(const double (&slopes)[MaterialTextureSampleSlopes]) noexcept {
    double squares = 0.0;
    double minors = 0.0;
    for (uint32 row = 0; row < MaterialTextureSampleRows; ++row) {
        const double u = slopes[row * 2];
        const double v = slopes[row * 2 + 1];
        squares += u * u + v * v;
        for (uint32 other = row + 1; other < MaterialTextureSampleRows; ++other) {
            const double minor = u * slopes[other * 2 + 1] - v * slopes[other * 2];
            minors += minor * minor;
        }
    }

    const double half = squares * 0.5;
    const double largest = half + math::Sqrt(math::Max(half * half - minors, 0.0));
    return largest > 0.0 ? math::Sqrt(minors / largest) : 0.0;
}

} // namespace

double MaterialTextureSampleScale(const MaterialTextureSample& sample,
                                  Span<const MaterialTextureSampleFactor> factors,
                                  Span<const uint32> artifactParameters,
                                  Span<const MaterialParameterInfo> parameters) noexcept {
    if (sample.kind != MaterialTextureSampleKind::Measured || sample.firstFactor > factors.Size() ||
        sample.factorCount > factors.Size() - sample.firstFactor) {
        return 0.0;
    }

    double slopes[MaterialTextureSampleSlopes];
    for (uint32 index = 0; index < MaterialTextureSampleSlopes; ++index) {
        slopes[index] = sample.slopes[index];
    }

    for (uint32 index = 0; index < sample.factorCount; ++index) {
        const MaterialTextureSampleFactor& factor = factors[sample.firstFactor + index];
        if (factor.parameter >= artifactParameters.Size() ||
            artifactParameters[factor.parameter] >= parameters.Size() ||
            factor.component >= MaterialParameterComponents ||
            factor.row >= MaterialTextureSampleRows) {
            return 0.0;
        }

        // 셰이더가 읽는 값은 float다. 아주 작은 값은 셰이더에서 0이 된다. 0으로 나누거나 유한하지
        // 않은 값은 아래에서 유한하지 않은 배율이 된다.
        const MaterialParameterInfo& parameter = parameters[artifactParameters[factor.parameter]];
        const double value = static_cast<float>(parameter.defaults[factor.component]);
        for (uint32 column = 0; column < 2; ++column) {
            double& slope = slopes[factor.row * 2 + column];
            slope = factor.divides ? slope / value : slope * value;
        }
    }

    const double scale = SmallestSingularValue(slopes);
    return math::IsFinite(scale) ? scale : 0.0;
}

Result<void> ValidateMaterialTextureSamples(Span<const MaterialTextureSample> samples,
                                            Span<const MaterialTextureSampleFactor> factors,
                                            usize slotCount, usize parameterCount) noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    for (const MaterialTextureSampleFactor& factor : factors) {
        if (factor.parameter >= parameterCount || factor.component >= MaterialParameterComponents ||
            factor.row >= MaterialTextureSampleRows) {
            return corrupt();
        }
    }

    // 다음에 올 수 있는 slot 번호다.
    usize next = 0;
    for (usize index = 0; index < samples.Size(); ++index) {
        const MaterialTextureSample& sample = samples[index];
        const bool repeated = index != 0 && samples[index - 1].texture == sample.texture;
        // 같은 slot의 항목이 둘 이상이면 모두 Measured다.
        const bool measured = sample.kind == MaterialTextureSampleKind::Measured;
        if ((!repeated && sample.texture != next) || sample.texture >= slotCount ||
            (repeated &&
             (!measured || samples[index - 1].kind != MaterialTextureSampleKind::Measured)) ||
            static_cast<uint8>(sample.kind) >
                static_cast<uint8>(MaterialTextureSampleKind::Measured) ||
            sample.uvChannel >= MaxUvChannels || sample.firstFactor > factors.Size() ||
            sample.factorCount > factors.Size() - sample.firstFactor ||
            (!measured && sample.factorCount != 0)) {
            return corrupt();
        }

        next = static_cast<usize>(sample.texture) + 1;
        for (const float slope : sample.slopes) {
            if (!math::IsFinite(slope)) {
                return corrupt();
            }
        }

        uint32 rowFactors[MaterialTextureSampleRows] = {};
        for (uint32 factor = 0; factor < sample.factorCount; ++factor) {
            if (++rowFactors[factors[sample.firstFactor + factor].row] >
                MaxMaterialTextureSampleFactors) {
                return corrupt();
            }
        }
    }

    return next == slotCount ? Result<void>::Success() : corrupt();
}

} // namespace rocks::material
