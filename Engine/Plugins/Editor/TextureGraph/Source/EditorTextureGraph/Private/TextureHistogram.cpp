#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureHistogram.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

TextureHistogram MeasureTextureHistogram(const texturegraph::TextureImage& image) noexcept {
    TextureHistogram histogram;
    // 화소가 많으면 float로는 더한 값의 끝자리가 사라진다.
    double sum = 0.0;
    for (const LinearColor& texel : image.Texels()) {
        const float channels[TextureHistogramChannels] = {texel.r, texel.g, texel.b};
        for (uint32 channel = 0; channel < TextureHistogramChannels; ++channel) {
            const float value = math::IsFinite(channels[channel]) ? channels[channel] : 0.0f;
            const float scaled =
                math::Clamp(value, 0.0f, 1.0f) * static_cast<float>(TextureHistogramBins);
            const uint32 bin = math::Min(static_cast<uint32>(scaled), TextureHistogramBins - 1);
            ++histogram.counts[channel][bin];
            const bool isFirst = histogram.texels == 0 && channel == 0;
            histogram.minimum = isFirst ? value : math::Min(histogram.minimum, value);
            histogram.maximum = isFirst ? value : math::Max(histogram.maximum, value);
            constexpr float Weights[TextureHistogramChannels] = {0.2126f, 0.7152f, 0.0722f};
            sum += static_cast<double>(value * Weights[channel]);
        }

        ++histogram.texels;
    }

    if (histogram.texels != 0) {
        histogram.average = static_cast<float>(sum / histogram.texels);
    }

    return histogram;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
