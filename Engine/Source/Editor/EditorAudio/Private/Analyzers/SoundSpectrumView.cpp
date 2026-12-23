#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundSpectrumView.h"

#include "SoundAnalyzers.h"
#include "SoundLevelScale.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <Platform/PlatformMath.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

constexpr SoundLevelScale SpectrumScale{.bottomDb = -60.0f, .topDb = 12.0f};
constexpr float CurveThickness = 1.5f;
constexpr float FillOpacity = 0.25f;

// 주파수의 가로 자리다(0에서 1). 표본율이 낮아 위쪽이 비어도 눈금은 그대로다.
float Place(float hertz) noexcept {
    return platform::PlatformMath::Log(hertz / SpectrumMinHz) /
           platform::PlatformMath::Log(SpectrumMaxHz / SpectrumMinHz);
}

} // namespace

SoundSpectrumView::SoundSpectrumView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                     const SharedPtr<const SoundAnalyzers>& analyzers) noexcept
    : SoundAnalyzerView(allocator, shaper, analyzers,
                        Loc("SoundAnalyzers.SpectrumName", "Sound level of each frequency")) {
}

Result<void> SoundSpectrumView::Initialize() noexcept {
    struct Row {
        float value;
        TextLiteral text;
    };

    const Row levels[] = {{0.0f, Invariant("0")},
                          {-20.0f, Invariant("-20")},
                          {-40.0f, Invariant("-40")},
                          {-60.0f, Invariant("-60")}};
    for (const Row& row : levels) {
        if (auto added = AddMark(MarkSide::Left, 1.0f - SpectrumScale.FromDecibels(row.value),
                                 Text(row.text));
            !added) {
            return added;
        }
    }

    const Row frequencies[] = {{100.0f, Loc("SoundAnalyzers.Hertz100", "100 Hz")},
                               {1000.0f, Loc("SoundAnalyzers.Hertz1000", "1 kHz")},
                               {10000.0f, Loc("SoundAnalyzers.Hertz10000", "10 kHz")}};
    for (const Row& row : frequencies) {
        if (auto added = AddMark(MarkSide::Bottom, Place(row.value), Text(row.text)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundSpectrumView::PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                          int32 layer) const noexcept {
    const SoundSpectrum& spectrum = Analyzers().Spectrum();
    const Span<const float> bands = spectrum.Bands();
    if (bands.Size() != SpectrumBandCount) {
        return Result<void>::Success();
    }

    Vec2 curve[SpectrumBandCount];
    for (uint32 band = 0; band < SpectrumBandCount; ++band) {
        curve[band] = {plot.size.x * Place(spectrum.BandHz(band)),
                       plot.size.y * (1.0f - SpectrumScale.FromLinear(bands[band]))};
    }

    constexpr usize CornersPerBand = 6;
    Vec2 fill[(SpectrumBandCount - 1) * CornersPerBand];
    usize count = 0;
    for (uint32 band = 0; band + 1 < SpectrumBandCount; ++band) {
        const Vec2 left = curve[band];
        const Vec2 right = curve[band + 1];
        const Vec2 corners[CornersPerBand] = {left,
                                              right,
                                              {right.x, plot.size.y},
                                              left,
                                              {right.x, plot.size.y},
                                              {left.x, plot.size.y}};
        for (const Vec2 corner : corners) {
            fill[count++] = corner;
        }
    }

    LinearColor color = list.Theme().Get(ui::ThemeSlot::AccentBlue);
    const LinearColor line = color;
    color.a *= FillOpacity;
    if (auto added = list.TryAddTriangles(plot, fill, color, layer); !added) {
        return added;
    }

    return list.TryAddLines(plot, curve, {.color = line, .thickness = CurveThickness}, layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
