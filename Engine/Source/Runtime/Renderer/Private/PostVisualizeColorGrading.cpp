#include <Renderer/PostVisualizeColorGrading.h>

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

// 그림 한 픽셀을 이루는 가로 표본 수다(UE DownsampleFactor).
constexpr int32 ScopeSamples = 4;
constexpr int32 LabelHeight = 8;
constexpr usize ColorGradingLabelBytes = 16;
constexpr float SmallestLabelValue = 0.001f;
constexpr LinearColor LabelColor{1.0f, 1.0f, 1.0f, 1.0f};

} // namespace

bool ColorGradingVisualized(const RenderView& view) noexcept {
    return view.postProcessing && view.visualizeColorGrading;
}

ColorScopeLayout MakeColorScopeLayout(IntVec2 viewSize) noexcept {
    ColorScopeLayout layout;
    layout.viewSize = viewSize;
    const int32 shorter = math::Min(viewSize.x, viewSize.y);
    const int32 paradeWidth = shorter / 2;
    const int32 paradeHeight =
        static_cast<int32>(static_cast<int64>(viewSize.y) * paradeWidth / math::Max(viewSize.x, 1));
    layout.paradeSize = IntVec2(paradeWidth, paradeHeight);
    layout.paradeMin = IntVec2(viewSize.x - paradeWidth, viewSize.y - paradeHeight);
    const int32 samples = math::Max(paradeWidth * ScopeSamples, 1);
    layout.paradeColumnPixels = math::Max((viewSize.x + samples - 1) / samples, 1);
    layout.paradeColumns = math::Max(viewSize.x / layout.paradeColumnPixels, 1);

    layout.vectorSize = shorter / 3;
    layout.vectorMin = IntVec2(0, viewSize.y - layout.vectorSize);
    layout.histogramSize = IntVec2(shorter / 3, shorter / 3 / 2);
    layout.histogramMin = IntVec2(viewSize.x - layout.histogramSize.x, 0);
    return layout;
}

uint32 AddColorScopeLabels(PostCanvasText& canvas, const ColorScopeLayout& layout) noexcept {
    if (layout.paradeSize.x <= 0 || layout.paradeSize.y <= 0) {
        return 0;
    }

    uint32 count = 0;
    constexpr int32 last = ColorScopeParadeTickCount - 1;
    for (int32 tick = 0; tick <= last; ++tick) {
        const float progress = static_cast<float>(tick) / static_cast<float>(last);
        float value = ColorScopeParadeMinimum +
                      (ColorScopeParadeMaximum - ColorScopeParadeMinimum) * progress;
        // 반올림 오차가 "-0.00"으로 보이지 않게 한다.
        value = math::Abs(value) < SmallestLabelValue ? 0.0f : value;
        // 아래 끝 글자는 선 위, 위 끝 글자는 선 아래, 나머지는 선 가운데다.
        const int32 line = (last - tick) * layout.paradeSize.y / last;
        const int32 offset = tick == 0 ? -LabelHeight : tick == last ? 0 : -LabelHeight / 2;
        char storage[ColorGradingLabelBytes];
        FixedStringBuilder text{Span<char>(storage)};
        // 부호 자리를 비워 숫자를 맞춘다(UE "% 0.2f").
        if (text.TryAppendFormat(value < 0.0f ? "{:.2f}" : " {:.2f}", value).IsOk()) {
            count += canvas.AddShadowedString(layout.paradeMin.x - ColorScopeLabelWidth,
                                              layout.paradeMin.y + line + offset, text.View(),
                                              LabelColor)
                         ? 1u
                         : 0u;
        }
    }

    return count;
}

} // namespace rocks::render
